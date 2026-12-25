#include "Platform/TextInputArbiter.h"

#include "Text/TextDiagnostic.h"

#include <algorithm>
#include <atomic>
#include <limits>
#include <string>
#include <utility>

namespace molga::platform {

namespace {

using molga::text::TextDiagnostic;
using molga::text::TextDiagnosticCode;
using molga::text::TextSeverity;

// 다음에 낼 값. 1에서 시작하므로 0은 결코 나가지 않는다.
std::atomic<std::uint64_t> gNextTextOwnerGeneration{1};

constexpr const char* kSubsystem = "platform.textInput";

bool IsRuntime(const TextInputOwnerToken& token) noexcept {
    return token.owner.kind == TextInputOwnerKind::RuntimeUITextInput;
}

// 권한은 요청자의 주장이고, 종류와 맞을 때만 의미가 있다. 어긋난 조합을 받아 주면
// 검증되지 않은 런타임 요청이 편집기 권한으로 소유권을 얻는다.
bool AuthorityMatchesKind(const TextInputOwnerRequest& request) noexcept {
    switch (request.owner.kind) {
        case TextInputOwnerKind::None:
            return false;
        case TextInputOwnerKind::EditorImGui:
            return request.authority == TextInputOwnerAuthority::EditorBridge;
        case TextInputOwnerKind::RuntimeUITextInput:
            return request.authority ==
                       TextInputOwnerAuthority::RuntimeStandaloneWindowFocused ||
                   request.authority ==
                       TextInputOwnerAuthority::RuntimeGameViewKeyboardFocused;
    }
    return false;
}

// 잘못 만든 요청의 사유. nullptr이면 잘 만든 요청이다.
const char* MalformedReason(const TextInputOwnerRequest& request) noexcept {
    if (request.windowId == 0) return "window id is 0";
    if (!request.owner.WellFormed()) return "owner is not well-formed";
    if (!AuthorityMatchesKind(request)) return "authority does not match the owner kind";
    return nullptr;
}

TextDiagnostic MakeDiagnostic(TextDiagnosticCode code, TextSeverity severity,
                              std::string message, const char* remediation,
                              const TextInputOwner* owner) {
    TextDiagnostic diagnostic;
    diagnostic.code = code;
    diagnostic.severity = severity;
    diagnostic.subsystem = kSubsystem;
    diagnostic.message = std::move(message);
    diagnostic.remediation = remediation;
    // 런타임 소유자만 씬 오브젝트를 이름한다. 편집기 소유자는 문맥이 비어 있다.
    if (owner != nullptr && owner->kind == TextInputOwnerKind::RuntimeUITextInput &&
        owner->runtimeTarget.has_value()) {
        diagnostic.sceneObjectId = owner->runtimeTarget->objectId;
        diagnostic.componentType = "UITextInput";
    }
    return diagnostic;
}

constexpr const char* kExhaustedRemediation =
    "restart the process; no further text ownership transitions can be ordered";
constexpr const char* kPlatformRemediation =
    "native text entry is unavailable in this window until the next successful transition; "
    "UI focus is retained";

TextDiagnostic MakePlatformFailure(const char* call, molga::WindowId windowId,
                                   const std::string& error, const TextInputOwner* owner) {
    return MakeDiagnostic(TextDiagnosticCode::TextInputUnavailable, TextSeverity::Error,
                          std::string(call) + " failed for window " + std::to_string(windowId) +
                              ": " + error,
                          kPlatformRemediation, owner);
}

TextDiagnostic MakeBoundaryExhausted(molga::WindowId windowId, const TextInputOwner* owner) {
    return MakeDiagnostic(TextDiagnosticCode::TextInputUnavailable, TextSeverity::Blocker,
                          "text input transition boundary exhausted for window " +
                              std::to_string(windowId) + "; owner unchanged",
                          kExhaustedRemediation, owner);
}

TextInputOwnerTransition MakeTransition(TextInputOwnerTransitionStatus status,
                                        std::optional<TextInputOwnerToken> retired,
                                        std::optional<TextInputOwnerToken> current,
                                        std::uint64_t boundarySequence,
                                        bool boundaryPublished,
                                        bool cancelEngineComposition) {
    TextInputOwnerTransition transition;
    transition.status = status;
    transition.retired = std::move(retired);
    transition.current = std::move(current);
    transition.boundarySequence = boundarySequence;
    transition.boundaryPublished = boundaryPublished;
    transition.cancelEngineComposition = cancelEngineComposition;
    return transition;
}

}  // namespace

std::optional<std::uint64_t> AcquireTextOwnerGeneration() noexcept {
    std::uint64_t candidate = gNextTextOwnerGeneration.load(std::memory_order_relaxed);
    for (;;) {
        // 증가 전에 소진을 확인한다. 무조건 더했다면 UINT64_MAX 다음이 0으로 감기고,
        // 0은 "도장 없음"이라서 죽은 소유자의 도장과 새 소유자의 도장이 섞인다.
        if (candidate == 0 || candidate == std::numeric_limits<std::uint64_t>::max()) {
            return std::nullopt;
        }
        if (gNextTextOwnerGeneration.compare_exchange_weak(candidate, candidate + 1,
                                                           std::memory_order_relaxed,
                                                           std::memory_order_relaxed)) {
            return candidate;
        }
    }
}

ScopedTextOwnerGenerationForTesting::ScopedTextOwnerGenerationForTesting(
    std::uint64_t nextValue) noexcept
    : previous_(gNextTextOwnerGeneration.exchange(nextValue)) {}

ScopedTextOwnerGenerationForTesting::~ScopedTextOwnerGenerationForTesting() {
    gNextTextOwnerGeneration.store(previous_);
}

std::uint64_t PeekTextOwnerGenerationForTesting() noexcept {
    return gNextTextOwnerGeneration.load();
}

TextInputArbiter::TextInputArbiter(ITextInputPlatform& platform,
                                   molga::text::TextDiagnosticSink& diagnostics)
    : platform_(&platform), diagnostics_(&diagnostics) {}

const TextInputArbiter::WindowState* TextInputArbiter::Find(
    molga::WindowId windowId) const noexcept {
    const auto it = windows_.find(windowId);
    return it == windows_.end() ? nullptr : &it->second;
}

TextInputArbiter::WindowState* TextInputArbiter::Find(molga::WindowId windowId) noexcept {
    const auto it = windows_.find(windowId);
    return it == windows_.end() ? nullptr : &it->second;
}

TextInputArbiter::WindowState& TextInputArbiter::Touch(molga::WindowId windowId) {
    return windows_[windowId];
}

std::optional<std::uint64_t> TextInputArbiter::NextBoundary(
    const WindowState& state, std::uint64_t providedSequence) noexcept {
    // 경계는 도장 찍은/제공된 모든 네이티브 시퀀스 이후에 놓이고, 창별로 엄격 증가한다.
    const std::uint64_t floor = std::max(state.lastStampedSequence, providedSequence);
    if (floor > state.lastTransitionBoundary) return floor;
    if (state.lastTransitionBoundary == std::numeric_limits<std::uint64_t>::max()) {
        return std::nullopt;
    }
    return state.lastTransitionBoundary + 1;
}

bool TextInputArbiter::RetireCurrent(molga::WindowId windowId, WindowState& state) {
    // 실패해도 멈추지 않는다: Stop까지 시도하고 토큰은 어쨌든 무효화한다. 옛 소유자를
    // 살려 두면 닫히지 않은 입력이 그 소유자에게 계속 도장 찍힌다.
    const std::optional<TextInputOwner> owner =
        state.current.has_value() ? std::optional<TextInputOwner>(state.current->owner)
                                  : std::nullopt;
    const TextInputOwner* context = owner.has_value() ? &*owner : nullptr;
    bool failed = false;
    std::string error;
    if (!platform_->ClearComposition(windowId, error)) {
        Report(MakePlatformFailure("ClearComposition", windowId, error, context));
        failed = true;
    }
    error.clear();
    if (!platform_->StopTextInput(windowId, error)) {
        Report(MakePlatformFailure("StopTextInput", windowId, error, context));
        failed = true;
    }
    state.current.reset();
    // 영역은 소유자의 것이다. 다음 소유자가 남의 사각형을 물려받지 않는다(Q2).
    state.area.reset();
    return failed;
}

void TextInputArbiter::Report(TextDiagnostic diagnostic) {
    diagnostics_->Report(std::move(diagnostic));
}

TextInputOwnerTransition TextInputArbiter::SetOwner(const TextInputOwnerRequest& request) {
    const WindowState* existing = Find(request.windowId);
    const std::optional<TextInputOwnerToken> current =
        existing != nullptr ? existing->current : std::nullopt;
    const std::uint64_t boundary = existing != nullptr ? existing->lastTransitionBoundary : 0;

    if (const char* reason = MalformedReason(request)) {
        Report(MakeDiagnostic(TextDiagnosticCode::ReferenceInvalid, TextSeverity::Warning,
                              std::string("text owner request rejected: ") + reason,
                              "send a well-formed owner with the authority its kind requires",
                              &request.owner));
        return MakeTransition(TextInputOwnerTransitionStatus::Rejected, std::nullopt, current,
                              boundary, false, false);
    }
    if (current.has_value()) {
        // 권한은 소유자 값의 일부가 아니다: 같은 {종류, 대상}이면 아무것도 하지 않는다.
        if (current->owner == request.owner) {
            return MakeTransition(TextInputOwnerTransitionStatus::NoChange, std::nullopt,
                                  current, boundary, false, false);
        }
        // 런타임이 편집기보다 앞선다. 경합은 정상 결과라 진단하지 않는다.
        if (IsRuntime(*current) && request.owner.kind == TextInputOwnerKind::EditorImGui) {
            return MakeTransition(TextInputOwnerTransitionStatus::Rejected, std::nullopt,
                                  current, boundary, false, false);
        }
    }

    WindowState& state = Touch(request.windowId);
    // 경계를 먼저 정한다. 넘치면 어떤 플랫폼 호출도, 세대 소비도 하지 않는다.
    const std::optional<std::uint64_t> next = NextBoundary(state, 0);
    if (!next) {
        Report(MakeBoundaryExhausted(request.windowId,
                                     current.has_value() ? &current->owner : nullptr));
        return MakeTransition(TextInputOwnerTransitionStatus::GenerationExhausted, std::nullopt,
                              current, boundary, false, false);
    }
    const bool cancel = current.has_value() && IsRuntime(*current);
    const std::optional<std::uint64_t> generation = AcquireTextOwnerGeneration();
    if (!generation) {
        // 새 소유자를 낼 수 없다. 옛 소유자를 남겨 두면 요청자가 바뀌었다고 믿는 동안
        // 옛 입력창이 계속 텍스트를 받으므로, 닫고 창을 소유자 없이 둔다(fail closed).
        if (current.has_value()) RetireCurrent(request.windowId, state);
        Report(MakeDiagnostic(TextDiagnosticCode::TextInputUnavailable, TextSeverity::Blocker,
                              "text input owner generation exhausted; window " +
                                  std::to_string(request.windowId) + " has no text owner",
                              kExhaustedRemediation,
                              current.has_value() ? &current->owner : &request.owner));
        if (!current.has_value()) {
            // 아무것도 은퇴하지 않았으니 게시할 경계도 없다(Q3).
            return MakeTransition(TextInputOwnerTransitionStatus::GenerationExhausted,
                                  std::nullopt, std::nullopt, boundary, false, false);
        }
        state.lastTransitionBoundary = *next;
        return MakeTransition(TextInputOwnerTransitionStatus::GenerationExhausted, current,
                              std::nullopt, *next, true, cancel);
    }
    if (current.has_value()) RetireCurrent(request.windowId, state);
    std::string error;
    if (!platform_->StartTextInput(request.windowId, error)) {
        // 얻은 세대는 태운다(되돌리면 같은 값이 두 소유자를 이름할 수 있다).
        Report(MakePlatformFailure("StartTextInput", request.windowId, error, &request.owner));
        if (!current.has_value()) {
            return MakeTransition(TextInputOwnerTransitionStatus::PlatformFailed, std::nullopt,
                                  std::nullopt, boundary, false, false);
        }
        state.lastTransitionBoundary = *next;
        return MakeTransition(TextInputOwnerTransitionStatus::PlatformFailed, current,
                              std::nullopt, *next, true, cancel);
    }
    // Clear/Stop 실패는 진단으로만 남긴다. 요청한 끝 상태(새 소유자)에는 도달했다(Q1).
    const TextInputOwnerToken token{request.windowId, *generation, request.owner};
    state.current = token;
    state.lastTransitionBoundary = *next;
    return MakeTransition(TextInputOwnerTransitionStatus::Applied, current, token, *next, true,
                          cancel);
}

TextInputOwnerTransition TextInputArbiter::Release(const TextInputOwnerToken& token) {
    WindowState* state = Find(token.windowId);
    const std::optional<TextInputOwnerToken> current =
        state != nullptr ? state->current : std::nullopt;
    const std::uint64_t boundary = state != nullptr ? state->lastTransitionBoundary : 0;
    // 정확한 현재 토큰만 놓을 수 있다. 낡은 토큰은 정상 경합 결과라 진단하지 않는다.
    if (state == nullptr || current != token) {
        return MakeTransition(TextInputOwnerTransitionStatus::Rejected, std::nullopt, current,
                              boundary, false, false);
    }
    return RetireWithBoundary(token.windowId, *state, 0);
}

TextInputOwnerTransition TextInputArbiter::OnWindowFocusLost(molga::WindowId windowId,
                                                             std::uint64_t nativeSequence) {
    if (windowId == 0) {
        return MakeTransition(TextInputOwnerTransitionStatus::Rejected, std::nullopt,
                              std::nullopt, 0, false, false);
    }
    WindowState& state = Touch(windowId);
    // 소유자가 없어도 제공된 시퀀스는 기록한다: 다음 경계는 이 이벤트 뒤에 놓여야 한다.
    state.lastStampedSequence = std::max(state.lastStampedSequence, nativeSequence);
    if (!state.current.has_value()) {
        return MakeTransition(TextInputOwnerTransitionStatus::NoChange, std::nullopt,
                              std::nullopt, state.lastTransitionBoundary, false, false);
    }
    // 네이티브 포커스 상실은 종류와 무관하게 소유자를 놓는다. 다시 얻는 것은 요청자의 일이다.
    return RetireWithBoundary(windowId, state, nativeSequence);
}

TextInputOwnerTransition TextInputArbiter::RetireWithBoundary(molga::WindowId windowId,
                                                              WindowState& state,
                                                              std::uint64_t providedSequence) {
    const TextInputOwnerToken retired = *state.current;
    const std::optional<std::uint64_t> next = NextBoundary(state, providedSequence);
    if (!next) {
        Report(MakeBoundaryExhausted(windowId, &retired.owner));
        return MakeTransition(TextInputOwnerTransitionStatus::GenerationExhausted, std::nullopt,
                              retired, state.lastTransitionBoundary, false, false);
    }
    // Clear/Stop이 실패해도 소유자는 요청대로 은퇴했다(Q1). 실패는 진단이 기록한다.
    RetireCurrent(windowId, state);
    state.lastTransitionBoundary = *next;
    return MakeTransition(TextInputOwnerTransitionStatus::Applied, retired, std::nullopt, *next,
                          true, IsRuntime(retired));
}

void TextInputArbiter::OnWindowDestroyed(molga::WindowId windowId) noexcept {
    // SDL 창 id는 프로세스 안에서 재사용되지 않아 경계도 함께 버릴 수 있다.
    windows_.erase(windowId);
}

NativeTextEvent TextInputArbiter::StampForCurrentOwner(NativeTextEvent event) {
    event.ownerAtIngest = TextInputOwnerStamp{};
    if (event.windowId == 0) return event;
    WindowState& state = Touch(event.windowId);
    // 소유자가 없어도 시퀀스는 올린다: 다음 경계는 이 이벤트 뒤에 놓여야 한다.
    state.lastStampedSequence = std::max(state.lastStampedSequence, event.sequence);
    if (state.current.has_value()) {
        event.ownerAtIngest = TextInputOwnerStamp{state.current->owner.kind,
                                                  state.current->owner.runtimeTarget,
                                                  state.current->generation};
    }
    return event;
}

bool TextInputArbiter::Accepts(const TextInputOwnerToken& token,
                               const NativeTextEvent& event) const {
    return Accepts(token, event.windowId, event.sequence, event.ownerAtIngest);
}

bool TextInputArbiter::Accepts(const TextInputOwnerToken& token, molga::WindowId windowId,
                               std::uint64_t sequence,
                               const TextInputOwnerStamp& stamp) const {
    // 도장과 토큰만 비교한다. 종류만 보면 서로 다른 두 입력창이 같은 텍스트를 받는다.
    return sequence != 0 && static_cast<bool>(token) && token.owner.WellFormed() &&
           token.windowId == windowId && stamp.generation == token.generation &&
           stamp.kind == token.owner.kind &&
           stamp.runtimeTarget == token.owner.runtimeTarget;
}

TextInputOwnerTransition TextInputArbiter::SetArea(const TextInputOwnerToken& token,
                                                   TextInputArea area) {
    WindowState* state = Find(token.windowId);
    const std::optional<TextInputOwnerToken> current =
        state != nullptr ? state->current : std::nullopt;
    const std::uint64_t boundary = state != nullptr ? state->lastTransitionBoundary : 0;
    // 정확한 현재 토큰만 영역을 옮긴다. 낡은 토큰은 정상 경합 결과다.
    if (state == nullptr || current != token) {
        return MakeTransition(TextInputOwnerTransitionStatus::Rejected, std::nullopt, current,
                              boundary, false, false);
    }
    if (state->area == area) {
        return MakeTransition(TextInputOwnerTransitionStatus::NoChange, std::nullopt, current,
                              boundary, false, false);
    }
    const std::optional<std::uint64_t> next = NextBoundary(*state, 0);
    if (!next) {
        Report(MakeBoundaryExhausted(token.windowId, &token.owner));
        return MakeTransition(TextInputOwnerTransitionStatus::GenerationExhausted, std::nullopt,
                              current, boundary, false, false);
    }
    std::string error;
    if (!platform_->SetTextInputArea(token.windowId, area.rect, area.cursorOffset, error)) {
        // 영역을 게시하지 않는다: 같은 영역의 다음 요청이 다시 실제 호출이 되어야 한다.
        Report(MakePlatformFailure("SetTextInputArea", token.windowId, error, &token.owner));
        return MakeTransition(TextInputOwnerTransitionStatus::PlatformFailed, std::nullopt,
                              current, boundary, false, false);
    }
    state->area = area;
    state->lastTransitionBoundary = *next;
    return MakeTransition(TextInputOwnerTransitionStatus::Applied, std::nullopt, current, *next,
                          true, false);
}

std::optional<TextInputOwnerToken> TextInputArbiter::CurrentOwner(
    molga::WindowId windowId) const {
    const WindowState* state = Find(windowId);
    return state != nullptr ? state->current : std::nullopt;
}

}  // namespace molga::platform

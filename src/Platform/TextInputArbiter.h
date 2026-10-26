#pragma once

#include "Platform/NativeTextEvent.h"
#include "Platform/TextInputOwner.h"
#include "Platform/Window.h"

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>

namespace molga::text {
class TextDiagnosticSink;
struct TextDiagnostic;
}  // namespace molga::text

namespace molga::platform {

// 중재기가 보는 플랫폼 경계. 13.2의 SdlTextInputPlatform만이 SDL을 부르는 구현이고,
// 시험은 호출을 기록하는 mock을 꽂는다. 실패 시 마지막 인자에 플랫폼 오류 문자열을 담는다.
class ITextInputPlatform {
public:
    virtual ~ITextInputPlatform() = default;
    virtual bool ClearComposition(molga::WindowId windowId, std::string& error) = 0;
    virtual bool StopTextInput(molga::WindowId windowId, std::string& error) = 0;
    virtual bool StartTextInput(molga::WindowId windowId, std::string& error) = 0;
    virtual bool SetTextInputArea(molga::WindowId windowId, molga::PixelRectU32 rect,
                                  std::int32_t cursorOffset, std::string& error) = 0;
};

// 프로세스 전역 소유자 세대 할당기. 모든 중재기 인스턴스와 창이 공유한다. 0을 내지 않고
// 감기지 않으며, 소진(다음 값이 UINT64_MAX)이면 nullopt을 돌려주고 값을 바꾸지 않는다.
// World.cpp의 AcquireWorldGeneration과 같은 안전 모양이다(증가 전 검사, fetch_add 금지).
std::optional<std::uint64_t> AcquireTextOwnerGeneration() noexcept;

// 시험용. 생성자가 **다음에 낼** 값을 정하고 소멸자가 이전 값을 되돌린다.
class ScopedTextOwnerGenerationForTesting {
public:
    explicit ScopedTextOwnerGenerationForTesting(std::uint64_t nextValue) noexcept;
    ~ScopedTextOwnerGenerationForTesting();
    ScopedTextOwnerGenerationForTesting(const ScopedTextOwnerGenerationForTesting&) = delete;
    ScopedTextOwnerGenerationForTesting& operator=(const ScopedTextOwnerGenerationForTesting&) = delete;

private:
    std::uint64_t previous_ = 0;
};

// 시험용. **다음에 낼** 값을 읽는다(PeekNativeInputSequenceForTesting은 마지막으로 낸 값을
// 읽는다 — 할당기 모양이 다르다).
std::uint64_t PeekTextOwnerGenerationForTesting() noexcept;

// 창별 텍스트 입력 소유권 중재기. 플랫폼과 sink를 참조로 받고 둘 다보다 먼저 죽는다(13.2가
// 그 순서를 지킨다). 단일 스레드 전용. 복사/이동 불가 — 프로덕션 중재기는 하나다.
//
// 변경 API는 전부 하나의 전환 값을 돌려준다. 검증·우선순위·전환이 한 호출 안에서
// 일어나므로 별도의 획득 가능 사전 질의는 없다 — 질의와 교체 사이의 경합이 생기지 않는다.
class TextInputArbiter {
public:
    TextInputArbiter(ITextInputPlatform& platform, molga::text::TextDiagnosticSink& diagnostics);
    TextInputArbiter(const TextInputArbiter&) = delete;
    TextInputArbiter& operator=(const TextInputArbiter&) = delete;

    TextInputOwnerTransition SetOwner(const TextInputOwnerRequest& request);
    TextInputOwnerTransition Release(const TextInputOwnerToken& token);
    // ownerAtIngest만 쓴다. 나머지 필드는 받은 그대로 돌려준다.
    NativeTextEvent StampForCurrentOwner(NativeTextEvent event);
    // 현재 소유자를 보지 않는다: 전환 전에 도장 받은 이벤트는 여전히 옛 토큰의 것이다.
    bool Accepts(const TextInputOwnerToken& token, const NativeTextEvent& event) const;
    bool Accepts(const TextInputOwnerToken& token, molga::WindowId windowId,
                 std::uint64_t sequence, const TextInputOwnerStamp& stamp) const;
    TextInputOwnerTransition SetArea(const TextInputOwnerToken& token, TextInputArea area);
    TextInputOwnerTransition OnWindowFocusLost(molga::WindowId windowId,
                                               std::uint64_t nativeSequence);
    // 실제로 파괴된 창의 상태를 지운다(13.2 D5). 핸들은 이미 무효이므로 플랫폼 호출도,
    // 세대 할당도, 경계 게시도, 진단도 없다. 0/모르는/이미 지운 id는 아무 일도 하지 않는다.
    // SDL 파괴는 FOCUS_LOST를 보내지 않으므로 소유자 쪽 정리는 표면/월드 수명이 맡는다.
    void OnWindowDestroyed(molga::WindowId windowId) noexcept;
    std::optional<TextInputOwnerToken> CurrentOwner(molga::WindowId windowId) const;

private:
    // 살아 있는 창 하나의 상태. 세대→소유자 표도, 은퇴 토큰 목록도, 전환 목록도 없다.
    struct WindowState {
        std::optional<TextInputOwnerToken> current;
        std::optional<TextInputArea> area;
        std::uint64_t lastStampedSequence = 0;     // 도장 찍은/제공된 네이티브 시퀀스의 최댓값
        std::uint64_t lastTransitionBoundary = 0;  // 마지막으로 게시한 경계
    };

    const WindowState* Find(molga::WindowId windowId) const noexcept;
    WindowState* Find(molga::WindowId windowId) noexcept;
    WindowState& Touch(molga::WindowId windowId);  // 없으면 만든다. windowId != 0 전제.
    // 다음 경계 후보. 플랫폼 호출이나 상태 변경 **전에** 계산한다. 넘치면 nullopt.
    static std::optional<std::uint64_t> NextBoundary(const WindowState& state,
                                                     std::uint64_t providedSequence) noexcept;
    // Clear → Stop → 현재 토큰/영역 무효화. 실패마다 진단 하나. 어떤 호출이든 실패했는지 돌려준다.
    bool RetireCurrent(molga::WindowId windowId, WindowState& state);
    // Release와 포커스 상실의 공통 꼬리: 경계 후보 → 은퇴 → 경계 게시. current 전제.
    TextInputOwnerTransition RetireWithBoundary(molga::WindowId windowId, WindowState& state,
                                                std::uint64_t providedSequence);
    void Report(molga::text::TextDiagnostic diagnostic);

    ITextInputPlatform* platform_ = nullptr;
    molga::text::TextDiagnosticSink* diagnostics_ = nullptr;
    std::unordered_map<molga::WindowId, WindowState> windows_;
};

}  // namespace molga::platform

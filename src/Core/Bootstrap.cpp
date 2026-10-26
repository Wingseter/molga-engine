#include "Bootstrap.h"

#include <SDL3/SDL.h>

#include "Common/Log.h"
#include "Common/StdoutSink.h"
#include "Core/TextureManager.h"
#include "Platform/SdlTextInputPlatform.h"
#include "Platform/TextInputArbiter.h"
#include "Rendering/Renderer.h"
#include "Rendering/TextRenderer.h"
#include "Rendering/TextureBindingRegistry.h"
#include "Text/TextDiagnostic.h"
#include "UI/UIRuntimeInvalidation.h"
#include "UI/UISystem.h"
#include "MolgaTime.h"
#include "Systems/Audio.h"
#include "Systems/Input.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <utility>

namespace {

// 널이면 아무 일도 하지 않는다. Renderer.h의 종료 단계 hook과 같은 모양이다.
molga::detail::EngineShutdownStageHook g_engineShutdownStageHook = nullptr;

void ReportShutdownBlocker(molga::text::TextDiagnosticSink& sink,
                           std::string message, std::string remediation) {
    molga::text::TextDiagnostic diagnostic;
    diagnostic.code = molga::text::TextDiagnosticCode::ReferenceInvalid;
    diagnostic.severity = molga::text::TextSeverity::Error;
    diagnostic.subsystem = "engine.shutdown";
    diagnostic.message = std::move(message);
    diagnostic.remediation = std::move(remediation);
    sink.Report(std::move(diagnostic));
}

// ── Task 13.2: 입력 폴링의 진단은 Log가 아니라 init sink로 간다 ────────────
constexpr const char* kPlatformInputSubsystem = "platform.input";

void ReportPlatformInput(molga::text::TextDiagnosticSink& sink,
                         molga::text::TextDiagnosticCode code,
                         molga::text::TextSeverity severity, std::string message,
                         std::string remediation) {
    molga::text::TextDiagnostic diagnostic;
    diagnostic.code = code;
    diagnostic.severity = severity;
    diagnostic.subsystem = kPlatformInputSubsystem;
    diagnostic.message = std::move(message);
    diagnostic.remediation = std::move(remediation);
    sink.Report(std::move(diagnostic));
}

} // namespace

namespace molga {
namespace detail {

void SetEngineShutdownStageHookForTest(
    EngineShutdownStageHook hook) noexcept {
    g_engineShutdownStageHook = hook;
}

void NotifyEngineShutdownStage(const char* stage) noexcept {
    if (g_engineShutdownStageHook != nullptr) g_engineShutdownStageHook(stage);
}

} // namespace detail
} // namespace molga

struct EngineHost::Impl {
    explicit Impl(molga::text::TextDiagnosticSink& sink)
        : diagnostics(sink), textPlatform(), textInput(textPlatform, sink) {}

    // ── Task 13.2: 텍스트 입력 수명 셋은 이 순서로 선언한다 ─────────────────
    // 중재기는 플랫폼과 sink를 참조로 든다. 선언 순서가 곧 생성 순서이고, 역순
    // 파괴에서 중재기가 둘보다 먼저 죽는다. sink는 진입점이 소유하고 host보다
    // 오래 산다. 셋 모두 ~EngineHost가 SDL_Quit 전에 Impl과 함께 놓는다.
    molga::text::TextDiagnosticSink& diagnostics;
    molga::platform::SdlTextInputPlatform textPlatform;
    molga::platform::TextInputArbiter textInput;

    SDL_Window* window = nullptr;
    std::unique_ptr<molga::GraphicsDevice> graphics;

    // ── Task 11.2 Step 7g: 단계는 멱등하고 순서가 고정되어 있다 ─────────────
    // 처음 성공한 GPU drain은 재시도를 건너 유지된다. 실패한 재시도가 이미
    // 증명된 idle을 다시 기다리면, 그 두 번째 기다림은 첫 번째가 증명한 것을
    // 다시 증명하지 못할 수도 있다(장치는 그 사이에 아무 일도 하지 않았다).
    enum class TeardownPhase : std::uint8_t {
        Running,
        Drained,
        InternalOwnersReleased,
        Complete,
    };
    TeardownPhase teardownPhase = TeardownPhase::Running;
    // 이름만 든다. 소유자는 진입점이다.
    Renderer* renderer = nullptr;
    TextRenderer* textRenderer = nullptr;
    std::vector<std::function<void()>> snapshotReleasers;
    SDL_Gamepad* gamepad = nullptr;
    SDL_JoystickID gamepadId = 0;
    bool closeRequested = false;
    NativeEventObserver eventObserver;

    // ── Task 12.3 Step 1: take-once 네이티브 입력 배치 ──────────────────────
    // 가져가지 않은 배치가 있는 동안 폴링은 거절된다. 처음 상태는 "가져감"이다.
    molga::platform::NativeInputBatch pendingBatch;
    bool batchTaken = true;
    bool untakenReported = false;
    bool sequenceExhaustionReported = false;
};

namespace {

Input::MouseButton ToMouseButton(Uint8 button) {
    switch (button) {
        case SDL_BUTTON_LEFT: return Input::MouseButton::Left;
        case SDL_BUTTON_RIGHT: return Input::MouseButton::Right;
        case SDL_BUTTON_MIDDLE: return Input::MouseButton::Middle;
        case SDL_BUTTON_X1: return Input::MouseButton::X1;
        case SDL_BUTTON_X2: return Input::MouseButton::X2;
        default: return Input::MouseButton::Unknown;
    }
}

Input::GamepadButton ToGamepadButton(Uint8 button) {
    if (button >= static_cast<Uint8>(SDL_GAMEPAD_BUTTON_COUNT)) {
        return Input::GamepadButton::Unknown;
    }
    return static_cast<Input::GamepadButton>(button);
}

Input::GamepadAxis ToGamepadAxis(Uint8 axis) {
    if (axis >= static_cast<Uint8>(SDL_GAMEPAD_AXIS_COUNT)) {
        return Input::GamepadAxis::Unknown;
    }
    return static_cast<Input::GamepadAxis>(axis);
}

float NormalizeGamepadAxis(Input::GamepadAxis axis, Sint16 value) {
    if (axis == Input::GamepadAxis::LeftTrigger ||
        axis == Input::GamepadAxis::RightTrigger) {
        return std::clamp(static_cast<float>(value) / 32767.0f, 0.0f, 1.0f);
    }
    const float denominator = value < 0 ? 32768.0f : 32767.0f;
    return std::clamp(static_cast<float>(value) / denominator, -1.0f, 1.0f);
}

void CloseGamepad(EngineHost::Impl& impl) {
    if (!impl.gamepad) return;
    SDL_CloseGamepad(impl.gamepad);
    impl.gamepad = nullptr;
    impl.gamepadId = 0;
    Input::ClearGamepad();
}

void OpenFirstGamepad(EngineHost::Impl& impl) {
    if (impl.gamepad) return;
    int count = 0;
    SDL_JoystickID* gamepads = SDL_GetGamepads(&count);
    if (!gamepads) return;
    for (int i = 0; i < count; ++i) {
        SDL_Gamepad* opened = SDL_OpenGamepad(gamepads[i]);
        if (!opened) continue;
        impl.gamepad = opened;
        impl.gamepadId = gamepads[i];
        break;
    }
    SDL_free(gamepads);
}


} // namespace

namespace molga {
namespace detail {

std::optional<molga::platform::NativeInputEvent> TranslateNativeInputEvent(
    const void* rawSdlEvent, std::uint64_t sequence,
    const NativeTranslateContext& context) {
    // 0은 "번호 없음"이다. 번호 없는 이벤트를 값으로 만들면 순서의 근거가 사라진다.
    if (rawSdlEvent == nullptr || sequence == 0) return std::nullopt;
    const SDL_Event& event = *static_cast<const SDL_Event*>(rawSdlEvent);
    using molga::platform::NativeInputEvent;
    using molga::platform::NativeInputEventKind;
    using molga::platform::NativeTextEvent;
    using molga::platform::NativeTextEventKind;

    // 기본값이 곧 행동할 수 없는 Other 감사 기록이다: 조작/활성/축은 기본값이고,
    // nativeType과 sequence만 남는다. 아래의 지원하지 않는 갈래는 이 값을 그대로 돌려준다.
    NativeInputEvent native;
    native.sequence = sequence;
    native.timestampNanoseconds = event.common.timestamp;
    native.nativeType = event.type;
    // 창 범위 이벤트만 event.window를 읽는다. 다른 유니온 갈래에서 창 id를 읽지 않는다.
    if (event.type >= SDL_EVENT_WINDOW_FIRST && event.type <= SDL_EVENT_WINDOW_LAST) {
        native.windowId = event.window.windowID;
    }

    switch (event.type) {
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            native.kind = NativeInputEventKind::WindowFocus;
            native.active = event.type == SDL_EVENT_WINDOW_FOCUS_GAINED;
            return native;
        case SDL_EVENT_MOUSE_MOTION:
            native.kind = NativeInputEventKind::PointerMotion;
            native.windowId = event.motion.windowID;
            native.x = event.motion.x;
            native.y = event.motion.y;
            return native;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            native.windowId = event.button.windowID;
            const Input::MouseButton button = ToMouseButton(event.button.button);
            // 알 수 없는 버튼은 자기 창의 Other다. 버튼인 척하지 않는다.
            if (button == Input::MouseButton::Unknown) return native;
            native.kind = NativeInputEventKind::PointerButton;
            native.x = event.button.x;
            native.y = event.button.y;
            native.control = static_cast<std::uint32_t>(button);
            native.active = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            return native;
        }
        case SDL_EVENT_MOUSE_WHEEL: {
            native.kind = NativeInputEventKind::Scroll;
            native.windowId = event.wheel.windowID;
            // SDL의 뒤집힘 규칙은 여기서 정확히 한 번 적용한다.
            const float sign = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED
                                   ? -1.0f : 1.0f;
            native.deltaX = sign * event.wheel.x;
            native.deltaY = sign * event.wheel.y;
            native.x = event.wheel.mouse_x;
            native.y = event.wheel.mouse_y;
            return native;
        }
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
            native.kind = NativeInputEventKind::Key;
            native.windowId = event.key.windowID;
            native.control = static_cast<std::uint32_t>(event.key.scancode);
            // 이벤트가 든 수정자만 복사한다. 살아 있는 키보드 상태는 읽지 않는다.
            native.keyModifiers.shift = (event.key.mod & SDL_KMOD_SHIFT) != 0;
            native.keyModifiers.control = (event.key.mod & SDL_KMOD_CTRL) != 0;
            native.keyModifiers.alt = (event.key.mod & SDL_KMOD_ALT) != 0;
            native.keyModifiers.gui = (event.key.mod & SDL_KMOD_GUI) != 0;
            native.active = event.type == SDL_EVENT_KEY_DOWN;
            native.keyRepeat = event.key.repeat;
            return native;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP: {
            // 열린 장치가 아니거나 알 수 없는 버튼이면 창 없는 Other다. 다른 장치의
            // 버튼이 행동이 되지 않는다.
            if (context.gamepadInstanceId == 0 ||
                event.gbutton.which != context.gamepadInstanceId) {
                return native;
            }
            const Input::GamepadButton button = ToGamepadButton(event.gbutton.button);
            if (button == Input::GamepadButton::Unknown) return native;
            native.kind = NativeInputEventKind::GamepadButton;
            native.windowId = context.gamepadWindowId;
            native.control = static_cast<std::uint32_t>(button);
            native.active = event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
            return native;
        }
        case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
            if (context.gamepadInstanceId == 0 ||
                event.gaxis.which != context.gamepadInstanceId) {
                return native;
            }
            const Input::GamepadAxis axis = ToGamepadAxis(event.gaxis.axis);
            if (axis == Input::GamepadAxis::Unknown) return native;
            native.kind = NativeInputEventKind::GamepadAxis;
            native.windowId = context.gamepadWindowId;
            native.control = static_cast<std::uint32_t>(axis);
            native.axisValue = NormalizeGamepadAxis(axis, event.gaxis.value);
            return native;
        }
        case SDL_EVENT_TEXT_INPUT: {
            native.kind = NativeInputEventKind::TextCommit;
            native.windowId = event.text.windowID;
            NativeTextEvent text;
            text.sequence = sequence;
            text.windowId = native.windowId;
            text.timestampNanoseconds = event.text.timestamp;
            text.kind = NativeTextEventKind::Commit;
            // SDL 포인터는 남기지 않는다. 널(합성/잘못된 이벤트)은 빈 문자열이다.
            text.utf8 = event.text.text ? event.text.text : "";
            native.text = std::move(text);
            return native;
        }
        case SDL_EVENT_TEXT_EDITING: {
            native.kind = NativeInputEventKind::TextEditing;
            native.windowId = event.edit.windowID;
            NativeTextEvent text;
            text.sequence = sequence;
            text.windowId = native.windowId;
            text.timestampNanoseconds = event.edit.timestamp;
            text.kind = NativeTextEventKind::Editing;
            text.utf8 = event.edit.text ? event.edit.text : "";
            // SDL 범위는 UTF-8 **문자** 수다. -1이나 텍스트를 넘는 값도 그대로 둔다 —
            // 판정과 변환은 14.x의 유니코드 편집 경계가 한다.
            text.editingStartUtf8Characters = event.edit.start;
            text.editingLengthUtf8Characters = event.edit.length;
            native.text = std::move(text);
            return native;
        }
        default:
            return native;
    }
}

} // namespace detail
} // namespace molga

namespace {

// 폴링 직전의 창별 씨앗. 배치의 어떤 이벤트보다 앞선 값이어야 하므로 폴링 전에 만든다.
void BuildSurfaceStarts(molga::platform::NativeInputBatch& batch) {
    int count = 0;
    SDL_Window** windows = SDL_GetWindows(&count);
    if (!windows) return;
    SDL_Window* mouseFocus = SDL_GetMouseFocus();
    for (int i = 0; i < count; ++i) {
        SDL_Window* window = windows[i];
        molga::platform::NativeSurfaceBatchStart start;
        start.windowId = SDL_GetWindowID(window);
        start.nativeWindowFocused =
            (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0;
        if (window == mouseFocus) {
            float x = 0.0f;
            float y = 0.0f;
            SDL_GetMouseState(&x, &y);
            // 창 점 -> 창 물리 픽셀. 밀도 조회 실패/비유한/범위 밖이면 유효하지 않다.
            molga::platform::SeedPointerFromWindowPoint(
                start, x, y, SDL_GetWindowPixelDensity(window));
        }
        batch.surfaceStarts.push_back(start);
    }
    SDL_free(windows);
}

} // namespace

EngineHost::EngineHost(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

EngineHost::~EngineHost() {
    if (!impl_) return;
    // ── Task 11.2 Step 7f: 우회로가 조용하지 않게 한다 ──────────────────────
    // 소멸자는 실패할 수 없으므로 막지 못한다. 그러나 GPU 소비자를 등록한
    // host가 TearDownGpu 없이 여기 도달했다면 그것은 계약 위반이고, 그
    // 사실이 로그에 남지 않으면 EngineShutdown의 상태 계약은 지켜지든 말든
    // 아무 차이가 없다.
    //
    // ── Task 11.2 close-out: 감지기를 등록에 매달지 않는다 ─────────────────
    // 예전 조건은 renderer/textRenderer 등록에 걸려 있었다. 그런데 이 감지기가
    // 존재하는 이유인 **우회로**(등록 없이 종료에 도달하는 여섯 진입점)에서는
    // 두 포인터가 모두 널이므로, 방어가 자기가 막으려던 경우에만 눈을 감았다.
    // 이 host가 실제로 GPU 상태를 소유했다는 사실은 등록이 아니라 장치가
    // 말한다: 완료된 teardown은 언제나 그 장치를 부수고 가므로, 살아 있는
    // 장치를 든 채 여기 도달했다는 것은 그 자체가 우회로다.
    const bool ownedLiveGpuState =
        impl_->renderer != nullptr || impl_->textRenderer != nullptr ||
        (impl_->graphics != nullptr && !impl_->graphics->IsDestroyed());
    if (ownedLiveGpuState &&
        impl_->teardownPhase != Impl::TeardownPhase::Complete) {
        Log::Error("EngineShutdown",
                   "the engine host was destroyed without a completed GPU "
                   "teardown; call EngineShutdown(host, sink) and retry until "
                   "it returns Complete instead of letting the host die");
    }
    // 관찰자가 붙잡은 서비스가 아래에서 사라지기 전에 관찰자부터 끊는다.
    impl_->eventObserver = nullptr;
    CloseGamepad(*impl_);
    Audio::Shutdown();
    Log::ClearSinks();
    impl_->graphics.reset();
    if (impl_->window) {
        // 죽은 창 포인터로 플랫폼을 부르지 않는다: id를 먼저 저장하고, 창을 부순 뒤
        // 중재기에서는 상태만 지운다.
        const molga::WindowId mainWindowId = SDL_GetWindowID(impl_->window);
        SDL_DestroyWindow(impl_->window);
        impl_->window = nullptr;
        impl_->textInput.OnWindowDestroyed(mainWindowId);
    }
    // ── Task 13.2: Impl은 SDL_Quit **전에** 놓는다 ─────────────────────────
    // 필드 순서만으로는 부족하다: 이 본문이 끝난 뒤에야 C++이 impl_을 부수므로,
    // 그대로 두면 SDL 어댑터와 중재기가 SDL_Quit 뒤까지 살아남는다. 이 줄 뒤로는
    // impl_의 어떤 필드도 건드리지 않는다.
    impl_.reset();
    SDL_Quit();
}

namespace {

// 시퀀스가 소진되면 어떤 이벤트도 다시 처리되지 않는다. 지금 눌린 상태를 그대로 두면
// 영원히 눌린 채 남는다. ReleaseAll만으로는 부족하다: 다음 Update/CaptureSnapshot이 창별
// 원시 상태를 다시 읽어 키를 되살린다. 그래서 창마다 원시 상태를 지운 뒤 합산 해제를 정확히
// 한 번 한다(D3/B2). ProcessWindowFocus(false)를 쓰면 주 창에서 합산 해제가 한 번 더 난다.
void ReleaseInputAfterSequenceExhaustion() {
    int count = 0;
    SDL_Window** windows = SDL_GetWindows(&count);
    if (windows) {
        for (int i = 0; i < count; ++i) {
            Input::ReleaseWindow(SDL_GetWindowID(windows[i]));
        }
        SDL_free(windows);
    }
    Input::ReleaseAll();
}

// 번호 하나를 받은 SDL 이벤트 하나의 ingest: 번역 -> 도장/전환/지움 -> 관찰자 -> Input -> 추가.
void IngestNativeEvent(EngineHost::Impl& impl, const SDL_Event& event,
                       std::uint64_t sequence) {
    molga::detail::NativeTranslateContext context;
    context.gamepadInstanceId = static_cast<std::uint32_t>(impl.gamepadId);
    if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
        event.type == SDL_EVENT_GAMEPAD_BUTTON_UP ||
        event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
        SDL_Window* focus = SDL_GetKeyboardFocus();
        context.gamepadWindowId = focus ? SDL_GetWindowID(focus) : 0;
    }
    // 관찰자에게 보이는 값은 이 지역 값 하나다. 벡터 원소를 가리키면 추가가 재할당할 때
    // 참조가 죽는다. 추가는 관찰과 Input 갱신이 끝난 뒤 이동으로 한 번 한다.
    std::optional<molga::platform::NativeInputEvent> metadata =
        molga::detail::TranslateNativeInputEvent(&event, sequence, context);
    // D2=A에서 번호 있는 실제 이벤트는 언제나 값이 된다. 여기의 nullopt는 계약 위반이다:
    // 메타데이터를 지어내지 않고 도장/관찰/추가만 건너뛰며, 일반 Input은 그대로 처리한다.
    assert(metadata.has_value());
    if (metadata) {
        // 도장은 관찰자보다 먼저다. 관찰자 안의 소유자 변경은 이미 찍힌 값을 바꾸지 못한다.
        if (metadata->text) {
            metadata->text =
                impl.textInput.StampForCurrentOwner(std::move(*metadata->text));
        }
        // 소유자가 없어도 전환 값을 붙인다(NoChange). 14.1은 게시되지 않은 전환을 무시한다.
        if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
            metadata->textInputOwnerTransition = impl.textInput.OnWindowFocusLost(
                metadata->windowId, metadata->sequence);
        }
        // 폴링한 DESTROYED의 핸들은 이미 무효다. 상태만 지운다(닫기 요청은 파괴가 아니다).
        if (event.type == SDL_EVENT_WINDOW_DESTROYED) {
            impl.textInput.OnWindowDestroyed(metadata->windowId);
        }
        if (impl.eventObserver) impl.eventObserver(&event, *metadata);
    }

    switch (event.type) {
        case SDL_EVENT_QUIT:
            impl.closeRequested = true;
            break;
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            if (event.window.windowID == SDL_GetWindowID(impl.window)) {
                impl.closeRequested = true;
            }
            break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            Input::ProcessWindowFocus(event.window.windowID, true);
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            Input::ProcessWindowFocus(event.window.windowID, false);
            break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            // SDL_GPU swapchain dimensions are acquired per-frame. No
            // mutable global viewport state is carried across resizes.
            break;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
            Input::ProcessKeyEvent(
                event.key.windowID,
                static_cast<Input::KeyCode>(event.key.scancode),
                event.type == SDL_EVENT_KEY_DOWN);
            break;
        case SDL_EVENT_MOUSE_MOTION:
            Input::ProcessPointerMotion(event.motion.windowID,
                                        event.motion.x, event.motion.y);
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            const Input::MouseButton button = ToMouseButton(event.button.button);
            if (button != Input::MouseButton::Unknown) {
                Input::ProcessMouseButtonEvent(
                    event.button.windowID, button,
                    event.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
            }
            break;
        }
        case SDL_EVENT_MOUSE_WHEEL:
            if (event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) {
                Input::ProcessScrollEvent(event.wheel.windowID,
                                          -event.wheel.x, -event.wheel.y);
            } else {
                Input::ProcessScrollEvent(event.wheel.windowID,
                                          event.wheel.x, event.wheel.y);
            }
            break;
        case SDL_EVENT_GAMEPAD_ADDED:
            OpenFirstGamepad(impl);
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            if (impl.gamepad && event.gdevice.which == impl.gamepadId) {
                CloseGamepad(impl);
                OpenFirstGamepad(impl);
            }
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
            if (event.gbutton.which == impl.gamepadId) {
                const Input::GamepadButton button =
                    ToGamepadButton(event.gbutton.button);
                if (button != Input::GamepadButton::Unknown) {
                    Input::ProcessGamepadButtonEvent(
                        button, event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN);
                }
            }
            break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            if (event.gaxis.which == impl.gamepadId) {
                const Input::GamepadAxis axis = ToGamepadAxis(event.gaxis.axis);
                if (axis != Input::GamepadAxis::Unknown) {
                    Input::ProcessGamepadAxisEvent(
                        axis, NormalizeGamepadAxis(axis, event.gaxis.value));
                }
            }
            break;
        default:
            break;
    }

    if (!metadata) return;
    // 추가 경계의 계약: 0이 아니고 배치 안에서 엄격 증가하며, 텍스트의 안쪽 시퀀스는
    // 바깥과 같다. 위반은 디버그 빌드에서 바로 멈춘다.
    assert(metadata->sequence != 0);
    assert(impl.pendingBatch.events.empty() ||
           impl.pendingBatch.events.back().sequence < metadata->sequence);
    assert(!metadata->text || (metadata->text->sequence == metadata->sequence &&
                               metadata->text->windowId == metadata->windowId));
    // Input에 먹인 뒤 정확히 한 번 덧붙인다.
    impl.pendingBatch.events.push_back(std::move(*metadata));
}

} // namespace

void EngineHost::PollEvents() {
    if (!impl_) return;
    // 앞 배치를 가져가지 않았다. Input 상태도 SDL 큐도 시퀀스도 건드리지 않는다.
    // 소진 처리보다도 앞선다: 거절된 폴링은 아무것도 바꾸지 않는다.
    if (!impl_->batchTaken) {
        if (!impl_->untakenReported) {
            impl_->untakenReported = true;
            ReportPlatformInput(
                impl_->diagnostics,
                molga::text::TextDiagnosticCode::ReferenceInvalid,
                molga::text::TextSeverity::Warning,
                "PollEvents was called while the previous native input batch "
                "was never taken; nothing was polled",
                "call TakeNativeInputBatch() exactly once per poll");
        }
        return;
    }
    impl_->pendingBatch = {};
    BuildSurfaceStarts(impl_->pendingBatch);
    // 거절되지 않은 폴링마다 정확히 한 번. 소진된 폴링도 프레임 가장자리와 스크롤이
    // 흘러가야 한다.
    Input::BeginFrame();

    // ── Task 13.2 D3=C: 시퀀스는 꺼내기 **전에** 예약한다 ──────────────────
    // 꺼낸 뒤에 실패하면 번호 없는 이벤트를 버리거나 되돌려야 한다. 큐가 비어 예약이
    // 쓰이지 않으면 그 번호는 건너뛴다: 계약은 인접이 아니라 엄격 증가와 유일성이다.
    std::optional<std::uint64_t> sequence =
        molga::platform::AcquireNativeInputSequence();
    SDL_Event event;
    while (sequence && SDL_PollEvent(&event)) {
        IngestNativeEvent(*impl_, event, *sequence);
        sequence = molga::platform::AcquireNativeInputSequence();
    }
    if (!sequence && !impl_->sequenceExhaustionReported) {
        impl_->sequenceExhaustionReported = true;
        ReleaseInputAfterSequenceExhaustion();
        ReportPlatformInput(
            impl_->diagnostics,
            molga::text::TextDiagnosticCode::TextInputUnavailable,
            molga::text::TextSeverity::Blocker,
            "the native input sequence is exhausted; no further native event "
            "can be ordered, so polling dequeues nothing (queued quit and close "
            "requests can no longer be honoured) and held input was released",
            "restart the process; an application waiting on quit or close "
            "events must be terminated externally");
    }
    impl_->batchTaken = false;
}

molga::platform::TextInputArbiter& EngineHost::TextInput() noexcept {
    return impl_->textInput;
}

molga::platform::NativeInputBatch EngineHost::TakeNativeInputBatch() {
    if (!impl_ || impl_->batchTaken) return {};
    molga::platform::NativeInputBatch batch = std::move(impl_->pendingBatch);
    impl_->pendingBatch = {};
    impl_->batchTaken = true;
    impl_->untakenReported = false;
    return batch;
}

bool EngineHost::ShouldClose() const {
    return !impl_ || impl_->closeRequested;
}

void EngineHost::RequestClose() {
    if (impl_) impl_->closeRequested = true;
}

void EngineHost::SetTitle(const std::string& title) {
    if (impl_ && impl_->window) SDL_SetWindowTitle(impl_->window, title.c_str());
}

molga::WindowId EngineHost::WindowId() const {
    return impl_ && impl_->window ? SDL_GetWindowID(impl_->window) : 0;
}

molga::WindowMetrics EngineHost::Metrics() const {
    molga::WindowMetrics metrics;
    molga::QueryWindowMetrics(WindowId(), metrics);
    return metrics;
}

molga::WindowPointerState EngineHost::Pointer() const {
    molga::WindowPointerState pointer;
    molga::QueryWindowPointer(WindowId(), pointer);
    return pointer;
}

const molga::GraphicsDeviceInfo& EngineHost::GraphicsInfo() const {
    static const molga::GraphicsDeviceInfo unavailable{};
    return impl_ && impl_->graphics ? impl_->graphics->Info() : unavailable;
}

molga::GraphicsDevice& EngineHost::Graphics() { return *impl_->graphics; }

const molga::GraphicsDevice& EngineHost::Graphics() const {
    return *impl_->graphics;
}

molga::BeginFrameResult EngineHost::BeginFrame() {
    if (!impl_ || !impl_->graphics) {
        molga::BeginFrameResult result;
        result.error = "engine host has no graphics device";
        return result;
    }
    return impl_->graphics->BeginFrame(WindowId());
}

bool EngineHost::RenderCapabilityFrame(float r, float g, float b, float a) {
    return impl_ && impl_->graphics &&
           impl_->graphics->RenderCapabilityFrame(r, g, b, a, nullptr);
}

void EngineHost::SetNativeEventObserver(NativeEventObserver observer) {
    if (impl_) impl_->eventObserver = std::move(observer);
}

void* EngineHost::NativeWindowHandle() const {
    return impl_ ? impl_->window : nullptr;
}

std::unique_ptr<EngineHost> EngineInit(
    const WindowConfig& config, molga::text::TextDiagnosticSink& diagnostics) {
    SDL_SetHint(SDL_HINT_IME_IMPLEMENTED_UI, "1");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        std::cerr << "Failed to initialize SDL3: " << SDL_GetError() << std::endl;
        return nullptr;
    }

    SDL_WindowFlags flags = SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (config.resizable) flags |= SDL_WINDOW_RESIZABLE;
    if (!config.visible) flags |= SDL_WINDOW_HIDDEN;
    if (config.fullscreen) flags |= SDL_WINDOW_FULLSCREEN;

    auto impl = std::make_unique<EngineHost::Impl>(diagnostics);
    impl->window = SDL_CreateWindow(config.title.c_str(), config.width,
                                    config.height, flags);
    if (!impl->window) {
        std::cerr << "Failed to create SDL3 window: " << SDL_GetError() << std::endl;
        // 실패 경로도 정상 종료와 같은 순서다: 텍스트 입력 수명은 SDL_Quit 전에 끝난다.
        impl.reset();
        SDL_Quit();
        return nullptr;
    }

    // ── Task 11.2 Step 7d: 장치 세대가 바뀐 그 자리에서 알린다 ─────────────
    // 배치 시스템은 다음 Build에서도 이 변화를 알아채지만, 그 사이에 남아
    // 있는 옛 장치의 스냅샷이 다른 소비자(Game View의 마지막 UIFrameResult)로
    // 나갈 수 있다. 알림은 장치를 만드는 이 자리에 있어야 한다.
    const std::uint64_t previousDeviceGeneration =
        molga::ui::UIRuntimeInvalidationClock::Current().deviceGeneration;
    std::string graphicsError;
    impl->graphics = molga::CreateGraphicsDevice(
        impl->window, config.graphicsValidation, graphicsError);
    if (impl->graphics) {
        // GraphicsDevice::Create가 이미 취득해 게시한 그 값을 그대로 넘긴다.
        // 여기서 축을 다시 올리면 방금 만든 장치가 그 자리에서 낡은다.
        UISystem::Get().OnDeviceGenerationChanged(previousDeviceGeneration,
                                                  impl->graphics->Generation());
    }
    if (!impl->graphics) {
        std::cerr << "Failed to initialize graphics device: "
                  << graphicsError << std::endl;
        SDL_DestroyWindow(impl->window);
        impl->window = nullptr;
        impl.reset();
        SDL_Quit();
        return nullptr;
    }

    Log::AddSink(std::make_shared<Log::StdoutSink>());
    Time::Init();
    Input::Init(SDL_GetWindowID(impl->window));
    Audio::Init();
    OpenFirstGamepad(*impl);

    return std::unique_ptr<EngineHost>(new EngineHost(std::move(impl)));
}

void EngineHost::RegisterGpuConsumers(Renderer* renderer,
                                     TextRenderer* textRenderer) {
    if (!impl_) return;
    // 반쪽 등록은 받지 않는다. renderer만 등록되면 종료가 텍스트 단계를
    // 건너뛰고, 텍스트만 등록되면 idle을 증명하지 않은 채 atlas를 부순다.
    // 둘 다 널인 것은 적법하다 — GPU 소비자가 없는 host(플랫폼 전용
    // 픽스처)가 그 모양이다.
    if ((renderer == nullptr) != (textRenderer == nullptr)) {
        Log::Error("EngineShutdown",
                   "RegisterGpuConsumers needs both the renderer and the text "
                   "renderer or neither; a half registration would make the "
                   "shutdown order skip one of its two halves");
        return;
    }
    impl_->renderer = renderer;
    impl_->textRenderer = textRenderer;
}

void EngineHost::RegisterEngineSnapshotReleaser(std::function<void()> releaser) {
    if (!impl_ || !releaser) return;
    impl_->snapshotReleasers.push_back(std::move(releaser));
}

// ── Task 11.2 Step 7g: 단계 기계 ────────────────────────────────────────────
// 이 함수가 정하는 것은 **엔진 쪽 소유자 해제와 외부 소유자 검사의 자리**와
// 장치 파괴 하나뿐이다. drain -> 반납 -> [여기] -> 텍스트 -> 은퇴 바인딩 ->
// renderer 자원 이라는 순서 자체는 ShutdownRendererThenTextGpuResources 한
// 곳에 있고, 이 함수는 그 가운데 자리에 자기 단계를 끼워 넣는다. 순서를 여기
// 다시 적으면 두 벌이 되고, 언젠가 한 벌만 고쳐진다.
EngineShutdownStatus EngineHost::TearDownGpu(
    molga::text::TextDiagnosticSink& sink) {
    if (!impl_) return EngineShutdownStatus::Complete;
    Impl& impl = *impl_;
    if (impl.teardownPhase == Impl::TeardownPhase::Complete) {
        return EngineShutdownStatus::Complete;
    }
    // 장치 세대는 여러 단계가 함께 쓰는 값이다. 단계 사이에 다시 읽으면
    // 마지막 단계가 이미 파괴된 장치에게 물어보게 된다.
    const std::uint64_t deviceGeneration =
        impl.graphics ? impl.graphics->Generation() : 0U;

    // 가운데 자리. 참이면 계속 부수고, 거짓이면 아무것도 부수지 않는다.
    EngineShutdownStatus blocked = EngineShutdownStatus::Complete;
    const auto releaseInternalOwners = [&]() -> bool {
        if (impl.teardownPhase == Impl::TeardownPhase::Running) {
            impl.teardownPhase = Impl::TeardownPhase::Drained;
        }
        if (impl.teardownPhase == Impl::TeardownPhase::Drained) {
            UISystem::Get().ClearFullSnapshotBindingCache(deviceGeneration);
            molga::detail::NotifyEngineShutdownStage(
                "ClearFullSnapshotBindingCache");
            for (auto& releaser : impl.snapshotReleasers) {
                if (releaser) releaser();
            }
            molga::detail::NotifyEngineShutdownStage("ReleaseEngineSnapshots");
            TextureManager::Get().ReleaseBindings(deviceGeneration);
            molga::detail::NotifyEngineShutdownStage(
                "ReleaseTextureManagerBindings");
            impl.teardownPhase = Impl::TeardownPhase::InternalOwnersReleased;
        }
        // ── 계획된 Step 7g에서의 의도적 이탈, 이유와 함께 ───────────────
        // 계획서는 여기서 외부 **텍스처 바인딩** 소유자도 함께 센다. 이
        // 엔진에서는 그렇게 할 수 없다: glyph atlas의 page는 Texture이고,
        // Texture는 업로드할 때마다 바인딩 수명 토큰을 게시한다(Task 11.1의
        // 소유 규칙). 그래서 atlas를 놓기 전에 세면 **엔진 자신의 atlas가
        // 외부 소유자로 잡히고**, 종료는 언제나 여기서 막힌다. 실제로 그렇게
        // 막혔고, 그것이 이 이탈의 근거다.
        //
        // 바인딩 검사는 그 대신 그것이 지키는 파괴 바로 앞으로 옮겼다
        // (ShutdownRendererThenTextGpuResources의 DestroyRetiredBindings).
        // 외부 소유자가 지켜야 하는 것은 그 핸들의 파괴이고, 그 앞의 두
        // 단계(atlas 해제, 텍스트 서비스 파괴)는 그 핸들을 건드리지 않는다.
        //
        // 외부 **glyph page** 토큰은 여기 그대로 남는다. 그 토큰이 지키는
        // 것은 바로 다음 단계인 atlas 해제이기 때문이다.
        if (impl.textRenderer &&
            impl.textRenderer->GlyphAtlas().LiveExternalPagePinCount() != 0U) {
            molga::detail::NotifyEngineShutdownStage(
                "ExternalGlyphPageOwnerBlocked");
            ReportShutdownBlocker(
                sink,
                "an external glyph atlas page token is still held after the "
                "engine released its own owners; nothing was destroyed",
                "release the external glyph page tokens and retry "
                "EngineShutdown through the same host");
            blocked = EngineShutdownStatus::ExternalGpuLifetime;
            return false;
        }
        return true;
    };

    // ── Task 11.2 close-out: 등록되지 않은 GPU 소비자도 부순다 ─────────────
    // "등록이 없다"는 "부술 것이 없다"의 증명이 아니다. 프로세스 텍스트
    // renderer는 TextRenderer::Get()이 만들며 RegisterGpuConsumers와 무관하게
    // 존재한다 — 그리고 여섯 개의 이른 종료 경로(main.cpp의 둘,
    // runtime_main.cpp의 넷)가 정확히 그 상태로 여기 온다. 그중
    // runtime_main.cpp의 TextRenderer::Get().Init() 실패 경로는 인스턴스가
    // **이미 만들어진 뒤**이므로, 이 단계를 건너뛰면 진입점의 ICU guard가
    // 살아 있는 텍스트 renderer 위에서 u_cleanup을 돌린다. Task 8.2의 순서가
    // 막으려던 바로 그 역전이다.
    //
    // 그래서 Complete는 두 경우에만 나온다: 부술 것이 없었거나, 부쉈거나.
    const auto tearDownUnregisteredGpuState = [&]() -> bool {
        TextRenderer* processText = TextRenderer::ProcessInstanceOrNull();
        if (!processText && !impl.graphics) return true;
        // 1. idle 증명. 등록된 renderer가 없으므로 장치에게 직접 묻는다.
        //    (renderer가 있었다면 공유 함수의 drain이 이 자리를 대신한다.)
        if (impl.graphics && !impl.graphics->IsDestroyed()) {
            std::string waitError;
            if (!impl.graphics->WaitIdle(&waitError)) {
                molga::detail::NotifyEngineShutdownStage("WaitIdleFailed");
                ReportShutdownBlocker(
                    sink,
                    "the GPU idle wait failed on a host with no registered GPU "
                    "consumers, so engine shutdown destroyed nothing: " +
                        waitError,
                    "retry EngineShutdown through the same owning host once "
                    "the device can be drained");
                blocked = EngineShutdownStatus::GpuDrainFailed;
                return false;
            }
            molga::detail::NotifyEngineShutdownStage("WaitIdle");
        }
        // 2. 프로세스 텍스트 renderer. 거절하면 아무것도 더 부수지 않는다 —
        //    사유는 ShutdownAfterGpuIdle이 sink로 낸다.
        if (processText) {
            if (!processText->ShutdownAfterGpuIdle(sink)) {
                molga::detail::NotifyEngineShutdownStage(
                    "ExternalGlyphPageOwnerBlocked");
                ReportShutdownBlocker(
                    sink,
                    "text GPU teardown was refused on a host with no "
                    "registered GPU consumers; nothing was destroyed",
                    "release the external glyph page owners and retry "
                    "EngineShutdown through the same host");
                blocked = EngineShutdownStatus::ExternalGpuLifetime;
                return false;
            }
            molga::TextureBindingRegistry::Get().SweepRetiredBindings();
            TextRenderer::DestroyProcessInstance();
        }
        // 3. 은퇴한 바인딩. 살아 있는 외부 토큰이 있으면 아무것도 부수지
        //    않고 거짓이다.
        if (deviceGeneration != 0U) {
            std::string destroyError;
            if (!molga::TextureBindingRegistry::Get().DestroyRetiredBindings(
                    deviceGeneration, destroyError)) {
                molga::detail::NotifyEngineShutdownStage(
                    "ExternalBindingOwnerBlocked");
                ReportShutdownBlocker(
                    sink, destroyError,
                    "release the external binding lifetime owners and retry "
                    "EngineShutdown through the same host");
                blocked = EngineShutdownStatus::ExternalGpuLifetime;
                return false;
            }
            molga::detail::NotifyEngineShutdownStage(
                "DestroyRetiredTextureBindings");
        }
        return true;
    };

    if (impl.renderer && impl.textRenderer) {
        if (!ShutdownRendererThenTextGpuResources(
                *impl.renderer, *impl.textRenderer, deviceGeneration, sink,
                releaseInternalOwners)) {
            if (blocked != EngineShutdownStatus::Complete) return blocked;
            // 공유 함수가 거절했는데 가운데 자리는 통과했다. 남는 원인은
            // 둘뿐이다: drain 실패, 또는 텍스트/바인딩 teardown 거절.
            if (!impl.renderer->HasProvenGpuIdle()) {
                ReportShutdownBlocker(
                    sink,
                    "the GPU idle/fence drain failed, so engine shutdown "
                    "released nothing and destroyed nothing",
                    "retry EngineShutdown through the same owning host once "
                    "the device can be drained; do not return, throw, or "
                    "reset the host while the status is not Complete");
                return EngineShutdownStatus::GpuDrainFailed;
            }
            ReportShutdownBlocker(
                sink,
                "text or texture-binding teardown was refused while an "
                "external GPU lifetime was still held; nothing was destroyed",
                "release the external owner and retry EngineShutdown through "
                "the same host");
            return EngineShutdownStatus::ExternalGpuLifetime;
        }
    } else {
        // GPU 소비자가 **등록되지 않은** host. RegisterGpuConsumers가 반쪽
        // 등록을 거절하므로 여기 오는 host는 언제나 renderer도 텍스트도
        // 등록하지 않았다. 그렇다고 부술 것이 없는 것은 아니다 — 위의
        // tearDownUnregisteredGpuState가 그것을 실제로 확인하고 부순다.
        if (!releaseInternalOwners()) return blocked;
        if (!tearDownUnregisteredGpuState()) return blocked;
    }

    if (impl.graphics) impl.graphics->Destroy();
    molga::detail::NotifyEngineShutdownStage("DestroyGraphicsDevice");
    impl.teardownPhase = Impl::TeardownPhase::Complete;
    return EngineShutdownStatus::Complete;
}

EngineShutdownStatus EngineShutdown(std::unique_ptr<EngineHost>& host,
                                    molga::text::TextDiagnosticSink& sink) {
    if (!host) return EngineShutdownStatus::Complete;
    const EngineShutdownStatus status = host->TearDownGpu(sink);
    // Complete가 아니면 host를 놓지 않는다. 놓으면 이 종료가 막으려던 바로
    // 그 상태가 된다: 아직 살아 있는 명령이나 스냅샷이 가리키는 핸들 위에서
    // 장치와 창이 사라진다.
    if (status != EngineShutdownStatus::Complete) return status;
    host.reset();
    return EngineShutdownStatus::Complete;
}

namespace molga {

bool QueryWindowMetrics(WindowId windowId, WindowMetrics& metrics) {
    metrics = {};
    SDL_Window* window = SDL_GetWindowFromID(windowId);
    if (!window) return false;
    if (!SDL_GetWindowSize(window, &metrics.logicalWidth, &metrics.logicalHeight) ||
        !SDL_GetWindowSizeInPixels(window, &metrics.pixelWidth,
                                   &metrics.pixelHeight)) {
        return false;
    }
    metrics.scaleX = metrics.logicalWidth > 0
        ? static_cast<float>(metrics.pixelWidth) /
              static_cast<float>(metrics.logicalWidth)
        : 1.0f;
    metrics.scaleY = metrics.logicalHeight > 0
        ? static_cast<float>(metrics.pixelHeight) /
              static_cast<float>(metrics.logicalHeight)
        : 1.0f;
    metrics.pixelDensity = SDL_GetWindowPixelDensity(window);
    metrics.focused = (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0;
    return true;
}

bool QueryWindowPointer(WindowId windowId, WindowPointerState& pointer) {
    pointer = {};
    SDL_Window* window = SDL_GetWindowFromID(windowId);
    if (!window || (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) == 0) {
        return false;
    }

    float globalX = 0.0f;
    float globalY = 0.0f;
    const SDL_MouseButtonFlags buttons =
        SDL_GetGlobalMouseState(&globalX, &globalY);
    int windowX = 0;
    int windowY = 0;
    if (!SDL_GetWindowPosition(window, &windowX, &windowY)) return false;
    pointer.x = globalX - static_cast<float>(windowX);
    pointer.y = globalY - static_cast<float>(windowY);
    pointer.leftDown = (buttons & SDL_BUTTON_LMASK) != 0;
    pointer.valid = true;
    return true;
}

void RequestApplicationQuit() {
    SDL_Event event{};
    event.type = SDL_EVENT_QUIT;
    SDL_PushEvent(&event);
}

} // namespace molga

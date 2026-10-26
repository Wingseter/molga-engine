#include "Core/Bootstrap.h"
#include "Common/Log.h"
#include "Common/RingBufferSink.h"
#include "Platform/NativeInputEvent.h"
#include "Platform/SdlTextInputPlatform.h"
#include "Platform/TextInputArbiter.h"
#include "Platform/TextInputOwner.h"
#include "Rendering/OutputPresentationLayout.h"
#include "Rendering/TextRenderer.h"
#include "Systems/Input.h"
#include "Text/TextDiagnostic.h"
#include "UI/UISurfaceCoordinateMapping.h"
#include "doctest.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

void Push(const SDL_Event& event) {
    SDL_Event copy = event;
    REQUIRE(SDL_PushEvent(&copy));
}

} // namespace

TEST_CASE("SDL host translates window input and close events") {
    WindowConfig config;
    config.title = "Molga SDL platform contract";
    config.width = 320;
    config.height = 180;
    config.visible = false;

    // Task 13.2: host가 이 sink를 참조로 들므로 host보다 먼저 선언한다.
    molga::text::VectorTextDiagnosticSink hostDiagnostics;
    auto host = EngineInit(config, hostDiagnostics);
    REQUIRE(host);
    const molga::WindowId windowId = host->WindowId();
    REQUIRE(windowId != 0);

    const molga::WindowMetrics metrics = host->Metrics();
    CHECK(metrics.logicalWidth == 320);
    CHECK(metrics.logicalHeight == 180);
    CHECK(metrics.pixelWidth >= metrics.logicalWidth);
    CHECK(metrics.pixelHeight >= metrics.logicalHeight);
    CHECK(metrics.scaleX > 0.0f);
    CHECK(metrics.scaleY > 0.0f);

    int observedEvents = 0;
    host->SetNativeEventObserver(
        [&observedEvents](const void*, const molga::platform::NativeInputEvent&) {
            ++observedEvents;
        });

    SDL_Event keyDown{};
    keyDown.type = SDL_EVENT_KEY_DOWN;
    keyDown.key.windowID = windowId;
    keyDown.key.scancode = SDL_SCANCODE_W;
    Push(keyDown);

    SDL_Event wheel{};
    wheel.type = SDL_EVENT_MOUSE_WHEEL;
    wheel.wheel.windowID = windowId;
    wheel.wheel.x = 1.25f;
    wheel.wheel.y = -2.0f;
    Push(wheel);

    host->PollEvents();
    (void)host->TakeNativeInputBatch();
    Input::Update();
    CHECK(observedEvents >= 2);
    CHECK(Input::GetKeyDown(Input::KeyCode::W));
    CHECK(Input::GetScrollX() == doctest::Approx(1.25f));
    CHECK(Input::GetScrollY() == doctest::Approx(-2.0f));
    CHECK_FALSE(host->ShouldClose());

    SDL_Event flippedWheel{};
    flippedWheel.type = SDL_EVENT_MOUSE_WHEEL;
    flippedWheel.wheel.windowID = windowId;
    flippedWheel.wheel.x = -3.0f;
    flippedWheel.wheel.y = 4.0f;
    flippedWheel.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;
    Push(flippedWheel);

    host->PollEvents();
    (void)host->TakeNativeInputBatch();
    Input::Update();
    CHECK(Input::GetScrollX() == doctest::Approx(3.0f));
    CHECK(Input::GetScrollY() == doctest::Approx(-4.0f));

    SDL_Event detachedClose{};
    detachedClose.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    detachedClose.window.windowID = windowId + 1000;
    Push(detachedClose);
    host->PollEvents();
    (void)host->TakeNativeInputBatch();
    Input::Update();
    CHECK(Input::GetKey(Input::KeyCode::W));
    CHECK_FALSE(host->ShouldClose());

    SDL_Event focusLost{};
    focusLost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    focusLost.window.windowID = windowId;
    Push(focusLost);
    host->PollEvents();
    (void)host->TakeNativeInputBatch();
    Input::Update();
    CHECK(Input::GetKeyUp(Input::KeyCode::W));
    CHECK_FALSE(Input::GetKey(Input::KeyCode::W));

    SDL_Event mainClose{};
    mainClose.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    mainClose.window.windowID = windowId;
    Push(mainClose);
    host->PollEvents();
    (void)host->TakeNativeInputBatch();
    CHECK(host->ShouldClose());
    // 관찰자가 붙잡은 지역 변수보다 먼저 관찰자를 끊는다.
    host->SetNativeEventObserver({});

    // Task 11.2 Step 7f: 종료는 상태를 돌려준다. Complete일 때만 host가
    // 놓인다 — 그 두 사실을 함께 못 박아야 "언제나 reset한다"는 구현과
    // 구별된다.
    molga::text::VectorTextDiagnosticSink shutdownSink;
    CHECK(EngineShutdown(host, shutdownSink) == EngineShutdownStatus::Complete);
    CHECK_FALSE(host);
    CHECK(shutdownSink.Diagnostics().empty());
}

TEST_CASE("platform quit request reaches the SDL host") {
    WindowConfig config;
    config.visible = false;
    // Task 13.2: host가 이 sink를 참조로 들므로 host보다 먼저 선언한다.
    molga::text::VectorTextDiagnosticSink hostDiagnostics;
    auto host = EngineInit(config, hostDiagnostics);
    REQUIRE(host);
    CHECK_FALSE(host->ShouldClose());

    molga::RequestApplicationQuit();
    host->PollEvents();
    (void)host->TakeNativeInputBatch();
    CHECK(host->ShouldClose());

    molga::text::VectorTextDiagnosticSink shutdownSink;
    CHECK(EngineShutdown(host, shutdownSink) == EngineShutdownStatus::Complete);
}

// Task 13.2: host가 텍스트 입력 중재기 하나를 소유하고, 그 진단은 EngineInit에 준 sink로
// 간다. sink는 host보다 먼저 선언한다 — 중재기가 sink를 참조로 들기 때문이다.
TEST_CASE("EngineHost owns one text input arbiter reporting to its init sink") {
    molga::text::VectorTextDiagnosticSink diagnostics;
    WindowConfig config;
    config.title = "Task 13.2 host text input";
    config.width = 320;
    config.height = 180;
    config.visible = false;
    auto host = EngineInit(config, diagnostics);
    REQUIRE(host);
    const molga::WindowId window = host->WindowId();
    REQUIRE(window != 0);

    molga::platform::TextInputArbiter& arbiter = host->TextInput();
    // 같은 객체를 돌려준다: 호출마다 새 중재기가 생기면 소유권이 갈라진다.
    CHECK(&arbiter == &host->TextInput());
    CHECK_FALSE(arbiter.CurrentOwner(window).has_value());

    // 잘못 만든 요청 하나가 init sink로 진단된다는 것이 배선의 증거다.
    molga::platform::TextInputOwnerRequest malformed;
    malformed.windowId = window;
    const auto rejected = arbiter.SetOwner(malformed);
    CHECK(rejected.status == molga::platform::TextInputOwnerTransitionStatus::Rejected);
    REQUIRE(diagnostics.Diagnostics().size() == 1U);
    CHECK(diagnostics.Diagnostics()[0].code ==
          molga::text::TextDiagnosticCode::ReferenceInvalid);
    CHECK(diagnostics.Diagnostics()[0].severity == molga::text::TextSeverity::Warning);

    CHECK(EngineShutdown(host, diagnostics) == EngineShutdownStatus::Complete);
    CHECK_FALSE(host);
    CHECK(diagnostics.Diagnostics().size() == 1U);
}

// ═══════════════════════════════════════════════════════════════════════════
// Task 11.2 close-out: Complete는 "부술 것이 없었다"가 아니라 "부쉈다"이다.
//
// GPU 소비자를 등록하지 않은 host는 예전에 WaitIdle, atlas 해제, 텍스트 서비스
// 파괴, DestroyRetiredBindings, DestroyDeviceResources를 통째로 건너뛰고도
// 장치를 부수고 Complete를 돌려주었다. 프로덕션에서 그 갈래로 오는 여섯
// 경로(main.cpp의 둘, runtime_main.cpp의 넷) 가운데 하나 —
// runtime_main.cpp의 `TextRenderer::Get().Init()` 실패 — 는 프로세스 텍스트
// renderer가 **이미 만들어진 뒤**다. 그 상태로 돌아가면 진입점의 ICU guard가
// 살아 있는 텍스트 renderer 위에서 u_cleanup을 돌린다.
//
// 이 케이스가 재는 것은 표식이 아니라 효과다: 그 인스턴스가 실제로 사라졌는가.
// "Complete를 돌려주었다"만 재는 단언은 고장난 구현과 고쳐진 구현을 구별하지
// 못한다 — 고장난 구현이 언제나 Complete를 돌려주기 때문이다.
// ═══════════════════════════════════════════════════════════════════════════
TEST_CASE("engine shutdown tears down an unregistered process text renderer") {
    WindowConfig config;
    config.title = "Molga unregistered GPU consumer shutdown";
    config.visible = false;
    // Task 13.2: host가 이 sink를 참조로 들므로 host보다 먼저 선언한다.
    molga::text::VectorTextDiagnosticSink hostDiagnostics;
    auto host = EngineInit(config, hostDiagnostics);
    REQUIRE(host);

    // runtime_main.cpp:928의 모양. Get()이 프로세스 인스턴스를 만들었고,
    // host에는 아무것도 등록되지 않았다.
    TextRenderer& text = TextRenderer::Get();
    REQUIRE(TextRenderer::ProcessInstanceOrNull() == &text);

    molga::text::VectorTextDiagnosticSink shutdownSink;
    CHECK(EngineShutdown(host, shutdownSink) == EngineShutdownStatus::Complete);
    CHECK_FALSE(host);
    // 그리고 그 Complete는 이 인스턴스가 실제로 파괴되었다는 뜻이다. 이
    // 한 줄이 없으면 "건너뛰고 Complete"와 "부수고 Complete"가 같은 시험을
    // 통과한다.
    CHECK(TextRenderer::ProcessInstanceOrNull() == nullptr);
    CHECK(shutdownSink.Diagnostics().empty());
}

// ═══════════════════════════════════════════════════════════════════════════
// 그 방어의 나머지 절반. ~EngineHost의 우회로 감지기는 renderer/textRenderer
// **등록**에 걸려 있었고, 우회로에서는 그 둘이 언제나 널이다 — 방어가 자기가
// 막으려던 경우에만 눈을 감았다. 이 host가 GPU 상태를 소유했다는 사실은 등록이
// 아니라 장치가 말한다: 완료된 teardown은 언제나 장치를 부수고 가므로, 살아
// 있는 장치를 든 채 죽은 host가 곧 우회로다.
// ═══════════════════════════════════════════════════════════════════════════
TEST_CASE("a host destroyed without a completed teardown is not silent") {
    auto ring = std::make_shared<Log::RingBufferSink>(32);
    Log::AddSink(ring);
    {
        WindowConfig config;
        config.title = "Molga bypassed teardown";
        config.visible = false;
        // Task 13.2: host가 이 sink를 참조로 들므로 host보다 먼저 선언한다.
        molga::text::VectorTextDiagnosticSink hostDiagnostics;
        auto host = EngineInit(config, hostDiagnostics);
        REQUIRE(host);
        // EngineShutdown을 부르지 않고 놓는다. 계약 위반이고, 그 사실이
        // 로그에 남지 않으면 상태 계약은 지켜지든 말든 아무 차이가 없다.
    }
    std::size_t bypassErrors = 0;
    for (const Log::LogMessage& message : ring->Snapshot()) {
        if (message.severity == Log::Severity::Error &&
            message.category == "EngineShutdown") {
            ++bypassErrors;
        }
    }
    Log::ClearSinks();
    CHECK(bypassErrors == 1U);
}

// ═══════════════════════════════════════════════════════════════════════════
// Task 12.3 Step 1: SDL 이벤트 하나가 값으로 옮겨지는 규칙.
//
// 이 세 케이스는 SDL 창도 EngineInit도 쓰지 않는다 — 번역은 SDL_Event 구조체에서
// 값으로 가는 순수 함수다. 그래서 화면이 없는 환경에서도 돈다.
// ═══════════════════════════════════════════════════════════════════════════
namespace {

using molga::platform::NativeInputEvent;
using molga::platform::NativeInputEventKind;

std::optional<NativeInputEvent> Translate(const SDL_Event& event,
                                          std::uint64_t sequence = 9,
                                          std::uint32_t gamepadId = 0,
                                          molga::WindowId gamepadWindow = 0) {
    molga::detail::NativeTranslateContext context;
    context.gamepadInstanceId = gamepadId;
    context.gamepadWindowId = gamepadWindow;
    return molga::detail::TranslateNativeInputEvent(&event, sequence, context);
}

// Task 13.2 (D2=A): 받은 이벤트마다 감사 기록 하나. 지원하지 않는 종류/조작/장치는 행동할 수
// 없는 Other다 — 조작, 활성, 축은 기본값이고 텍스트/전환은 없다.
void CheckNonActionableOther(const std::optional<NativeInputEvent>& event, Uint32 nativeType,
                             std::uint64_t sequence, molga::WindowId windowId,
                             std::uint64_t timestampNanoseconds = 0) {
    REQUIRE(event.has_value());
    CHECK(event->kind == NativeInputEventKind::Other);
    // 감사 기록도 시각을 잃지 않는다.
    CHECK(event->timestampNanoseconds == timestampNanoseconds);
    CHECK(event->nativeType == static_cast<std::uint32_t>(nativeType));
    CHECK(event->sequence == sequence);
    CHECK(event->windowId == windowId);
    CHECK(event->control == 0U);
    CHECK_FALSE(event->active);
    CHECK(event->axisValue == 0.0f);
    CHECK(event->deltaX == 0.0f);
    CHECK(event->deltaY == 0.0f);
    CHECK_FALSE(event->text.has_value());
    CHECK_FALSE(event->textInputOwnerTransition.has_value());
}

SDL_Event KeyEvent(Uint32 type, SDL_Keymod mod) {
    SDL_Event event{};
    event.type = type;
    event.key.windowID = 7;
    event.key.scancode = SDL_SCANCODE_W;
    event.key.mod = mod;
    return event;
}

} // namespace

TEST_CASE("native translation copies SDL key modifiers from the event") {
    struct Row {
        SDL_Keymod mod;
        bool shift, control, alt, gui;
    };
    const Row rows[] = {
        {SDL_KMOD_NONE, false, false, false, false},
        {SDL_KMOD_CTRL, false, true, false, false},
        {SDL_KMOD_GUI, false, false, false, true},
        {static_cast<SDL_Keymod>(SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_SHIFT),
         true, true, false, true},
    };
    for (const Row& row : rows) {
        const auto down = Translate(KeyEvent(SDL_EVENT_KEY_DOWN, row.mod));
        REQUIRE(down.has_value());
        CHECK(down->kind == NativeInputEventKind::Key);
        CHECK(down->control == static_cast<std::uint32_t>(SDL_SCANCODE_W));
        CHECK(down->active);
        CHECK(down->windowId == 7);
        CHECK(down->keyModifiers.shift == row.shift);
        CHECK(down->keyModifiers.control == row.control);
        CHECK_FALSE(down->keyModifiers.alt);
        CHECK(row.alt == false);
        CHECK(down->keyModifiers.gui == row.gui);
    }
    // 같은 비트가 key-up에서도 그대로 복사되고 active만 거짓이다.
    const auto up = Translate(KeyEvent(SDL_EVENT_KEY_UP, rows[3].mod));
    REQUIRE(up.has_value());
    CHECK(up->kind == NativeInputEventKind::Key);
    CHECK_FALSE(up->active);
    CHECK(up->keyModifiers.shift);
    CHECK(up->keyModifiers.control);
    CHECK_FALSE(up->keyModifiers.alt);
    CHECK(up->keyModifiers.gui);

    // alt는 별도 비트다: ALT만 켠 행이 다른 셋을 켜지 않는다.
    const auto alt = Translate(KeyEvent(SDL_EVENT_KEY_DOWN, SDL_KMOD_ALT));
    REQUIRE(alt.has_value());
    CHECK(alt->keyModifiers.alt);
    CHECK_FALSE(alt->keyModifiers.shift);
    CHECK_FALSE(alt->keyModifiers.control);
    CHECK_FALSE(alt->keyModifiers.gui);
}

TEST_CASE("native translation flips the wheel exactly once and keeps signed values") {
    SDL_Event wheel{};
    wheel.type = SDL_EVENT_MOUSE_WHEEL;
    wheel.common.timestamp = 123456789;
    wheel.wheel.windowID = 11;
    wheel.wheel.x = 1.25f;
    wheel.wheel.y = -2.0f;
    wheel.wheel.mouse_x = 40.5f;
    wheel.wheel.mouse_y = 22.25f;
    wheel.wheel.direction = SDL_MOUSEWHEEL_NORMAL;

    const auto normal = Translate(wheel, 77);
    REQUIRE(normal.has_value());
    CHECK(normal->kind == NativeInputEventKind::Scroll);
    CHECK(normal->sequence == 77);
    CHECK(normal->windowId == 11);
    CHECK(normal->nativeType == static_cast<std::uint32_t>(SDL_EVENT_MOUSE_WHEEL));
    CHECK(normal->timestampNanoseconds == 123456789);
    CHECK(normal->deltaX == 1.25f);
    CHECK(normal->deltaY == -2.0f);
    // 휠 이벤트가 자기 커서 위치를 든다(조회가 아니라 복사).
    CHECK(normal->x == 40.5f);
    CHECK(normal->y == 22.25f);

    wheel.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;
    const auto flipped = Translate(wheel);
    REQUIRE(flipped.has_value());
    CHECK(flipped->deltaX == -1.25f);
    CHECK(flipped->deltaY == 2.0f);

    SDL_Event motion{};
    motion.type = SDL_EVENT_MOUSE_MOTION;
    motion.motion.windowID = 12;
    motion.motion.x = 3.5f;
    motion.motion.y = 4.5f;
    const auto moved = Translate(motion);
    REQUIRE(moved.has_value());
    CHECK(moved->kind == NativeInputEventKind::PointerMotion);
    CHECK(moved->windowId == 12);
    CHECK(moved->x == 3.5f);
    CHECK(moved->y == 4.5f);

    SDL_Event button{};
    button.type = SDL_EVENT_MOUSE_BUTTON_UP;
    button.button.windowID = 12;
    button.button.button = SDL_BUTTON_RIGHT;
    button.button.x = 8.0f;
    button.button.y = 9.0f;
    const auto released = Translate(button);
    REQUIRE(released.has_value());
    CHECK(released->kind == NativeInputEventKind::PointerButton);
    CHECK(released->control == static_cast<std::uint32_t>(Input::MouseButton::Right));
    CHECK_FALSE(released->active);
    CHECK(released->x == 8.0f);
    // 13.2 B1: 알 수 없는 버튼은 행동할 수 없는 Other 감사 기록이다(예전에는 nullopt).
    button.button.button = 99;
    CheckNonActionableOther(Translate(button), SDL_EVENT_MOUSE_BUTTON_UP, 9, 12);

    SDL_Event focus{};
    focus.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    focus.window.windowID = 12;
    const auto lost = Translate(focus);
    REQUIRE(lost.has_value());
    CHECK(lost->kind == NativeInputEventKind::WindowFocus);
    CHECK_FALSE(lost->active);
    focus.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
    CHECK(Translate(focus)->active);

    // 게임패드: 호스트가 연 장치만, 호스트가 도장 찍은 창에 붙는다.
    SDL_Event axis{};
    axis.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    axis.gaxis.which = 5;
    axis.gaxis.axis = SDL_GAMEPAD_AXIS_RIGHTY;
    axis.gaxis.value = -24576;
    const auto stick = Translate(axis, 3, /*gamepadId=*/5, /*window=*/21);
    REQUIRE(stick.has_value());
    CHECK(stick->kind == NativeInputEventKind::GamepadAxis);
    CHECK(stick->control == static_cast<std::uint32_t>(Input::GamepadAxis::RightY));
    CHECK(stick->axisValue == doctest::Approx(-0.75f));
    CHECK(stick->windowId == 21);
    // 13.2 B1: 열지 않은 장치의 축은 Other이고 결코 다른 장치의 행동이 되지 않는다.
    CheckNonActionableOther(Translate(axis, 3, /*gamepadId=*/6, 21),
                            SDL_EVENT_GAMEPAD_AXIS_MOTION, 3, 0);

    SDL_Event pad{};
    pad.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    pad.gbutton.which = 5;
    pad.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
    const auto pressed = Translate(pad, 4, 5, 21);
    REQUIRE(pressed.has_value());
    CHECK(pressed->kind == NativeInputEventKind::GamepadButton);
    CHECK(pressed->control == static_cast<std::uint32_t>(Input::GamepadButton::South));
    CHECK(pressed->active);
    CHECK(pressed->windowId == 21);
    // 키보드 포커스 창이 없으면 0이다(이후 단계가 외부 이벤트로 감사만 한다).
    CHECK(Translate(pad, 4, 5, 0)->windowId == 0);
    // 13.2 B1: 알 수 없는 버튼 200도 Other다.
    pad.gbutton.button = 200;
    CheckNonActionableOther(Translate(pad, 4, 5, 21), SDL_EVENT_GAMEPAD_BUTTON_DOWN, 4, 0);

    // 13.2 B1: 텍스트는 이제 소유하는 값이 된다. 유니온 종류를 바꾸기 전에 다시 초기화하고
    // 살아 있는 UTF-8 버퍼와 창 id를 준다.
    char committed[] = u8"가";
    SDL_Event text{};
    text.type = SDL_EVENT_TEXT_INPUT;
    text.text.windowID = 12;
    text.text.timestamp = 77;
    text.text.text = committed;
    const auto commit = Translate(text, 10);
    REQUIRE(commit.has_value());
    CHECK(commit->kind == NativeInputEventKind::TextCommit);
    REQUIRE(commit->text.has_value());
    CHECK(commit->text->sequence == commit->sequence);
    CHECK(commit->text->windowId == commit->windowId);
    CHECK(commit->windowId == 12);
    CHECK(commit->text->timestampNanoseconds == 77);
    CHECK(commit->text->utf8 == u8"가");
    // 13.2 B1: QUIT은 창 없는 Other 감사 기록이다.
    SDL_Event quit{};
    quit.type = SDL_EVENT_QUIT;
    CheckNonActionableOther(Translate(quit, 11), SDL_EVENT_QUIT, 11, 0);
}

// Task 13.2 H1: 텍스트/편집 이벤트는 소유하는 UTF-8 복사본과 SDL의 문자 단위 범위를 그대로
// 든다. 중요한 단언은 원본 바이트를 바꾼 뒤에도 복사본이 그대로라는 것이다(포인터 비교가 아니다).
// Task 13.2 H2: 키 반복은 이벤트가 든 값만 복사한다(D7). 휠은 정확히 한 번 뒤집히고 축은
// 부호를 지닌 정규화 값이다.
TEST_CASE("native translation copies key repeat and keeps signed wheel and axis values") {
    SDL_Event key = KeyEvent(SDL_EVENT_KEY_DOWN, SDL_KMOD_NONE);
    key.key.repeat = true;
    const auto repeated = Translate(key);
    REQUIRE(repeated.has_value());
    CHECK(repeated->keyRepeat);
    key.key.repeat = false;
    const auto first = Translate(key);
    REQUIRE(first.has_value());
    CHECK_FALSE(first->keyRepeat);
    // 키가 아닌 종류는 반복 플래그를 지어내지 않는다.
    SDL_Event motion{};
    motion.type = SDL_EVENT_MOUSE_MOTION;
    motion.motion.windowID = 7;
    const auto moved = Translate(motion);
    REQUIRE(moved.has_value());
    CHECK_FALSE(moved->keyRepeat);

    SDL_Event wheel{};
    wheel.type = SDL_EVENT_MOUSE_WHEEL;
    wheel.wheel.windowID = 7;
    wheel.wheel.x = -2.5f;
    wheel.wheel.y = 4.0f;
    wheel.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
    const auto normal = Translate(wheel);
    REQUIRE(normal.has_value());
    CHECK(normal->deltaX == -2.5f);
    CHECK(normal->deltaY == 4.0f);
    wheel.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;
    const auto flipped = Translate(wheel);
    REQUIRE(flipped.has_value());
    CHECK(flipped->deltaX == 2.5f);
    CHECK(flipped->deltaY == -4.0f);

    SDL_Event axis{};
    axis.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    axis.gaxis.which = 5;
    axis.gaxis.axis = SDL_GAMEPAD_AXIS_LEFTX;
    for (const auto& [raw, expected] :
         {std::pair<Sint16, float>{-24576, -0.75f}, {-32768, -1.0f}, {32767, 1.0f}}) {
        CAPTURE(raw);
        axis.gaxis.value = raw;
        const auto stick = Translate(axis, 3, /*gamepadId=*/5, /*window=*/21);
        REQUIRE(stick.has_value());
        CHECK(stick->kind == NativeInputEventKind::GamepadAxis);
        CHECK(stick->control == static_cast<std::uint32_t>(Input::GamepadAxis::LeftX));
        CHECK(stick->axisValue == expected);
    }
}

// Task 13.2 H3 (D2=A): 실제로 받은 이벤트마다 정확히 하나의 감사 값이 있다. 빈 결과는
// 잘못된 입력(널 이벤트, 시퀀스 0)뿐이다.
TEST_CASE("native translation records every other dequeued event as non-actionable audit") {
    SDL_Event quit{};
    quit.type = SDL_EVENT_QUIT;
    quit.common.timestamp = 0x31000000000000ULL;
    CheckNonActionableOther(Translate(quit, 31), SDL_EVENT_QUIT, 31, 0, 0x31000000000000ULL);

    // 창 범위 이벤트는 event.window의 창 id를 복사한다.
    SDL_Event resized{};
    resized.type = SDL_EVENT_WINDOW_RESIZED;
    resized.window.windowID = 12;
    resized.window.data1 = 640;
    resized.window.data2 = 480;
    resized.common.timestamp = 0x32000000000001ULL;
    CheckNonActionableOther(Translate(resized, 32), SDL_EVENT_WINDOW_RESIZED, 32, 12,
                            0x32000000000001ULL);
    SDL_Event destroyed{};
    destroyed.type = SDL_EVENT_WINDOW_DESTROYED;
    destroyed.window.windowID = 13;
    CheckNonActionableOther(Translate(destroyed, 33), SDL_EVENT_WINDOW_DESTROYED, 33, 13);
    SDL_Event closeRequested{};
    closeRequested.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    closeRequested.window.windowID = 14;
    CheckNonActionableOther(Translate(closeRequested, 34), SDL_EVENT_WINDOW_CLOSE_REQUESTED, 34,
                            14);

    // 지원하지 않는 포인터 조작은 자기 창의 Other이고 버튼이 되지 않는다.
    SDL_Event button{};
    button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    button.button.windowID = 15;
    button.button.button = 99;
    button.button.x = 4.0f;
    button.button.y = 5.0f;
    CheckNonActionableOther(Translate(button, 35), SDL_EVENT_MOUSE_BUTTON_DOWN, 35, 15);

    // 열지 않은 장치, 알 수 없는 버튼/축, 장치 추가는 창 없는 Other다.
    SDL_Event pad{};
    pad.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    pad.gbutton.which = 6;
    pad.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
    CheckNonActionableOther(Translate(pad, 36, /*gamepadId=*/5, 21),
                            SDL_EVENT_GAMEPAD_BUTTON_DOWN, 36, 0);
    CheckNonActionableOther(Translate(pad, 37, /*gamepadId=*/0, 21),
                            SDL_EVENT_GAMEPAD_BUTTON_DOWN, 37, 0);
    SDL_Event axis{};
    axis.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    axis.gaxis.which = 5;
    axis.gaxis.axis = 200;
    axis.gaxis.value = 1000;
    CheckNonActionableOther(Translate(axis, 38, 5, 21), SDL_EVENT_GAMEPAD_AXIS_MOTION, 38, 0);
    SDL_Event added{};
    added.type = SDL_EVENT_GAMEPAD_ADDED;
    added.gdevice.which = 5;
    CheckNonActionableOther(Translate(added, 39), SDL_EVENT_GAMEPAD_ADDED, 39, 0);

    // 잘못된 입력만 빈 결과다.
    CHECK_FALSE(molga::detail::TranslateNativeInputEvent(nullptr, 40, {}).has_value());
    CHECK_FALSE(Translate(KeyEvent(SDL_EVENT_KEY_DOWN, SDL_KMOD_NONE), 0).has_value());
    CHECK_FALSE(Translate(quit, 0).has_value());
}

TEST_CASE("native translation owns text and preserves SDL character ranges") {
    char bytes[] = u8"a한🙂z";
    SDL_Event event{};
    event.type = SDL_EVENT_TEXT_EDITING;
    event.edit.windowID = 7;
    event.edit.timestamp = 123;
    event.edit.text = bytes;
    event.edit.start = 1;
    event.edit.length = 2;
    const auto translated = molga::detail::TranslateNativeInputEvent(&event, 41, {});
    REQUIRE(translated);
    REQUIRE(translated->text);
    bytes[0] = 'q';
    CHECK(translated->text->utf8 == u8"a한🙂z");
    CHECK(translated->kind == NativeInputEventKind::TextEditing);
    CHECK(translated->nativeType == static_cast<std::uint32_t>(SDL_EVENT_TEXT_EDITING));
    CHECK(translated->windowId == 7);
    CHECK(translated->timestampNanoseconds == 123);
    CHECK(translated->sequence == 41);
    CHECK(translated->text->sequence == translated->sequence);
    CHECK(translated->text->windowId == 7);
    CHECK(translated->text->timestampNanoseconds == 123);
    CHECK(translated->text->kind == molga::platform::NativeTextEventKind::Editing);
    // SDL 범위는 UTF-8 **문자** 수다. 바이트로 바꾸면 1/2가 1/6이 된다.
    CHECK(translated->text->editingStartUtf8Characters == 1);
    CHECK(translated->text->editingLengthUtf8Characters == 2);
    // 번역은 도장을 찍지 않는다: 도장은 host의 중재기만 찍는다.
    CHECK_FALSE(static_cast<bool>(translated->text->ownerAtIngest));
    CHECK_FALSE(translated->textInputOwnerTransition.has_value());

    // 알 수 없는 범위(-1)와 텍스트보다 큰 범위는 고치지 않고 그대로 든다(14.x가 판정한다).
    event.edit.start = -1;
    event.edit.length = -1;
    const auto unset = molga::detail::TranslateNativeInputEvent(&event, 43, {});
    REQUIRE(unset);
    REQUIRE(unset->text);
    CHECK(unset->text->editingStartUtf8Characters == -1);
    CHECK(unset->text->editingLengthUtf8Characters == -1);
    event.edit.start = 9000;
    event.edit.length = 70000;
    const auto oversized = molga::detail::TranslateNativeInputEvent(&event, 44, {});
    REQUIRE(oversized);
    REQUIRE(oversized->text);
    CHECK(oversized->text->editingStartUtf8Characters == 9000);
    CHECK(oversized->text->editingLengthUtf8Characters == 70000);
    // 널 텍스트는 역참조하지 않고 소유하는 빈 문자열이 된다.
    event.edit.text = nullptr;
    const auto nullEditing = molga::detail::TranslateNativeInputEvent(&event, 45, {});
    REQUIRE(nullEditing);
    REQUIRE(nullEditing->text);
    CHECK(nullEditing->text->utf8.empty());

    char committed[] = u8"한";
    SDL_Event commit{};
    commit.type = SDL_EVENT_TEXT_INPUT;
    commit.text.windowID = 8;
    commit.text.timestamp = 456;
    commit.text.text = committed;
    const auto text = molga::detail::TranslateNativeInputEvent(&commit, 42, {});
    REQUIRE(text);
    REQUIRE(text->text);
    committed[0] = 'x';
    CHECK(text->kind == NativeInputEventKind::TextCommit);
    CHECK(text->nativeType == static_cast<std::uint32_t>(SDL_EVENT_TEXT_INPUT));
    CHECK(text->windowId == 8);
    CHECK(text->sequence == 42);
    CHECK(text->text->sequence == 42);
    CHECK(text->text->windowId == 8);
    CHECK(text->text->timestampNanoseconds == 456);
    CHECK(text->text->kind == molga::platform::NativeTextEventKind::Commit);
    CHECK(text->text->utf8 == u8"한");
    CHECK(text->text->editingStartUtf8Characters == 0);
    CHECK(text->text->editingLengthUtf8Characters == 0);
    commit.text.text = nullptr;
    const auto nullCommit = molga::detail::TranslateNativeInputEvent(&commit, 46, {});
    REQUIRE(nullCommit);
    REQUIRE(nullCommit->text);
    CHECK(nullCommit->text->utf8.empty());
}

TEST_CASE("the native sequence allocator never publishes zero or reuses a value") {
    const auto first = molga::platform::AcquireNativeInputSequence();
    const auto second = molga::platform::AcquireNativeInputSequence();
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    CHECK(*first != 0);
    CHECK(*second > *first);

    {
        molga::platform::ScopedNativeInputSequenceForTesting guard(
            std::numeric_limits<std::uint64_t>::max());
        CHECK_FALSE(molga::platform::AcquireNativeInputSequence().has_value());
        // 소진 뒤에도 값은 최댓값에 멈춘다: 감기지 않고 다시 쓰이지 않는다.
        CHECK_FALSE(molga::platform::AcquireNativeInputSequence().has_value());
        CHECK(molga::platform::PeekNativeInputSequenceForTesting() ==
              std::numeric_limits<std::uint64_t>::max());
    }
    // 가드가 풀리면 다음 값은 가드 이전 흐름에서 이어진다.
    const auto third = molga::platform::AcquireNativeInputSequence();
    REQUIRE(third.has_value());
    CHECK(*third > *second);
}

TEST_CASE("a native batch finds one surface seed and refuses duplicates") {
    using molga::platform::NativeInputBatch;
    using molga::platform::NativeSurfaceBatchStart;
    NativeInputBatch batch;
    CHECK(batch.empty());
    CHECK(batch.FindSurface(10) == nullptr);

    NativeSurfaceBatchStart a;
    a.windowId = 10;
    a.nativeWindowFocused = true;
    a.pointerWindowPixelX = -3;
    a.pointerWindowPixelY = 8;
    a.pointerWindowPixelValid = true;
    NativeSurfaceBatchStart b;
    b.windowId = 20;
    batch.surfaceStarts = {a, b};
    CHECK_FALSE(batch.empty());
    REQUIRE(batch.FindSurface(10) != nullptr);
    CHECK(*batch.FindSurface(10) == a);
    CHECK_FALSE(*batch.FindSurface(10) == b);
    CHECK(batch.FindSurface(30) == nullptr);

    // 같은 창이 두 번 있으면 어느 쪽이 맞는지 모른다: 고르지 않는다.
    batch.surfaceStarts.push_back(a);
    CHECK(batch.FindSurface(10) == nullptr);
    CHECK(batch.FindSurface(20) != nullptr);

    // 모든 필드가 비교에 들어간다.
    NativeSurfaceBatchStart c = a;
    c.pointerWindowPixelY = 9;
    CHECK_FALSE(c == a);
    c = a;
    c.nativeWindowFocused = false;
    CHECK_FALSE(c == a);
    c = a;
    c.pointerWindowPixelValid = false;
    CHECK_FALSE(c == a);
    c = a;
    c.pointerWindowPixelX = 0;
    CHECK_FALSE(c == a);
    c = a;
    c.windowId = 11;
    CHECK_FALSE(c == a);
}

TEST_CASE("the pointer seed is floor(point x density) and never invents a position") {
    using molga::platform::NativeSurfaceBatchStart;
    using molga::platform::SeedPointerFromWindowPoint;
    NativeSurfaceBatchStart start;

    // 정상: floor(점 * 밀도). 음수는 floor(내림)이다.
    SeedPointerFromWindowPoint(start, 10.75f, 4.5f, 2.0);
    CHECK(start.pointerWindowPixelValid);
    CHECK(start.pointerWindowPixelX == 21);
    CHECK(start.pointerWindowPixelY == 9);
    SeedPointerFromWindowPoint(start, -0.25f, 3.0f, 2.0);
    CHECK(start.pointerWindowPixelValid);
    CHECK(start.pointerWindowPixelX == -1);
    CHECK(start.pointerWindowPixelY == 6);
    // 진짜 (0,0)은 유효하다.
    SeedPointerFromWindowPoint(start, 0.0f, 0.0f, 1.0);
    CHECK(start.pointerWindowPixelValid);
    CHECK(start.pointerWindowPixelX == 0);
    CHECK(start.pointerWindowPixelY == 0);

    // 밀도 조회 실패(SDL은 0.0을 낸다)나 비정상 밀도는 (0,0) 유효 씨앗이 아니라 무효다.
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    for (double density : {0.0, -1.0, nan, inf}) {
        NativeSurfaceBatchStart failed;
        failed.pointerWindowPixelX = 77;   // 이전 값이 남지 않는다
        failed.pointerWindowPixelValid = true;
        SeedPointerFromWindowPoint(failed, 12.0f, 34.0f, density);
        CHECK_FALSE(failed.pointerWindowPixelValid);
        CHECK(failed.pointerWindowPixelX == 0);
        CHECK(failed.pointerWindowPixelY == 0);
    }
    // 비유한 점과 int32 범위 밖은 무효다.
    NativeSurfaceBatchStart bad;
    SeedPointerFromWindowPoint(bad, std::numeric_limits<float>::quiet_NaN(), 1.0f, 1.0);
    CHECK_FALSE(bad.pointerWindowPixelValid);
    SeedPointerFromWindowPoint(bad, 3.0e9f, 1.0f, 1.0);
    CHECK_FALSE(bad.pointerWindowPixelValid);
    SeedPointerFromWindowPoint(bad, 1.0f, -3.0e9f, 1.0);
    CHECK_FALSE(bad.pointerWindowPixelValid);
}

// 호스트 수준: 창이 필요하므로 macOS(디스플레이가 있는 환경)에서만 돈다.
TEST_CASE("EngineHost hands a native batch over exactly once") {
    WindowConfig config;
    config.title = "Molga native batch";
    config.width = 320;
    config.height = 180;
    config.visible = false;
    // Task 13.2: host가 이 sink를 참조로 들므로 host보다 먼저 선언한다.
    molga::text::VectorTextDiagnosticSink hostDiagnostics;
    auto host = EngineInit(config, hostDiagnostics);
    REQUIRE(host);
    const molga::WindowId windowId = host->WindowId();

    // 13.2 B1: 넣은 자극은 타임스탬프 표지로 고른다. 창 시작 이벤트는 이제 Other 감사
    // 기록으로 배치에 들어오므로 "Other가 없다"는 자극에만 건다.
    constexpr std::uint64_t kTag = 0x6100000000000000ULL;
    SDL_Event key{};
    key.type = SDL_EVENT_KEY_DOWN;
    key.common.timestamp = kTag;
    key.key.windowID = windowId;
    key.key.scancode = SDL_SCANCODE_W;
    key.key.mod = SDL_KMOD_CTRL;
    Push(key);
    char textBytes[] = "x";
    SDL_Event text{};
    text.type = SDL_EVENT_TEXT_INPUT;
    text.common.timestamp = kTag + 1;
    text.text.windowID = windowId;
    text.text.text = textBytes;
    Push(text);
    SDL_Event wheel{};
    wheel.type = SDL_EVENT_MOUSE_WHEEL;
    wheel.common.timestamp = kTag + 2;
    wheel.wheel.windowID = windowId;
    wheel.wheel.y = 2.0f;
    wheel.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;
    Push(wheel);

    host->PollEvents();
    molga::platform::NativeInputBatch batch = host->TakeNativeInputBatch();
    std::vector<NativeInputEvent> ours;
    std::uint64_t previousSequence = 0;
    for (const NativeInputEvent& event : batch.events) {
        // 배치 전체가 0이 아니고 엄격 증가한다(Other 감사 기록 포함).
        CHECK(event.sequence > previousSequence);
        previousSequence = event.sequence;
        if (event.timestampNanoseconds >= kTag && event.timestampNanoseconds < kTag + 3) {
            ours.push_back(event);
            CHECK(event.kind != NativeInputEventKind::Other);
        }
    }
    REQUIRE(ours.size() == 3);
    CHECK(ours[0].kind == NativeInputEventKind::Key);
    CHECK(ours[0].keyModifiers.control);
    // 예전에 빠졌던 텍스트 자극이 원래 자리에 정확히 한 번 있다.
    CHECK(ours[1].kind == NativeInputEventKind::TextCommit);
    REQUIRE(ours[1].text.has_value());
    CHECK(ours[1].text->utf8 == "x");
    CHECK(ours[2].kind == NativeInputEventKind::Scroll);
    CHECK(ours[2].deltaY == -2.0f);
    CHECK(ours[0].sequence < ours[1].sequence);
    CHECK(ours[1].sequence < ours[2].sequence);
    // 창 하나당 씨앗 하나.
    REQUIRE(batch.FindSurface(windowId) != nullptr);

    // 두 번째 take는 빈 배치다.
    CHECK(host->TakeNativeInputBatch().empty());

    // 가져가지 않은 배치가 있으면 폴링하지 않는다: SDL 큐도 입력 상태도 그대로.
    host->PollEvents();                  // 씨앗이 담긴 새 배치
    SDL_Event second{};
    second.type = SDL_EVENT_KEY_DOWN;
    second.key.windowID = windowId;
    second.key.scancode = SDL_SCANCODE_A;
    Push(second);
    host->PollEvents();                  // 앞 배치를 가져가지 않았다: 거절, 큐 유지
    CHECK(host->TakeNativeInputBatch().FindSurface(windowId) != nullptr);
    host->PollEvents();                  // 가져갔으므로 이제 큐의 키가 들어온다
    bool sawA = false;
    for (const NativeInputEvent& event : host->TakeNativeInputBatch().events) {
        if (event.kind == NativeInputEventKind::Key &&
            event.control == static_cast<std::uint32_t>(SDL_SCANCODE_A)) {
            sawA = true;
        }
    }
    CHECK(sawA);

    molga::text::VectorTextDiagnosticSink shutdownSink;
    CHECK(EngineShutdown(host, shutdownSink) == EngineShutdownStatus::Complete);
}

// ═══════════════════════════════════════════════════════════════════════════
// Task 13.2: 호스트 하나의 엄격한 순서 네이티브 벡터. 아래 케이스는 진짜 창이 필요하므로
// 디스플레이가 있는 환경(macOS)에서 돈다.
// ═══════════════════════════════════════════════════════════════════════════
namespace {

using molga::platform::NativeTextEventKind;
using molga::platform::TextInputOwner;
using molga::platform::TextInputOwnerAuthority;
using molga::platform::TextInputOwnerKind;
using molga::platform::TextInputOwnerRequest;
using molga::platform::TextInputOwnerStamp;
using molga::platform::TextInputOwnerToken;
using molga::platform::TextInputOwnerTransition;
using molga::platform::TextInputOwnerTransitionStatus;
using molga::text::TextDiagnosticCode;
using molga::text::TextSeverity;

molga::ui::UIRuntimeTargetIdentity RuntimeTarget(unsigned objectId, std::uint64_t instance) {
    molga::ui::UIRuntimeTargetIdentity target;
    target.worldGeneration = 77;
    target.objectId = objectId;
    target.componentRuntimeTypeId = 31;
    target.componentInstanceId = instance;
    return target;
}

TextInputOwnerRequest RuntimeRequest(molga::WindowId window,
                                     const molga::ui::UIRuntimeTargetIdentity& target) {
    return {window, TextInputOwner{TextInputOwnerKind::RuntimeUITextInput, target},
            TextInputOwnerAuthority::RuntimeStandaloneWindowFocused};
}

TextInputOwnerRequest EditorRequest(molga::WindowId window) {
    return {window, TextInputOwner{TextInputOwnerKind::EditorImGui, std::nullopt},
            TextInputOwnerAuthority::EditorBridge};
}

TextInputOwnerStamp StampOf(const TextInputOwnerToken& token) {
    return {token.owner.kind, token.owner.runtimeTarget, token.generation};
}

std::size_t CountDiagnostics(const molga::text::VectorTextDiagnosticSink& sink,
                             TextDiagnosticCode code, TextSeverity severity,
                             const std::string& subsystem) {
    const auto& all = sink.Diagnostics();
    return static_cast<std::size_t>(std::count_if(
        all.begin(), all.end(), [&](const molga::text::TextDiagnostic& d) {
            return d.code == code && d.severity == severity && d.subsystem == subsystem;
        }));
}

// 창 시작 이벤트(표시, 포커스 등)를 먼저 비운다. 이 뒤의 자극은 타임스탬프 표지로 고른다.
void DrainHost(EngineHost& host) {
    for (int i = 0; i < 4; ++i) {
        host.PollEvents();
        (void)host.TakeNativeInputBatch();
    }
}

std::vector<NativeInputEvent> Tagged(const molga::platform::NativeInputBatch& batch,
                                     std::uint64_t tag, std::uint64_t count) {
    std::vector<NativeInputEvent> tagged;
    for (const NativeInputEvent& event : batch.events) {
        if (event.timestampNanoseconds >= tag && event.timestampNanoseconds < tag + count) {
            tagged.push_back(event);
        }
    }
    return tagged;
}

SDL_Event TaggedKey(Uint32 type, molga::WindowId window, SDL_Scancode scancode,
                    std::uint64_t timestamp) {
    SDL_Event event{};
    event.type = type;
    event.common.timestamp = timestamp;
    event.key.windowID = window;
    event.key.scancode = scancode;
    return event;
}

// 실패 경로에서도 가상 패드가 SDL_Quit 전에 떨어지도록 host 뒤에 선언한다.
struct VirtualPadGuard {
    SDL_JoystickID id = 0;
    ~VirtualPadGuard() {
        if (id != 0) SDL_DetachVirtualJoystick(id);
    }
};

}  // namespace

// I1: 여섯 자극이 받은 순서 그대로, 텍스트는 ingest 시각의 런타임 도장과 함께 한 벡터에 있다.
TEST_CASE("the host appends six stimuli in native order with stamped text") {
    molga::text::VectorTextDiagnosticSink diagnostics;
    WindowConfig config;
    config.title = "Task 13.2 native input";
    config.width = 320;
    config.height = 180;
    config.visible = true;
    auto host = EngineInit(config, diagnostics);
    REQUIRE(host);
    const auto window = host->WindowId();
    DrainHost(*host);

    // 선택된 패드라야 축이 행동 가능한 값이 된다. 가상 패드를 붙이고 host가 그것을 열었는지
    // 예비 축 이벤트로 확인한다(Input 연결 접근자를 지어내지 않는다).
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1u;
    desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1u;
    desc.name = "Molga Task 13.2 virtual pad";
    VirtualPadGuard pad;
    pad.id = SDL_AttachVirtualJoystick(&desc);
    REQUIRE_MESSAGE(pad.id != 0, SDL_GetError());
    DrainHost(*host);
    constexpr std::uint64_t kTag = 0x7100000000000000ULL;
    SDL_Event preliminary{};
    preliminary.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    preliminary.common.timestamp = kTag - 1;
    preliminary.gaxis.which = pad.id;
    preliminary.gaxis.axis = SDL_GAMEPAD_AXIS_LEFTX;
    preliminary.gaxis.value = 16384;
    Push(preliminary);
    host->PollEvents();
    const auto selected = Tagged(host->TakeNativeInputBatch(), kTag - 1, 1);
    REQUIRE(selected.size() == 1U);
    REQUIRE_MESSAGE(selected[0].kind == NativeInputEventKind::GamepadAxis,
                    "another gamepad was selected first; run this case on the "
                    "device-isolated lane");

    auto& arbiter = host->TextInput();
    const auto target = RuntimeTarget(11, 12);
    const TextInputOwnerTransition acquired = arbiter.SetOwner(RuntimeRequest(window, target));
    REQUIRE(acquired.status == TextInputOwnerTransitionStatus::Applied);
    REQUIRE(acquired.current.has_value());
    const TextInputOwnerToken token = *acquired.current;

    // SDL_PushEvent는 유니온만 복사한다. 텍스트 버퍼는 폴링이 끝날 때까지 산다.
    char editing[] = u8"ㅎ";
    char committed[] = u8"한";
    Push(TaggedKey(SDL_EVENT_KEY_DOWN, window, SDL_SCANCODE_F13, kTag));
    SDL_Event edit{};
    edit.type = SDL_EVENT_TEXT_EDITING;
    edit.common.timestamp = kTag + 1;
    edit.edit.windowID = window;
    edit.edit.text = editing;
    edit.edit.start = 0;
    edit.edit.length = 1;
    Push(edit);
    SDL_Event commit{};
    commit.type = SDL_EVENT_TEXT_INPUT;
    commit.common.timestamp = kTag + 2;
    commit.text.windowID = window;
    commit.text.text = committed;
    Push(commit);
    Push(TaggedKey(SDL_EVENT_KEY_UP, window, SDL_SCANCODE_F13, kTag + 3));
    SDL_Event wheel{};
    wheel.type = SDL_EVENT_MOUSE_WHEEL;
    wheel.common.timestamp = kTag + 4;
    wheel.wheel.windowID = window;
    wheel.wheel.x = -2.5f;
    wheel.wheel.y = 4.0f;
    wheel.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
    Push(wheel);
    SDL_Event axis{};
    axis.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    axis.common.timestamp = kTag + 5;
    axis.gaxis.which = pad.id;
    axis.gaxis.axis = SDL_GAMEPAD_AXIS_LEFTX;
    axis.gaxis.value = -24576;
    Push(axis);

    host->PollEvents();
    const molga::platform::NativeInputBatch batch = host->TakeNativeInputBatch();
    // 배치 전체가 엄격 증가한다. OS 이벤트가 끼어들 수 있으므로 Other를 지워 크기를
    // 맞추지 않고, 표지 붙은 부분열만 정확히 여섯이어야 한다.
    std::uint64_t previous = 0;
    for (const NativeInputEvent& event : batch.events) {
        CHECK(event.sequence > previous);
        previous = event.sequence;
    }
    const auto six = Tagged(batch, kTag, 6);
    REQUIRE(six.size() == 6U);
    for (std::size_t i = 0; i < six.size(); ++i) {
        CAPTURE(i);
        // 종류별로 다시 묶이지 않았다: 받은 순서 그대로다.
        CHECK(six[i].timestampNanoseconds == kTag + i);
        CHECK_FALSE(six[i].textInputOwnerTransition.has_value());
    }
    CHECK(six[0].kind == NativeInputEventKind::Key);
    CHECK(six[0].active);
    CHECK(six[0].control == static_cast<std::uint32_t>(SDL_SCANCODE_F13));
    CHECK(six[1].kind == NativeInputEventKind::TextEditing);
    CHECK(six[2].kind == NativeInputEventKind::TextCommit);
    CHECK(six[3].kind == NativeInputEventKind::Key);
    CHECK_FALSE(six[3].active);
    CHECK(six[4].kind == NativeInputEventKind::Scroll);
    CHECK(six[4].deltaX == -2.5f);
    CHECK(six[4].deltaY == 4.0f);
    CHECK(six[5].kind == NativeInputEventKind::GamepadAxis);
    CHECK(six[5].control == static_cast<std::uint32_t>(Input::GamepadAxis::LeftX));
    CHECK(six[5].axisValue == -0.75f);
    // 키보드 포커스가 없으면 0(외부 감사)이고, 있으면 host 창이다.
    CHECK((six[5].windowId == 0 || six[5].windowId == window));

    for (const std::size_t i : {std::size_t{1}, std::size_t{2}}) {
        CAPTURE(i);
        REQUIRE(six[i].text.has_value());
        const auto& text = *six[i].text;
        CHECK(text.sequence == six[i].sequence);
        CHECK(text.windowId == window);
        CHECK(six[i].windowId == window);
        CHECK(text.timestampNanoseconds == six[i].timestampNanoseconds);
        // 네 필드 전부(종류, 대상, 세대)가 ingest 시각 소유자의 것이다.
        CHECK((text.ownerAtIngest == StampOf(token)));
        CHECK(text.ownerAtIngest.runtimeTarget == target);
        CHECK(arbiter.Accepts(token, text));
    }
    CHECK(six[1].text->kind == NativeTextEventKind::Editing);
    CHECK(six[1].text->utf8 == u8"ㅎ");
    CHECK(six[1].text->editingStartUtf8Characters == 0);
    CHECK(six[1].text->editingLengthUtf8Characters == 1);
    CHECK(six[2].text->kind == NativeTextEventKind::Commit);
    CHECK(six[2].text->utf8 == u8"한");

    CHECK(arbiter.Release(token).status == TextInputOwnerTransitionStatus::Applied);
    SDL_DetachVirtualJoystick(pad.id);
    pad.id = 0;
    DrainHost(*host);
    CHECK(diagnostics.Diagnostics().empty());
    CHECK(EngineShutdown(host, diagnostics) == EngineShutdownStatus::Complete);
}

// I2: 관찰자는 Input 갱신 **전에**, 이미 도장 찍힌 메타데이터를 본다. 관찰자 안에서 원본
// 바이트를 바꾸거나 소유자를 옮겨도 현재 이벤트의 값은 바뀌지 않는다.
TEST_CASE("the observer sees stamped metadata before Input changes and cannot rewrite it") {
    molga::text::VectorTextDiagnosticSink diagnostics;
    WindowConfig config;
    config.title = "Task 13.2 observer order";
    config.visible = false;
    auto host = EngineInit(config, diagnostics);
    REQUIRE(host);
    const auto window = host->WindowId();
    DrainHost(*host);
    // 숨긴 창은 OS 포커스를 받지 않는다. Input 창 포커스를 직접 세워야 키가 스냅샷에 보인다.
    Input::ProcessWindowFocus(window, true);
    const auto keyIndex = static_cast<std::size_t>(Input::KeyCode::F14);
    Input::ProcessKeyEvent(window, Input::KeyCode::F14, false);

    auto& arbiter = host->TextInput();
    const auto targetA = RuntimeTarget(21, 22);
    const auto targetB = RuntimeTarget(23, 24);
    const auto a = arbiter.SetOwner(RuntimeRequest(window, targetA));
    REQUIRE(a.current.has_value());
    const TextInputOwnerToken tokenA = *a.current;

    constexpr std::uint64_t kTag = 0x7200000000000000ULL;
    char first[] = u8"한";
    char second[] = u8"두";
    std::optional<bool> keyBeforeSwitch;
    std::optional<NativeInputEvent> observedFirst;
    std::optional<TextInputOwnerToken> tokenB;
    host->SetNativeEventObserver([&](const void* raw, const NativeInputEvent& metadata) {
        const auto& event = *static_cast<const SDL_Event*>(raw);
        if (metadata.timestampNanoseconds == kTag) {
            // 관찰은 일반 Input switch보다 앞선다.
            keyBeforeSwitch = Input::CaptureSnapshot(window, 0.0f, 0.0f, false).keys[keyIndex];
        }
        if (metadata.timestampNanoseconds == kTag + 1) {
            CHECK(metadata.nativeType == static_cast<std::uint32_t>(event.type));
            observedFirst = metadata;
            // 원본 바이트를 바꾸고 소유자를 옮긴다. 이미 찍힌 도장과 복사본은 그대로여야 한다.
            first[0] = 'x';
            const auto moved = arbiter.SetOwner(RuntimeRequest(window, targetB));
            if (moved.current) tokenB = moved.current;
        }
    });

    Push(TaggedKey(SDL_EVENT_KEY_DOWN, window, SDL_SCANCODE_F14, kTag));
    SDL_Event commit{};
    commit.type = SDL_EVENT_TEXT_INPUT;
    commit.common.timestamp = kTag + 1;
    commit.text.windowID = window;
    commit.text.text = first;
    Push(commit);
    SDL_Event later = commit;
    later.common.timestamp = kTag + 2;
    later.text.text = second;
    Push(later);
    host->PollEvents();
    const molga::platform::NativeInputBatch batch = host->TakeNativeInputBatch();
    host->SetNativeEventObserver({});

    REQUIRE(keyBeforeSwitch.has_value());
    CHECK_FALSE(*keyBeforeSwitch);
    CHECK(Input::CaptureSnapshot(window, 0.0f, 0.0f, false).keys[keyIndex]);

    REQUIRE(observedFirst.has_value());
    CHECK(observedFirst->sequence != 0);
    CHECK(observedFirst->nativeType == static_cast<std::uint32_t>(SDL_EVENT_TEXT_INPUT));
    REQUIRE(observedFirst->text.has_value());
    CHECK((observedFirst->text->ownerAtIngest == StampOf(tokenA)));
    REQUIRE(tokenB.has_value());

    const auto tagged = Tagged(batch, kTag, 3);
    REQUIRE(tagged.size() == 3U);
    REQUIRE(tagged[1].text.has_value());
    // 관찰자가 본 값과 배치의 값이 같고, 원본 변경과 소유자 이동에도 그대로다.
    CHECK(tagged[1].sequence == observedFirst->sequence);
    CHECK(tagged[1].text->utf8 == u8"한");
    CHECK((tagged[1].text->ownerAtIngest == StampOf(tokenA)));
    // 관찰자 안의 소유자 변경은 **뒤에** 꺼낸 이벤트에만 영향을 준다.
    REQUIRE(tagged[2].text.has_value());
    CHECK((tagged[2].text->ownerAtIngest == StampOf(*tokenB)));
    CHECK(tagged[2].sequence > tagged[1].sequence);

    Input::ProcessKeyEvent(window, Input::KeyCode::F14, false);
    CHECK(arbiter.Release(*tokenB).status == TextInputOwnerTransitionStatus::Applied);
    CHECK(diagnostics.Diagnostics().empty());
    CHECK(EngineShutdown(host, diagnostics) == EngineShutdownStatus::Complete);
}

// I3: 가져가지 않은 배치가 있으면 폴링은 거절된다. 경고는 배치 하나에 한 번이고, take가
// 그 래치를 푼다.
TEST_CASE("an untaken batch refuses polling with one warning per outstanding batch") {
    molga::text::VectorTextDiagnosticSink diagnostics;
    WindowConfig config;
    config.title = "Task 13.2 take once";
    config.visible = false;
    auto host = EngineInit(config, diagnostics);
    REQUIRE(host);
    const auto window = host->WindowId();
    DrainHost(*host);
    Input::ProcessWindowFocus(window, true);
    const auto keyIndex = static_cast<std::size_t>(Input::KeyCode::F15);
    const auto warnings = [&]() {
        return CountDiagnostics(diagnostics, TextDiagnosticCode::ReferenceInvalid,
                                TextSeverity::Warning, "platform.input");
    };

    constexpr std::uint64_t kTag = 0x7300000000000000ULL;
    Push(TaggedKey(SDL_EVENT_KEY_DOWN, window, SDL_SCANCODE_F15, kTag));
    host->PollEvents();
    CHECK(Input::CaptureSnapshot(window, 0.0f, 0.0f, false).keys[keyIndex]);
    // 합산 상태에 누름 가장자리와 스크롤을 세운다. 거절된 폴링이 BeginFrame을 부르면 둘 다
    // 사라진다 — 창별 원시 키만 보면 그 실수가 보이지 않는다.
    Input::ProcessScrollEvent(window, 0.0f, 2.0f);
    Input::Update();
    REQUIRE(Input::GetKeyDown(Input::KeyCode::F15));
    REQUIRE(Input::GetScrollY() == 2.0f);
    const std::uint64_t sequenceBeforeRefusal =
        molga::platform::PeekNativeInputSequenceForTesting();
    Push(TaggedKey(SDL_EVENT_KEY_UP, window, SDL_SCANCODE_F15, kTag + 1));
    host->PollEvents();
    host->PollEvents();
    CHECK(warnings() == 1U);
    CHECK(Input::GetKeyDown(Input::KeyCode::F15));
    CHECK(Input::GetScrollY() == 2.0f);
    // 거절된 폴링은 번호도 예약하지 않는다.
    CHECK(molga::platform::PeekNativeInputSequenceForTesting() == sequenceBeforeRefusal);
    // 거절된 폴링은 Input도 SDL 큐도 건드리지 않았다.
    CHECK(Input::CaptureSnapshot(window, 0.0f, 0.0f, false).keys[keyIndex]);
    CHECK(SDL_PeepEvents(nullptr, 0, SDL_PEEKEVENT, SDL_EVENT_KEY_UP, SDL_EVENT_KEY_UP) >= 1);

    const molga::platform::NativeInputBatch down = host->TakeNativeInputBatch();
    const auto downTagged = Tagged(down, kTag, 2);
    REQUIRE(downTagged.size() == 1U);
    CHECK(downTagged[0].active);
    CHECK(down.FindSurface(window) != nullptr);
    // 두 번째 take는 씨앗까지 비어 있다.
    const molga::platform::NativeInputBatch empty = host->TakeNativeInputBatch();
    CHECK(empty.events.empty());
    CHECK(empty.surfaceStarts.empty());

    host->PollEvents();
    CHECK_FALSE(Input::CaptureSnapshot(window, 0.0f, 0.0f, false).keys[keyIndex]);
    // 이 두 번째 배치도 가져가지 않는다: take가 래치를 풀었으므로 다시 한 번 보고된다.
    host->PollEvents();
    host->PollEvents();
    CHECK(warnings() == 2U);
    const auto upTagged = Tagged(host->TakeNativeInputBatch(), kTag, 2);
    REQUIRE(upTagged.size() == 1U);
    CHECK_FALSE(upTagged[0].active);
    CHECK(upTagged[0].sequence > downTagged[0].sequence);

    // 이벤트 없이 씨앗만 있는 배치도 같은 규칙이다.
    host->PollEvents();
    host->PollEvents();
    CHECK(warnings() == 3U);
    CHECK(host->TakeNativeInputBatch().FindSurface(window) != nullptr);
    CHECK(diagnostics.Diagnostics().size() == 3U);
    CHECK(EngineShutdown(host, diagnostics) == EngineShutdownStatus::Complete);
}

// I4 (13.2 B1/D3=C): 시퀀스가 소진되면 SDL 큐에서 아무것도 꺼내지 않는다 — 번호 없는
// 이벤트도, 관찰도, 추가도 없다. 그러나 매 폴링의 BeginFrame과 첫 소진의 한 번 해제로
// 누른 상태가 영원히 남지 않는다. 큐의 quit/close는 더 이상 처리될 수 없다.
TEST_CASE("native sequence exhaustion clears Input edges and preserves the SDL queue") {
    using molga::platform::PeekNativeInputSequenceForTesting;
    using molga::platform::ScopedNativeInputSequenceForTesting;
    constexpr std::uint64_t kMax = std::numeric_limits<std::uint64_t>::max();
    constexpr std::uint64_t kTag = 0x7400000000000000ULL;

    // 호스트는 프로세스 서비스(SDL/Input/그래픽)를 쓰므로 A를 완전히 끝낸 뒤 B를 연다.
    std::uint64_t lastA = 0;
    {
        molga::text::VectorTextDiagnosticSink diagnosticsA;
        WindowConfig config;
        config.title = "Task 13.2 host A";
        config.visible = false;
        auto hostA = EngineInit(config, diagnosticsA);
        REQUIRE(hostA);
        Push(TaggedKey(SDL_EVENT_KEY_DOWN, hostA->WindowId(), SDL_SCANCODE_F16, kTag));
        hostA->PollEvents();
        const auto a = Tagged(hostA->TakeNativeInputBatch(), kTag, 1);
        REQUIRE(a.size() == 1U);
        lastA = a[0].sequence;
        CHECK(EngineShutdown(hostA, diagnosticsA) == EngineShutdownStatus::Complete);
    }

    molga::text::VectorTextDiagnosticSink diagnostics;
    WindowConfig config;
    config.title = "Task 13.2 host B";
    config.visible = false;
    auto host = EngineInit(config, diagnostics);
    REQUIRE(host);
    const auto window = host->WindowId();
    DrainHost(*host);
    Input::InitializeDefaultActions();
    Input::ProcessWindowFocus(window, true);

    // 처리된 프레임에서 키, 마우스, 패드, 행동, 스크롤을 누른 상태로 둔다.
    Push(TaggedKey(SDL_EVENT_KEY_DOWN, window, SDL_SCANCODE_F16, kTag + 1));
    SDL_Event press{};
    press.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    press.common.timestamp = kTag + 2;
    press.button.windowID = window;
    press.button.button = SDL_BUTTON_LEFT;
    Push(press);
    SDL_Event wheel{};
    wheel.type = SDL_EVENT_MOUSE_WHEEL;
    wheel.common.timestamp = kTag + 3;
    wheel.wheel.windowID = window;
    wheel.wheel.y = 3.0f;
    Push(wheel);
    host->PollEvents();
    const auto seeded = Tagged(host->TakeNativeInputBatch(), kTag + 1, 3);
    REQUIRE(seeded.size() == 3U);
    CHECK(seeded[0].sequence > lastA);
    // 선택된 패드가 없으므로 패드 상태는 Input에 직접 둔다(남은 상태를 흉내 낸다).
    Input::ProcessGamepadButtonEvent(Input::GamepadButton::South, true);
    Input::ProcessGamepadAxisEvent(Input::GamepadAxis::LeftX, 0.5f);
    Input::Update();
    REQUIRE(Input::GetKey(Input::KeyCode::F16));
    REQUIRE(Input::GetMouseButton(Input::MouseButton::Left));
    REQUIRE(Input::GetAction("Jump"));
    REQUIRE(Input::GetAction("Fire"));
    REQUIRE(Input::GetAxis("Horizontal") != 0.0f);
    REQUIRE(Input::GetScrollY() == 3.0f);
    // 다음 프레임의 스크롤이 소진 뒤까지 남아 있게 한다.
    Input::ProcessScrollEvent(window, 0.0f, 5.0f);

    const auto blockers = [&]() {
        return CountDiagnostics(diagnostics, TextDiagnosticCode::TextInputUnavailable,
                                TextSeverity::Blocker, "platform.input");
    };
    const auto checkCleared = [&]() {
        CHECK_FALSE(Input::GetKey(Input::KeyCode::F16));
        CHECK_FALSE(Input::GetKeyDown(Input::KeyCode::F16));
        CHECK_FALSE(Input::GetKeyUp(Input::KeyCode::F16));
        CHECK_FALSE(Input::GetMouseButton(Input::MouseButton::Left));
        CHECK_FALSE(Input::GetMouseButtonDown(Input::MouseButton::Left));
        CHECK_FALSE(Input::GetMouseButtonUp(Input::MouseButton::Left));
        CHECK_FALSE(Input::GetAction("Jump"));
        CHECK_FALSE(Input::GetActionDown("Jump"));
        CHECK_FALSE(Input::GetActionUp("Jump"));
        CHECK_FALSE(Input::GetAction("Fire"));
        CHECK_FALSE(Input::GetActionUp("Fire"));
        CHECK(Input::GetAxis("Horizontal") == 0.0f);
        CHECK(Input::GetScrollX() == 0.0f);
        CHECK(Input::GetScrollY() == 0.0f);
    };

    {
        ScopedNativeInputSequenceForTesting guard(kMax);
        int observed = 0;
        host->SetNativeEventObserver(
            [&observed](const void*, const NativeInputEvent&) { ++observed; });
        SDL_Event quit{};
        quit.type = SDL_EVENT_QUIT;
        Push(quit);
        SDL_Event close{};
        close.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
        close.window.windowID = window;
        Push(close);

        // 프로덕션 루프처럼 매 프레임 take 뒤 Input을 갱신한다. 해제가 창별 원시 상태까지
        // 닿지 않으면 다음 갱신이 누른 키를 다시 읽는다.
        // 해제는 멱등이라 상태만으로는 "정확히 한 번"이 보이지 않는다. 횟수로 고정한다.
        const std::uint64_t releasesBefore = Input::ReleaseAllCountForTesting();
        host->PollEvents();
        CHECK(Input::ReleaseAllCountForTesting() == releasesBefore + 1U);
        const auto first = host->TakeNativeInputBatch();
        Input::Update();
        CHECK(first.events.empty());
        CHECK(first.FindSurface(window) != nullptr);
        CHECK(blockers() == 1U);
        // 첫 소진 프레임에는 해제 가장자리가 보일 수 있다. 두 번째 프레임부터는 없다.
        CHECK_FALSE(Input::GetKey(Input::KeyCode::F16));

        host->PollEvents();
        const auto second = host->TakeNativeInputBatch();
        Input::Update();
        CHECK(second.events.empty());
        checkCleared();

        host->PollEvents();
        (void)host->TakeNativeInputBatch();
        Input::Update();
        checkCleared();
        // 뒤의 소진 폴링은 BeginFrame만 하고 다시 해제하지 않는다.
        CHECK(Input::ReleaseAllCountForTesting() == releasesBefore + 1U);

        CHECK(observed == 0);
        CHECK(PeekNativeInputSequenceForTesting() == kMax);
        CHECK(blockers() == 1U);
        CHECK_FALSE(host->ShouldClose());
        // 큐는 보존되었다: quit과 close가 그대로 남아 있다.
        CHECK(SDL_PeepEvents(nullptr, 0, SDL_PEEKEVENT, SDL_EVENT_QUIT, SDL_EVENT_QUIT) >= 1);
        CHECK(SDL_PeepEvents(nullptr, 0, SDL_PEEKEVENT, SDL_EVENT_WINDOW_CLOSE_REQUESTED,
                             SDL_EVENT_WINDOW_CLOSE_REQUESTED) >= 1);
        host->SetNativeEventObserver({});
    }
    const auto& blocker = diagnostics.Diagnostics().back();
    CHECK(blocker.remediation.find("restart the process") != std::string::npos);
    CHECK(diagnostics.Diagnostics().size() == 1U);
    Input::ProcessGamepadAxisEvent(Input::GamepadAxis::LeftX, 0.0f);
    CHECK(EngineShutdown(host, diagnostics) == EngineShutdownStatus::Complete);
}

// I4의 경계: MAX-1이면 MAX를 정확히 한 번 내고 같은 fail-closed로 간다. 0은 결코 나오지 않는다.
TEST_CASE("the last native sequence is issued once and never wraps to zero") {
    using molga::platform::PeekNativeInputSequenceForTesting;
    using molga::platform::ScopedNativeInputSequenceForTesting;
    constexpr std::uint64_t kMax = std::numeric_limits<std::uint64_t>::max();
    molga::text::VectorTextDiagnosticSink diagnostics;
    WindowConfig config;
    config.title = "Task 13.2 last sequence";
    config.visible = false;
    auto host = EngineInit(config, diagnostics);
    REQUIRE(host);
    const auto window = host->WindowId();
    DrainHost(*host);
    Input::ProcessWindowFocus(window, true);
    {
        ScopedNativeInputSequenceForTesting guard(kMax - 1);
        Push(TaggedKey(SDL_EVENT_KEY_DOWN, window, SDL_SCANCODE_F17, 0x7500000000000000ULL));
        Push(TaggedKey(SDL_EVENT_KEY_UP, window, SDL_SCANCODE_F17, 0x7500000000000001ULL));
        const std::uint64_t releasesBefore = Input::ReleaseAllCountForTesting();
        host->PollEvents();
        // MAX로 누름을 받은 바로 그 폴링에서 소진된다. 놓기는 큐에 남으므로 해제가 없으면
        // F17이 영원히 눌린 채 남는다.
        CHECK(Input::ReleaseAllCountForTesting() == releasesBefore + 1U);
        Input::Update();
        CHECK_FALSE(Input::GetKey(Input::KeyCode::F17));
        CHECK_FALSE(Input::CaptureSnapshot(window, 0.0f, 0.0f, false)
                        .keys[static_cast<std::size_t>(Input::KeyCode::F17)]);
        const auto batch = host->TakeNativeInputBatch();
        // 첫 예약이 MAX이고 그것으로 꺼낸 이벤트 하나만 들어온다. 다음 예약은 실패한다.
        REQUIRE(batch.events.size() == 1U);
        CHECK(batch.events[0].sequence == kMax);
        CHECK(PeekNativeInputSequenceForTesting() == kMax);
        CHECK(CountDiagnostics(diagnostics, TextDiagnosticCode::TextInputUnavailable,
                               TextSeverity::Blocker, "platform.input") == 1U);
        host->PollEvents();
        CHECK(host->TakeNativeInputBatch().events.empty());
        CHECK(CountDiagnostics(diagnostics, TextDiagnosticCode::TextInputUnavailable,
                               TextSeverity::Blocker, "platform.input") == 1U);
    }
    CHECK(EngineShutdown(host, diagnostics) == EngineShutdownStatus::Complete);
}

// I5: 포커스 상실 전환은 같은 이벤트에 붙고, 관찰자와 배치가 같은 값을 본다. 소유자가 없어도
// 값은 있다(NoChange, 게시 없음). 다른 종류에는 전환이 없다.
TEST_CASE("focus loss attaches the arbiter transition to the same native event") {
    molga::text::VectorTextDiagnosticSink diagnostics;
    WindowConfig config;
    config.title = "Task 13.2 focus loss";
    config.visible = false;
    auto host = EngineInit(config, diagnostics);
    REQUIRE(host);
    const auto window = host->WindowId();
    DrainHost(*host);
    auto& arbiter = host->TextInput();

    std::vector<std::pair<std::uint64_t, std::optional<TextInputOwnerTransition>>> observed;
    host->SetNativeEventObserver([&](const void*, const NativeInputEvent& metadata) {
        if (metadata.nativeType == static_cast<std::uint32_t>(SDL_EVENT_WINDOW_FOCUS_LOST)) {
            observed.emplace_back(metadata.sequence, metadata.textInputOwnerTransition);
        }
    });
    const auto loseFocus = [&](std::uint64_t tag) {
        SDL_Event lost{};
        lost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
        lost.common.timestamp = tag;
        lost.window.windowID = window;
        Push(lost);
        host->PollEvents();
        const auto batch = host->TakeNativeInputBatch();
        for (const NativeInputEvent& event : batch.events) {
            if (event.nativeType != static_cast<std::uint32_t>(SDL_EVENT_WINDOW_FOCUS_LOST)) {
                CHECK_FALSE(event.textInputOwnerTransition.has_value());
            }
        }
        const auto tagged = Tagged(batch, tag, 1);
        REQUIRE(tagged.size() == 1U);
        CHECK(tagged[0].kind == NativeInputEventKind::WindowFocus);
        CHECK_FALSE(tagged[0].active);
        // UI 운반을 거쳐도 같은 이벤트 자리에 같은 전환 값이 그대로 있다.
        const auto mapping = molga::ui::MakeStandaloneSurfaceMapping(
            molga::OutputPresentationLayout::IntegerFit({64, 64}, {64, 64}), 1,
            {0, 0, 64, 64});
        REQUIRE(mapping.has_value());
        molga::text::VectorTextDiagnosticSink mapSink;
        const auto input =
            molga::ui::MapNativeInputBatch(batch, window, *mapping, 1.0, 1.0, mapSink);
        REQUIRE(input.has_value());
        REQUIRE(input->orderedEvents.size() == batch.events.size());
        bool mapped = false;
        for (std::size_t i = 0; i < batch.events.size(); ++i) {
            CHECK(input->orderedEvents[i].sequence == batch.events[i].sequence);
            CHECK(input->orderedEvents[i].textInputOwnerTransition ==
                  batch.events[i].textInputOwnerTransition);
            if (batch.events[i].sequence == tagged[0].sequence) mapped = true;
        }
        CHECK(mapped);
        return tagged[0];
    };

    SUBCASE("runtime owner loss retires with cancellation") {
        const auto acquired = arbiter.SetOwner(RuntimeRequest(window, RuntimeTarget(31, 32)));
        REQUIRE(acquired.current.has_value());
        const auto event = loseFocus(0x7600000000000000ULL);
        REQUIRE(event.textInputOwnerTransition.has_value());
        const auto& transition = *event.textInputOwnerTransition;
        CHECK(transition.status == TextInputOwnerTransitionStatus::Applied);
        CHECK(transition.retired == acquired.current);
        CHECK_FALSE(transition.current.has_value());
        CHECK(transition.boundaryPublished);
        CHECK(transition.boundarySequence > acquired.boundarySequence);
        CHECK(transition.boundarySequence >= event.sequence);
        CHECK(transition.cancelEngineComposition);
        CHECK_FALSE(arbiter.CurrentOwner(window).has_value());
        REQUIRE(observed.size() == 1U);
        CHECK(observed[0].first == event.sequence);
        CHECK(observed[0].second == event.textInputOwnerTransition);

        // 소유자 없는(반복) 상실도 값이 있다: NoChange, 게시 없음, 토큰 없음, 취소 없음.
        const auto again = loseFocus(0x7600000000000001ULL);
        REQUIRE(again.textInputOwnerTransition.has_value());
        CHECK(again.textInputOwnerTransition->status == TextInputOwnerTransitionStatus::NoChange);
        CHECK_FALSE(again.textInputOwnerTransition->boundaryPublished);
        CHECK_FALSE(again.textInputOwnerTransition->retired.has_value());
        CHECK_FALSE(again.textInputOwnerTransition->current.has_value());
        CHECK_FALSE(again.textInputOwnerTransition->cancelEngineComposition);
        REQUIRE(observed.size() == 2U);
        CHECK(observed[1].second == again.textInputOwnerTransition);
    }
    SUBCASE("editor owner loss retires without engine cancellation") {
        const auto acquired = arbiter.SetOwner(EditorRequest(window));
        REQUIRE(acquired.current.has_value());
        const auto event = loseFocus(0x7600000000000002ULL);
        REQUIRE(event.textInputOwnerTransition.has_value());
        CHECK(event.textInputOwnerTransition->status == TextInputOwnerTransitionStatus::Applied);
        CHECK(event.textInputOwnerTransition->retired == acquired.current);
        CHECK(event.textInputOwnerTransition->boundaryPublished);
        CHECK_FALSE(event.textInputOwnerTransition->cancelEngineComposition);
    }
    host->SetNativeEventObserver({});
    CHECK(diagnostics.Diagnostics().empty());
    CHECK(EngineShutdown(host, diagnostics) == EngineShutdownStatus::Complete);
}

// I6 (D5=A): 실제 파괴만 중재기 상태를 지운다. 관찰 시점에 소유자는 이미 없고, 죽은 창에
// 플랫폼 호출을 하지 않으며, 파괴는 FOCUS_LOST를 만들지 않는다. 닫기 요청은 지우지 않는다.
TEST_CASE("only actual window destruction erases text input state") {
    molga::text::VectorTextDiagnosticSink diagnostics;
    WindowConfig config;
    config.title = "Task 13.2 window destruction";
    config.visible = false;
    auto host = EngineInit(config, diagnostics);
    REQUIRE(host);
    const auto window = host->WindowId();
    auto& arbiter = host->TextInput();

    SDL_Window* secondary = SDL_CreateWindow("Task 13.2 detached", 64, 64, SDL_WINDOW_HIDDEN);
    REQUIRE_MESSAGE(secondary != nullptr, SDL_GetError());
    const molga::WindowId secondaryId = SDL_GetWindowID(secondary);
    DrainHost(*host);
    const auto acquired = arbiter.SetOwner(RuntimeRequest(secondaryId, RuntimeTarget(41, 42)));
    REQUIRE(acquired.status == TextInputOwnerTransitionStatus::Applied);
    REQUIRE(acquired.current.has_value());
    const TextInputOwnerToken oldToken = *acquired.current;

    bool sawDestroyed = false;
    bool ownerAbsentAtObservation = false;
    bool sawSecondaryFocusLoss = false;
    host->SetNativeEventObserver([&](const void*, const NativeInputEvent& metadata) {
        if (metadata.windowId != secondaryId) return;
        if (metadata.nativeType == static_cast<std::uint32_t>(SDL_EVENT_WINDOW_DESTROYED)) {
            sawDestroyed = true;
            ownerAbsentAtObservation = !arbiter.CurrentOwner(secondaryId).has_value();
            CHECK(metadata.kind == NativeInputEventKind::Other);
        }
        if (metadata.nativeType == static_cast<std::uint32_t>(SDL_EVENT_WINDOW_FOCUS_LOST)) {
            sawSecondaryFocusLoss = true;
        }
    });
    SDL_DestroyWindow(secondary);
    for (int i = 0; i < 4 && !sawDestroyed; ++i) {
        host->PollEvents();
        (void)host->TakeNativeInputBatch();
    }
    host->SetNativeEventObserver({});
    CHECK(sawDestroyed);
    CHECK(ownerAbsentAtObservation);
    CHECK_FALSE(sawSecondaryFocusLoss);
    // 지운 뒤 옛 토큰은 낡았다: 조용히 거절하고 죽은 창을 부르지 않는다.
    CHECK(arbiter.Release(oldToken).status == TextInputOwnerTransitionStatus::Rejected);
    CHECK(diagnostics.Diagnostics().empty());

    // 닫기 요청은 파괴가 아니다: 소유자를 지우지 않는다.
    const auto main = arbiter.SetOwner(RuntimeRequest(window, RuntimeTarget(43, 44)));
    REQUIRE(main.current.has_value());
    SDL_Event close{};
    close.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    close.window.windowID = window;
    Push(close);
    host->PollEvents();
    (void)host->TakeNativeInputBatch();
    CHECK(host->ShouldClose());
    CHECK(arbiter.CurrentOwner(window) == main.current);
    // 주 창 해체는 SDL_Quit 전에 상태를 지운다. 죽은 창에 Clear/Stop을 부르면 오류 진단이
    // 남는다.
    CHECK(EngineShutdown(host, diagnostics) == EngineShutdownStatus::Complete);
    CHECK(diagnostics.Diagnostics().empty());
}

// I7: 실제 SDL 창에서 어댑터의 네 호출. 영역은 창 좌표로 변환된 값이 SDL에 저장된다.
// Cocoa는 커서 인자를 쓰지 않으므로 저장 값으로만 확인한다(시각적 후보 위치는 14.3).
TEST_CASE("the SDL text input adapter drives real SDL text input on a live window") {
    molga::text::VectorTextDiagnosticSink diagnostics;
    WindowConfig config;
    config.title = "Task 13.2 SDL adapter";
    config.width = 320;
    config.height = 180;
    config.visible = false;
    auto host = EngineInit(config, diagnostics);
    REQUIRE(host);
    const auto window = host->WindowId();
    SDL_Window* sdlWindow = SDL_GetWindowFromID(window);
    REQUIRE(sdlWindow != nullptr);
    const auto scale = molga::ResolveWindowPixelsPerPoint(host->Metrics());
    REQUIRE(scale.has_value());
    MESSAGE("window pixels per point: " << scale->x << " x " << scale->y);

    molga::platform::SdlTextInputPlatform platform;
    std::string error = "stale";
    CHECK(platform.StartTextInput(window, error));
    CHECK(error.empty());
    CHECK(SDL_TextInputActive(sdlWindow));

    const molga::PixelRectU32 rect{20, 40, 101, 30};
    error = "stale";
    CHECK(platform.SetTextInputArea(window, rect, 101, error));
    CHECK(error.empty());
    const auto expected = molga::platform::detail::ConvertTextInputAreaToWindowCoordinates(
        rect, 101, scale->x, scale->y);
    REQUIRE(expected.has_value());
    if (scale->x == 2.0 && scale->y == 2.0) {
        CHECK(expected->x == 10);
        CHECK(expected->width == 51);
        CHECK(expected->cursor == 51);
    } else if (scale->x == 1.0 && scale->y == 1.0) {
        CHECK(expected->x == 20);
        CHECK(expected->width == 101);
        CHECK(expected->cursor == 101);
    }
    SDL_Rect stored{};
    int cursor = -1;
    REQUIRE(SDL_GetTextInputArea(sdlWindow, &stored, &cursor));
    CHECK(stored.x == expected->x);
    CHECK(stored.y == expected->y);
    CHECK(stored.w == expected->width);
    CHECK(stored.h == expected->height);
    CHECK(cursor == expected->cursor);

    // 표현할 수 없는 영역은 SDL을 부르지 않는다: 저장된 영역이 그대로다.
    for (const auto& [badRect, badCursor] :
         {std::pair<molga::PixelRectU32, std::int32_t>{rect, 102},
          {rect, -1},
          {molga::PixelRectU32{std::numeric_limits<std::uint32_t>::max(), 0, 1, 0}, 0}}) {
        error.clear();
        CHECK_FALSE(platform.SetTextInputArea(window, badRect, badCursor, error));
        CHECK_FALSE(error.empty());
        SDL_Rect unchanged{};
        int unchangedCursor = -1;
        REQUIRE(SDL_GetTextInputArea(sdlWindow, &unchanged, &unchangedCursor));
        CHECK(unchanged.x == stored.x);
        CHECK(unchanged.y == stored.y);
        CHECK(unchanged.w == stored.w);
        CHECK(unchanged.h == stored.h);
        CHECK(unchangedCursor == cursor);
    }

    CHECK(platform.ClearComposition(window, error));
    CHECK(platform.StopTextInput(window, error));
    CHECK(error.empty());
    CHECK_FALSE(SDL_TextInputActive(sdlWindow));

    // 없는 창: 충돌 없이 거짓과 복사된 오류다.
    const molga::WindowId missing = window + 100000;
    for (int op = 0; op < 4; ++op) {
        CAPTURE(op);
        error.clear();
        bool ok = true;
        switch (op) {
            case 0: ok = platform.StartTextInput(missing, error); break;
            case 1: ok = platform.StopTextInput(missing, error); break;
            case 2: ok = platform.ClearComposition(missing, error); break;
            default: ok = platform.SetTextInputArea(missing, rect, 0, error); break;
        }
        CHECK_FALSE(ok);
        CHECK_FALSE(error.empty());
    }
    CHECK(diagnostics.Diagnostics().empty());
    CHECK(EngineShutdown(host, diagnostics) == EngineShutdownStatus::Complete);
}

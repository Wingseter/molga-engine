#pragma once

#include "Platform/NativeInputEvent.h"
#include "Platform/Window.h"
#include "Rendering/GraphicsDevice.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class ImGuiLayer;
class Renderer;
class TextRenderer;
namespace molga::text { class TextDiagnosticSink; }
namespace molga::platform { class TextInputArbiter; }

// ── Task 11.2 Step 7f: 실패할 수 있고 재시도할 수 있는 종료 ──────────────────
// Complete만이 host를 놓는다. 두 실패는 host/장치 수명 객체를 살려 둔 채
// blocker(ReferenceInvalid) 하나를 낸다. 호출자는 실패하는 최종 종료 코드를
// 기록하고, 자기가 아는 외부 스냅샷/page 소유자만 놓은 뒤, **같은 host로**
// 다시 시도한다. 결과가 Complete가 아닌 동안에는 돌아가지도, 예외로 소유자
// 범위를 벗어나지도, 진단 sink나 텍스트 런타임 guard를 파괴하지도, host를
// 강제로 reset하지도 않는다.
enum class EngineShutdownStatus : std::uint8_t {
    Complete,
    GpuDrainFailed,
    ExternalGpuLifetime,
};

struct WindowConfig {
    std::string title = "Molga Engine";
    int width = 800;
    int height = 600;
    bool fullscreen = false;
    bool resizable = true;
    bool visible = true;
    molga::GraphicsBackend graphicsBackend = molga::GraphicsBackend::SdlGpu;
    bool graphicsValidation = false;
};

class EngineHost {
public:
    struct Impl;
    // Task 13.2: 관찰자는 SDL 원본과 함께 이미 도장 찍힌 메타데이터를 받는다. 참조는 호출
    // 동안만 유효하고, 관찰자는 Input이 이 이벤트를 반영하기 **전에** 불린다. 관찰자 안의
    // 소유자 변경은 뒤에 꺼낼 이벤트에만 영향을 준다.
    using NativeEventObserver = std::function<void(
        const void* rawSdlEvent,
        const molga::platform::NativeInputEvent& stampedMetadata)>;

    ~EngineHost();

    EngineHost(const EngineHost&) = delete;
    EngineHost& operator=(const EngineHost&) = delete;

    // 이벤트를 폴링해 Input에 먹이고, 같은 이벤트를 값으로 모은 배치를 쌓는다.
    // 앞 배치를 TakeNativeInputBatch로 가져가지 않았으면 폴링하지 않는다(배치마다
    // ReferenceInvalid 경고 1회, init sink로).
    //
    // Task 13.2: 이벤트 하나마다 번역 -> 텍스트 도장/포커스 상실 전환/파괴 지움 -> 관찰자 ->
    // Input -> 배치 추가 순서다. 시퀀스는 SDL에서 꺼내기 **전에** 예약한다. 할당기가
    // 소진되면 아무것도 꺼내지 않고(큐의 quit/close도 처리되지 않는다), 첫 소진에서 누른
    // 입력을 한 번 놓고 Blocker 하나를 낸다. 해결은 프로세스 재시작뿐이다.
    void PollEvents();
    // 마지막 폴링의 순서 있는 배치를 정확히 한 번 넘긴다. 두 번째는 빈 배치다.
    molga::platform::NativeInputBatch TakeNativeInputBatch();
    bool ShouldClose() const;
    void RequestClose();
    void SetTitle(const std::string& title);
    molga::WindowId WindowId() const;
    molga::WindowMetrics Metrics() const;
    molga::WindowPointerState Pointer() const;
    const molga::GraphicsDeviceInfo& GraphicsInfo() const;
    molga::GraphicsDevice& Graphics();
    const molga::GraphicsDevice& Graphics() const;
    molga::BeginFrameResult BeginFrame();
    bool RenderCapabilityFrame(float r, float g, float b, float a = 1.0f);
    void SetNativeEventObserver(NativeEventObserver observer);
    // ── Task 13.2: 프로세스의 유일한 프로덕션 텍스트 입력 중재기 ────────────
    // host가 SDL 어댑터와 함께 소유하고, 참조만 빌려준다. 빌린 참조는 host보다
    // 오래 살 수 없다 — 중재기는 SDL_Quit 전에 host와 함께 사라진다.
    molga::platform::TextInputArbiter& TextInput() noexcept;

    // ── Task 11.2 Step 7g: 종료 순서가 알아야 하는 소유자들 ─────────────────
    // Renderer와 TextRenderer는 진입점이 소유한다. host는 이름만 든다 — 값을
    // 들면 host가 두 번째 소유자가 되어 진입점의 reset이 실제로는 아무것도
    // 놓지 않게 된다. 등록하지 않으면 그 단계는 건너뛴다.
    void RegisterGpuConsumers(Renderer* renderer, TextRenderer* textRenderer);
    // 엔진이 소유한 최신 UI 스냅샷을 놓는 방법. Game View/런타임/에디터가
    // 자기 최신 결과를 들고 있는 자리를 여기 등록한다. 등록된 것이 없으면
    // 이 단계는 아무것도 놓지 않으며, 그 사실 자체가 blocker는 아니다.
    void RegisterEngineSnapshotReleaser(std::function<void()> releaser);
    // 단계 기계 자체. EngineShutdown이 부르며, Complete일 때만 host를 놓을 수
    // 있다. 멱등하다: 이미 Complete면 곧바로 Complete다.
    EngineShutdownStatus TearDownGpu(molga::text::TextDiagnosticSink& sink);

private:
    explicit EngineHost(std::unique_ptr<Impl> impl);
    void* NativeWindowHandle() const;

    std::unique_ptr<Impl> impl_;

    friend class ImGuiLayer;
    friend std::unique_ptr<EngineHost> EngineInit(
        const WindowConfig& config, molga::text::TextDiagnosticSink& diagnostics);
};

// Initialize SDL3, create the requested platform graphics device, and
// initialize the engine subsystems. The returned host owns the complete
// platform lifetime.
//
// Task 13.2: sink는 필수다. host가 소유한 텍스트 입력 중재기와 입력 폴링이 이
// sink로 진단을 내므로, 호출자는 sink를 host보다 먼저 선언해 더 오래 살게 한다.
// 숨은 sink를 쓰는 오버로드는 없다 — 있으면 진단이 아무도 보지 않는 곳으로 간다.
std::unique_ptr<EngineHost> EngineInit(
    const WindowConfig& config, molga::text::TextDiagnosticSink& diagnostics);

// ── Task 11.2 Step 7f/7g: 종료 순서는 이 함수 한 곳에만 있다 ────────────────
// Complete일 때만 host가 reset된다. 단계는 멱등하고 순서가 고정되어 있으며,
// 처음 성공한 GPU drain은 재시도를 건너 유지된다.
//
// void 오버로드는 없다. 있으면 결과를 무시하는 호출부가 하나 생기고, 그
// 호출부는 막힌 종료 위에서 그냥 진행한다.
EngineShutdownStatus EngineShutdown(std::unique_ptr<EngineHost>& host,
                                    molga::text::TextDiagnosticSink& sink);

namespace molga {
namespace detail {

// SDL 이벤트 번역이 호스트에서 빌려 와야 하는 값. 창 없이도 시험할 수 있게
// 호스트 상태를 직접 읽지 않고 이 값으로 받는다.
struct NativeTranslateContext {
    // 호스트가 연 게임패드 인스턴스 id. 0이면 열린 장치가 없다.
    std::uint32_t gamepadInstanceId = 0;
    // 게임패드 이벤트는 창이 없다. 호스트가 키보드 포커스 창으로 도장 찍고,
    // 포커스 창이 없으면 0이다(UI는 이를 외부 이벤트로 감사만 한다).
    molga::WindowId gamepadWindowId = 0;
};

// SDL 이벤트 하나를 값으로 옮긴다. rawSdlEvent는 const SDL_Event*다.
//
// Task 13.2 (D2=A): 실제로 꺼낸 이벤트는 언제나 값이 된다. UI가 보지 않는 종류, 열린
// 장치가 아닌 게임패드, 알 수 없는 버튼/축은 행동할 수 없는 Other다. nullopt는 잘못된
// 입력(널 이벤트, 시퀀스 0)뿐이다. 텍스트/편집은 UTF-8을 소유하는 복사본으로 옮기므로
// 할당할 수 있다 — noexcept가 아니다. 도장은 찍지 않는다(호스트의 중재기 몫이다).
std::optional<molga::platform::NativeInputEvent> TranslateNativeInputEvent(
    const void* rawSdlEvent, std::uint64_t sequence,
    const NativeTranslateContext& context);

// Renderer.h의 종료 단계 hook과 같은 규칙이고 같은 이유로 출하되는 빌드에
// 남는다: 관찰 대상이 프로덕션 종료 경로 그 자체이고, 단계 사이의 순서는
// 함수가 돌아온 뒤에 남은 것을 세는 것으로는 구별되지 않는다.
using EngineShutdownStageHook = void (*)(const char* stage);
void SetEngineShutdownStageHookForTest(EngineShutdownStageHook) noexcept;
// 단계를 알린다. 널 hook이면 아무 일도 하지 않는다. 공유 종료 함수
// (ShutdownRendererThenTextGpuResources)가 자기 단계를 여기로 보내므로, 순서
// 로그는 host 쪽과 renderer/텍스트 쪽이 한 벌로 남는다.
void NotifyEngineShutdownStage(const char* stage) noexcept;

} // namespace detail
} // namespace molga

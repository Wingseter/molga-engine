#include "UI/UISurfaceCoordinateMapping.h"

#include "Systems/Input.h"
#include "Text/TextDiagnostic.h"
#include "UI/UIInputRouter.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace molga::ui {

namespace {

constexpr const char* kSubsystem = "ui.frame";

void Report(molga::text::TextDiagnosticSink& sink,
            molga::text::TextDiagnosticCode code, std::string message,
            std::string remediation) {
    molga::text::TextDiagnostic diagnostic;
    diagnostic.code = code;
    diagnostic.severity = molga::text::TextSeverity::Error;
    diagnostic.subsystem = kSubsystem;
    diagnostic.message = std::move(message);
    diagnostic.remediation = std::move(remediation);
    sink.Report(std::move(diagnostic));
}

bool PositiveFinite(double value) noexcept {
    return std::isfinite(value) && value > 0.0;
}

// 논리 해상도 -> 캔버스 FixedRect / 물리(출력) 사각형. 넘치면 nullopt.
std::optional<UIPhysicalTransform> MakeCanvasToOutput(
    const molga::OutputPresentationLayout& presentation,
    std::uint64_t deviceGeneration) noexcept {
    if (!presentation.IsValid()) return std::nullopt;
    const std::int64_t width = presentation.logicalSize.width;
    const std::int64_t height = presentation.logicalSize.height;
    constexpr std::int64_t kMaxRaw = std::numeric_limits<std::int32_t>::max();
    if (width <= 0 || height <= 0 || width * 64 > kMaxRaw ||
        height * 64 > kMaxRaw) {
        return std::nullopt;
    }
    UIPhysicalTransform transform;
    transform.logicalViewport.width =
        molga::Fixed26_6::FromRaw(static_cast<std::int32_t>(width * 64));
    transform.logicalViewport.height =
        molga::Fixed26_6::FromRaw(static_cast<std::int32_t>(height * 64));
    transform.physicalViewport = molga::PixelRectU32{
        0, 0, static_cast<std::uint32_t>(width),
        static_cast<std::uint32_t>(height)};
    transform.deviceGeneration = deviceGeneration;
    return transform;
}

// 순방향 변환이 쓸 수 있는 매핑인가. 역방향과 같은 값들이 같은 조건으로 유효해야 한다.
bool ForwardUsable(const UISurfaceCoordinateMapping& mapping) noexcept {
    const UIPhysicalTransform& transform = mapping.canvasToOutput;
    return transform.logicalViewport.width.Raw() > 0 &&
           transform.logicalViewport.height.Raw() > 0 &&
           transform.physicalViewport.width > 0 && transform.physicalViewport.height > 0 &&
           std::isfinite(mapping.outputOriginWindowPixelX) &&
           std::isfinite(mapping.outputOriginWindowPixelY) &&
           PositiveFinite(mapping.windowPixelsPerOutputPixelX) &&
           PositiveFinite(mapping.windowPixelsPerOutputPixelY);
}

// 캔버스 raw 좌표 하나 -> 연속 창 물리 픽셀. raw 끝점은 부르는 쪽이 int64로 더해 온다 —
// int32에서 먼저 더하면 넘친다. 출력 픽셀에서 반올림하지 않는다.
double ForwardAxis(std::int64_t raw, std::int32_t logicalMinRaw, std::int32_t logicalExtentRaw,
                   std::uint32_t physicalMin, std::uint32_t physicalExtent, double origin,
                   double scale) noexcept {
    const double output =
        static_cast<double>(physicalMin) +
        (static_cast<double>(raw) - static_cast<double>(logicalMinRaw)) *
            static_cast<double>(physicalExtent) / static_cast<double>(logicalExtentRaw);
    return origin + output * scale;
}

double ForwardX(const UISurfaceCoordinateMapping& mapping, std::int64_t raw) noexcept {
    const UIPhysicalTransform& transform = mapping.canvasToOutput;
    return ForwardAxis(raw, transform.logicalViewport.x.Raw(),
                       transform.logicalViewport.width.Raw(), transform.physicalViewport.x,
                       transform.physicalViewport.width, mapping.outputOriginWindowPixelX,
                       mapping.windowPixelsPerOutputPixelX);
}

double ForwardY(const UISurfaceCoordinateMapping& mapping, std::int64_t raw) noexcept {
    const UIPhysicalTransform& transform = mapping.canvasToOutput;
    return ForwardAxis(raw, transform.logicalViewport.y.Raw(),
                       transform.logicalViewport.height.Raw(), transform.physicalViewport.y,
                       transform.physicalViewport.height, mapping.outputOriginWindowPixelY,
                       mapping.windowPixelsPerOutputPixelY);
}

}  // namespace

std::optional<molga::PixelRectU32> UISurfaceCoordinateMapping::CanvasRectToWindowPixels(
    const molga::FixedRect& rect) const noexcept {
    if (!ForwardUsable(*this)) return std::nullopt;
    if (rect.width.Raw() <= 0 || rect.height.Raw() <= 0) return std::nullopt;
    const std::int64_t minRawX = rect.x.Raw();
    const std::int64_t minRawY = rect.y.Raw();
    const std::int64_t maxRawX = minRawX + rect.width.Raw();
    const std::int64_t maxRawY = minRawY + rect.height.Raw();
    // 연속 가장자리를 먼저 다 옮기고, 최종 창 픽셀에서 한 번만 바깥쪽으로 반올림한다.
    double minX = std::floor(ForwardX(*this, minRawX));
    double minY = std::floor(ForwardY(*this, minRawY));
    double maxX = std::ceil(ForwardX(*this, maxRawX));
    double maxY = std::ceil(ForwardY(*this, maxRawY));
    if (!std::isfinite(minX) || !std::isfinite(minY) || !std::isfinite(maxX) ||
        !std::isfinite(maxY)) {
        return std::nullopt;
    }
    // 전체 SDL 창 경계로만 자른다. 넓은 끝점이라 uint32 덧셈이 감기지 않는다.
    const double boundsMinX = static_cast<double>(sdlWindowBoundsPixels.x);
    const double boundsMinY = static_cast<double>(sdlWindowBoundsPixels.y);
    const double boundsMaxX = static_cast<double>(
        static_cast<std::uint64_t>(sdlWindowBoundsPixels.x) + sdlWindowBoundsPixels.width);
    const double boundsMaxY = static_cast<double>(
        static_cast<std::uint64_t>(sdlWindowBoundsPixels.y) + sdlWindowBoundsPixels.height);
    minX = std::max(minX, boundsMinX);
    minY = std::max(minY, boundsMinY);
    maxX = std::min(maxX, boundsMaxX);
    maxY = std::min(maxY, boundsMaxY);
    if (maxX <= minX || maxY <= minY) return std::nullopt;
    // 원점, 크기, 먼 가장자리가 모두 uint32여야 좁힐 수 있다.
    constexpr double kU32Max =
        static_cast<double>(std::numeric_limits<std::uint32_t>::max());
    if (minX < 0.0 || minY < 0.0 || maxX > kU32Max || maxY > kU32Max) return std::nullopt;
    return molga::PixelRectU32{static_cast<std::uint32_t>(minX),
                               static_cast<std::uint32_t>(minY),
                               static_cast<std::uint32_t>(maxX - minX),
                               static_cast<std::uint32_t>(maxY - minY)};
}

std::optional<std::int32_t> UISurfaceCoordinateMapping::CanvasCursorXToWindowPixel(
    molga::Fixed26_6 logicalX) const noexcept {
    if (!ForwardUsable(*this)) return std::nullopt;
    const double windowX = std::floor(ForwardX(*this, logicalX.Raw()));
    constexpr double kMin = static_cast<double>(std::numeric_limits<std::int32_t>::min());
    constexpr double kMax = static_cast<double>(std::numeric_limits<std::int32_t>::max());
    if (!std::isfinite(windowX) || windowX < kMin || windowX > kMax) return std::nullopt;
    return static_cast<std::int32_t>(windowX);
}

std::optional<molga::FixedPoint> UISurfaceCoordinateMapping::WindowPixelToCanvas(
    double windowPixelX, double windowPixelY) const noexcept {
    if (!std::isfinite(windowPixelX) || !std::isfinite(windowPixelY)) {
        return std::nullopt;
    }
    if (!PositiveFinite(windowPixelsPerOutputPixelX) ||
        !PositiveFinite(windowPixelsPerOutputPixelY) ||
        !std::isfinite(outputOriginWindowPixelX) ||
        !std::isfinite(outputOriginWindowPixelY)) {
        return std::nullopt;
    }
    if (visibleWindowPixelsValid &&
        (windowPixelX < visibleWindowPixelMinX ||
         windowPixelX >= visibleWindowPixelMaxX ||
         windowPixelY < visibleWindowPixelMinY ||
         windowPixelY >= visibleWindowPixelMaxY)) {
        return std::nullopt;
    }
    const double outputX =
        (windowPixelX - outputOriginWindowPixelX) / windowPixelsPerOutputPixelX;
    const double outputY =
        (windowPixelY - outputOriginWindowPixelY) / windowPixelsPerOutputPixelY;
    return canvasToOutput.ToLogicalPoint(outputX, outputY);
}

void UISurfaceCoordinateMapping::ClipVisibleWindowPixels(
    double minX, double minY, double maxX, double maxY) noexcept {
    if (!std::isfinite(minX) || !std::isfinite(minY) || !std::isfinite(maxX) ||
        !std::isfinite(maxY)) {
        // 빈 영역: 반열린 [0,0)에는 점이 없다.
        visibleWindowPixelsValid = true;
        visibleWindowPixelMinX = visibleWindowPixelMinY = 0.0;
        visibleWindowPixelMaxX = visibleWindowPixelMaxY = 0.0;
        return;
    }
    if (!visibleWindowPixelsValid) {
        visibleWindowPixelsValid = true;
        visibleWindowPixelMinX = minX;
        visibleWindowPixelMinY = minY;
        visibleWindowPixelMaxX = maxX;
        visibleWindowPixelMaxY = maxY;
        return;
    }
    visibleWindowPixelMinX = std::max(visibleWindowPixelMinX, minX);
    visibleWindowPixelMinY = std::max(visibleWindowPixelMinY, minY);
    visibleWindowPixelMaxX = std::min(visibleWindowPixelMaxX, maxX);
    visibleWindowPixelMaxY = std::min(visibleWindowPixelMaxY, maxY);
}

std::optional<UISurfaceCoordinateMapping> MakeEmbeddedSurfaceMapping(
    const molga::OutputPresentationLayout& presentation,
    double imageOriginWindowPointX, double imageOriginWindowPointY,
    double windowPixelsPerPointX, double windowPixelsPerPointY,
    double physicalPixelsPerTexel, std::uint64_t deviceGeneration,
    molga::PixelRectU32 sdlWindowBoundsPixels) noexcept {
    if (!std::isfinite(imageOriginWindowPointX) ||
        !std::isfinite(imageOriginWindowPointY) ||
        !PositiveFinite(windowPixelsPerPointX) ||
        !PositiveFinite(windowPixelsPerPointY) ||
        !PositiveFinite(physicalPixelsPerTexel)) {
        return std::nullopt;
    }
    const auto transform = MakeCanvasToOutput(presentation, deviceGeneration);
    if (!transform) return std::nullopt;

    // 이미지 원점의 창 물리 픽셀. 텍셀 하나 = physicalPixelsPerTexel 창 픽셀.
    const double imageOriginX = imageOriginWindowPointX * windowPixelsPerPointX;
    const double imageOriginY = imageOriginWindowPointY * windowPixelsPerPointY;
    UISurfaceCoordinateMapping mapping;
    mapping.canvasToOutput = *transform;
    mapping.outputOriginWindowPixelX =
        imageOriginX + presentation.contentRect.x * physicalPixelsPerTexel;
    mapping.outputOriginWindowPixelY =
        imageOriginY + presentation.contentRect.y * physicalPixelsPerTexel;
    // 논리 픽셀 하나 = presentation.scale 텍셀.
    mapping.windowPixelsPerOutputPixelX =
        physicalPixelsPerTexel * static_cast<double>(presentation.scale);
    mapping.windowPixelsPerOutputPixelY = mapping.windowPixelsPerOutputPixelX;
    mapping.visibleWindowPixelsValid = true;
    mapping.visibleWindowPixelMinX = imageOriginX;
    mapping.visibleWindowPixelMinY = imageOriginY;
    mapping.visibleWindowPixelMaxX =
        imageOriginX + presentation.framebufferSize.width * physicalPixelsPerTexel;
    mapping.visibleWindowPixelMaxY =
        imageOriginY + presentation.framebufferSize.height * physicalPixelsPerTexel;
    mapping.sdlWindowBoundsPixels = sdlWindowBoundsPixels;
    if (!std::isfinite(mapping.outputOriginWindowPixelX) ||
        !std::isfinite(mapping.outputOriginWindowPixelY) ||
        !std::isfinite(mapping.visibleWindowPixelMaxX) ||
        !std::isfinite(mapping.visibleWindowPixelMaxY)) {
        return std::nullopt;
    }
    return mapping;
}

std::optional<UISurfaceCoordinateMapping> MakeStandaloneSurfaceMapping(
    const molga::OutputPresentationLayout& presentation,
    std::uint64_t deviceGeneration,
    molga::PixelRectU32 sdlWindowBoundsPixels) noexcept {
    return MakeEmbeddedSurfaceMapping(presentation, 0.0, 0.0, 1.0, 1.0, 1.0,
                                      deviceGeneration, sdlWindowBoundsPixels);
}

void DropUnfocusedPanelInput(UIFrameInput& input) noexcept {
    input.orderedEvents.clear();
    input.pointerAtBatchStart = {};
    input.pointerAtBatchStartValid = false;
    input.nativeWindowFocusedAtBatchStart = false;
}

bool KeepFocusingPressSuffix(UIFrameInput& input, molga::WindowId nativeWindow) noexcept {
    const auto left = static_cast<std::uint32_t>(Input::MouseButton::Left);
    const auto first = std::find_if(
        input.orderedEvents.begin(), input.orderedEvents.end(),
        [&](const UIInputEvent& event) {
            return event.kind == UIInputEventKind::PointerButton &&
                   event.control == left && event.active &&
                   event.windowId == nativeWindow && event.logicalPointValid;
        });
    if (first == input.orderedEvents.end()) {
        DropUnfocusedPanelInput(input);
        return false;
    }
    input.orderedEvents.erase(input.orderedEvents.begin(), first);
    return true;
}

bool PointerDepartureNeededOnSurfaceChange(
    molga::WindowId previousWindow, std::uint64_t previousWorldGeneration,
    molga::WindowId nextWindow, std::uint64_t nextWorldGeneration) noexcept {
    if (previousWindow == 0 || previousWorldGeneration == 0) return false;
    return previousWindow != nextWindow ||
           previousWorldGeneration != nextWorldGeneration;
}

UIInputEvent MakeSyntheticPrimaryButtonEvent(std::uint64_t sequence,
                                             molga::WindowId windowId,
                                             molga::FixedPoint canvasPoint,
                                             bool pressed) noexcept {
    UIInputEvent event;
    event.sequence = sequence;
    event.traceOrdinal = 0;
    event.windowId = windowId;
    event.kind = UIInputEventKind::PointerButton;
    event.control = static_cast<std::uint32_t>(Input::MouseButton::Left);
    event.active = pressed;
    event.logicalPoint = canvasPoint;
    event.logicalPointValid = true;
    return event;
}

std::optional<molga::FixedPoint> SmokeClickPointForObject(
    const UISnapshot& snapshot, unsigned int objectId) noexcept {
    for (const UIHitTargetSnapshot& hit : snapshot.hitTargets) {
        if (hit.target.objectId != objectId || !hit.interactable) continue;
        std::int64_t minX = hit.logicalRect.x.Raw();
        std::int64_t minY = hit.logicalRect.y.Raw();
        std::int64_t maxX = minX + hit.logicalRect.width.Raw();
        std::int64_t maxY = minY + hit.logicalRect.height.Raw();
        if (hit.logicalClip) {
            const std::int64_t clipMinX = hit.logicalClip->x.Raw();
            const std::int64_t clipMinY = hit.logicalClip->y.Raw();
            minX = std::max(minX, clipMinX);
            minY = std::max(minY, clipMinY);
            maxX = std::min(maxX, clipMinX + hit.logicalClip->width.Raw());
            maxY = std::min(maxY, clipMinY + hit.logicalClip->height.Raw());
        }
        if (maxX <= minX || maxY <= minY) continue;
        // 반열린 구간 [min, max)의 중심. 정수 raw 중간값은 항상 구간 안이다.
        const std::int64_t centerX = minX + (maxX - minX) / 2;
        const std::int64_t centerY = minY + (maxY - minY) / 2;
        constexpr std::int64_t kRawMin = std::numeric_limits<std::int32_t>::min();
        constexpr std::int64_t kRawMax = std::numeric_limits<std::int32_t>::max();
        if (centerX < kRawMin || centerX > kRawMax || centerY < kRawMin ||
            centerY > kRawMax) {
            continue;
        }
        const molga::FixedPoint point{
            molga::Fixed26_6::FromRaw(static_cast<std::int32_t>(centerX)),
            molga::Fixed26_6::FromRaw(static_cast<std::int32_t>(centerY))};
        const UIHitTargetSnapshot* top = TopmostHitRecordAt(snapshot, point);
        if (top != nullptr && top->target.objectId == objectId) return point;
    }
    return std::nullopt;
}

std::optional<UIFrameInput> MapNativeInputBatch(
    const molga::platform::NativeInputBatch& batch,
    molga::WindowId surfaceWindowId, const UISurfaceCoordinateMapping& mapping,
    double windowPixelsPerPointX, double windowPixelsPerPointY,
    molga::text::TextDiagnosticSink& sink) {
    const molga::platform::NativeSurfaceBatchStart* seed =
        batch.FindSurface(surfaceWindowId);
    if (seed == nullptr) {
        Report(sink, molga::text::TextDiagnosticCode::ReferenceInvalid,
               "the native input batch has no unique batch-start seed for "
               "this surface window",
               "take the batch from the same host poll that covers the "
               "surface window");
        return std::nullopt;
    }

    UIFrameInput input;
    input.windowId = surfaceWindowId;
    input.nativeWindowFocusedAtBatchStart = seed->nativeWindowFocused;
    // 점 -> 픽셀 배율이 유한한 양수가 아니면 포인터 좌표를 믿을 수 없다. 진단 한 번,
    // 씨앗과 모든 이벤트의 포인터를 무효로 두고 순서·시퀀스·비포인터 필드는 그대로 옮긴다.
    const bool scaleUsable = PositiveFinite(windowPixelsPerPointX) &&
                             PositiveFinite(windowPixelsPerPointY);
    if (!scaleUsable) {
        Report(sink, molga::text::TextDiagnosticCode::LayoutInvalid,
               "the window pixels-per-point scale is not a finite positive "
               "number",
               "pass the window's pixel density; every pointer in this batch "
               "was left invalid");
    }
    // 씨앗은 이미 창 물리 픽셀이다. 없으면 (0,0)을 지어내지 않는다.
    if (scaleUsable && seed->pointerWindowPixelValid) {
        const auto point = mapping.WindowPixelToCanvas(
            static_cast<double>(seed->pointerWindowPixelX),
            static_cast<double>(seed->pointerWindowPixelY));
        if (point) {
            input.pointerAtBatchStart = *point;
            input.pointerAtBatchStartValid = true;
        }
    }

    bool nonFiniteReported = false;
    const auto reportNonFinite = [&]() {
        if (nonFiniteReported) return;
        nonFiniteReported = true;
        Report(sink, molga::text::TextDiagnosticCode::LayoutInvalid,
               "a native input event carried a non-finite or out-of-range "
               "pointer, scroll or axis value",
               "the value was ignored and its validity cleared; the sequence "
               "audit is unchanged");
    };
    const auto quantize = [&](float value) {
        const auto fixed = molga::Fixed26_6::FromFloat(value);
        if (!fixed) {
            reportNonFinite();
            return molga::Fixed26_6::FromRaw(0);
        }
        return *fixed;
    };

    // UIInputEventKind는 NativeInputEventKind와 열거 순서가 같다.
    using NK = molga::platform::NativeInputEventKind;
    static_assert(static_cast<int>(NK::Other) == static_cast<int>(UIInputEventKind::Other) &&
                  static_cast<int>(NK::WindowFocus) == static_cast<int>(UIInputEventKind::WindowFocus) &&
                  static_cast<int>(NK::PointerMotion) == static_cast<int>(UIInputEventKind::PointerMotion) &&
                  static_cast<int>(NK::PointerButton) == static_cast<int>(UIInputEventKind::PointerButton) &&
                  static_cast<int>(NK::Scroll) == static_cast<int>(UIInputEventKind::Scroll) &&
                  static_cast<int>(NK::Key) == static_cast<int>(UIInputEventKind::Key) &&
                  static_cast<int>(NK::GamepadButton) == static_cast<int>(UIInputEventKind::GamepadButton) &&
                  static_cast<int>(NK::GamepadAxis) == static_cast<int>(UIInputEventKind::GamepadAxis) &&
                  static_cast<int>(NK::TextEditing) == static_cast<int>(UIInputEventKind::TextEditing) &&
                  static_cast<int>(NK::TextCommit) == static_cast<int>(UIInputEventKind::TextCommit),
                  "native and UI event kinds must stay in the same order");
    input.orderedEvents.reserve(batch.events.size());
    for (const molga::platform::NativeInputEvent& native : batch.events) {
        using Kind = molga::platform::NativeInputEventKind;
        UIInputEvent event;
        event.sequence = native.sequence;
        event.traceOrdinal = 0;
        event.windowId = native.windowId;
        event.kind = static_cast<UIInputEventKind>(native.kind);
        event.nativeType = native.nativeType;
        event.control = native.control;
        event.keyModifiers = native.keyModifiers;
        event.active = native.active;
        // 값 그대로 복사한다. 매핑 시각의 소유자로 다시 찍으면 옛 소유자의 편집이 새
        // 소유자에게 흘러든다.
        if (native.text) {
            event.text = UITextInputEventPayload{
                native.text->utf8,
                native.text->editingStartUtf8Characters,
                native.text->editingLengthUtf8Characters,
                native.text->ownerAtIngest};
        }
        event.textInputOwnerTransition = native.textInputOwnerTransition;
        event.keyRepeat = native.keyRepeat;

        const bool pointerKind = native.kind == Kind::PointerMotion ||
                                 native.kind == Kind::PointerButton ||
                                 native.kind == Kind::Scroll;
        if (scaleUsable && pointerKind && native.windowId == surfaceWindowId) {
            const double pixelX =
                static_cast<double>(native.x) * windowPixelsPerPointX;
            const double pixelY =
                static_cast<double>(native.y) * windowPixelsPerPointY;
            if (!std::isfinite(pixelX) || !std::isfinite(pixelY)) {
                reportNonFinite();
            } else if (const auto point = mapping.WindowPixelToCanvas(pixelX, pixelY)) {
                event.logicalPoint = *point;
                event.logicalPointValid = true;
            }
            // 유한하지만 content 밖이면 무효(이탈)이고 진단은 없다.
        }
        if (native.kind == Kind::Scroll) {
            // 의미상 SDL 휠 값이다: 한 번만 양자화하고 배율을 곱하지 않는다.
            event.logicalDelta.x = quantize(native.deltaX);
            event.logicalDelta.y = quantize(native.deltaY);
        } else if (native.kind == Kind::GamepadAxis) {
            event.axisValue = quantize(native.axisValue);
        }
        input.orderedEvents.push_back(std::move(event));
    }
    return input;
}

}  // namespace molga::ui

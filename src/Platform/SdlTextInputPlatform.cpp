#include "Platform/SdlTextInputPlatform.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

namespace molga::platform {

namespace detail {

namespace {

constexpr double kIntMax = static_cast<double>(std::numeric_limits<int>::max());

// 비유한 값이나 SDL int 밖의 값을 좁히면 정의되지 않거나 감긴 좌표가 SDL로 간다.
bool FitsSdlInt(double value) noexcept {
    return std::isfinite(value) && value >= 0.0 && value <= kIntMax;
}

bool ValidScale(double scale) noexcept { return std::isfinite(scale) && scale > 0.0; }

}  // namespace

std::optional<SdlTextInputAreaValues> ConvertTextInputAreaToWindowCoordinates(
    molga::PixelRectU32 rect, std::int32_t cursorOffset, double windowPixelsPerPointX,
    double windowPixelsPerPointY) noexcept {
    if (!ValidScale(windowPixelsPerPointX) || !ValidScale(windowPixelsPerPointY)) {
        return std::nullopt;
    }
    // 부호 있는 넓은 산술로 비교한다. 좁힌 뒤 비교하면 음수 커서가 큰 부호 없는 값이 된다.
    const std::int64_t width = rect.width;
    const std::int64_t cursor = cursorOffset;
    if (cursor < 0 || cursor > width) return std::nullopt;

    // uint32 + uint32는 2^33 미만이라 double에서 정확하다. 32비트 덧셈은 감길 수 있다.
    const double x = static_cast<double>(rect.x);
    const double y = static_cast<double>(rect.y);
    const double farX = static_cast<double>(static_cast<std::uint64_t>(rect.x) + rect.width);
    const double farY = static_cast<double>(static_cast<std::uint64_t>(rect.y) + rect.height);

    const double x0 = std::floor(x / windowPixelsPerPointX);
    const double y0 = std::floor(y / windowPixelsPerPointY);
    // 원래 0인 크기를 바깥 반올림으로 한 칸 넓히지 않는다.
    const double x1 = rect.width == 0 ? x0 : std::ceil(farX / windowPixelsPerPointX);
    const double y1 = rect.height == 0 ? y0 : std::ceil(farY / windowPixelsPerPointY);
    if (!FitsSdlInt(x0) || !FitsSdlInt(y0) || !FitsSdlInt(x1) || !FitsSdlInt(y1)) {
        return std::nullopt;
    }

    const double convertedWidth = x1 - x0;
    double convertedCursor = 0.0;
    if (cursor == width) {
        // 줄 끝 caret은 변환된 먼 가장자리다. floor로 다시 계산하면 분수 가장자리에서
        // 한 칸 안쪽으로 밀린다.
        convertedCursor = convertedWidth;
    } else if (cursor != 0) {
        const double cursorPoint =
            std::floor((x + static_cast<double>(cursor)) / windowPixelsPerPointX);
        if (!std::isfinite(cursorPoint)) return std::nullopt;
        convertedCursor = std::clamp(cursorPoint - x0, 0.0, convertedWidth);
    }

    SdlTextInputAreaValues values;
    values.x = static_cast<int>(x0);
    values.y = static_cast<int>(y0);
    values.width = static_cast<int>(convertedWidth);
    values.height = static_cast<int>(y1 - y0);
    values.cursor = static_cast<int>(convertedCursor);
    return values;
}

}  // namespace detail

namespace {

// SDL_GetError는 다음 SDL 호출이 덮어쓰는 포인터다. 즉시 복사하고, 비어 있으면 무엇이
// 실패했는지라도 남긴다.
void CopySdlError(const char* call, molga::WindowId windowId, std::string& error) {
    const char* sdlError = SDL_GetError();
    if (sdlError != nullptr && sdlError[0] != '\0') {
        error = sdlError;
    } else {
        error = std::string(call) + " failed for window " + std::to_string(windowId);
    }
}

// 창은 호출마다 id로 찾는다. 이미 파괴된 창이면 어떤 수명 호출도 하지 않는다.
SDL_Window* ResolveWindow(molga::WindowId windowId, std::string& error) {
    SDL_Window* window = SDL_GetWindowFromID(windowId);
    if (window == nullptr) CopySdlError("SDL_GetWindowFromID", windowId, error);
    return window;
}

}  // namespace

bool SdlTextInputPlatform::ClearComposition(molga::WindowId windowId, std::string& error) {
    SDL_Window* window = ResolveWindow(windowId, error);
    if (window == nullptr) return false;
    if (!SDL_ClearComposition(window)) {
        CopySdlError("SDL_ClearComposition", windowId, error);
        return false;
    }
    error.clear();
    return true;
}

bool SdlTextInputPlatform::StopTextInput(molga::WindowId windowId, std::string& error) {
    SDL_Window* window = ResolveWindow(windowId, error);
    if (window == nullptr) return false;
    if (!SDL_StopTextInput(window)) {
        CopySdlError("SDL_StopTextInput", windowId, error);
        return false;
    }
    error.clear();
    return true;
}

bool SdlTextInputPlatform::StartTextInput(molga::WindowId windowId, std::string& error) {
    SDL_Window* window = ResolveWindow(windowId, error);
    if (window == nullptr) return false;
    if (!SDL_StartTextInput(window)) {
        CopySdlError("SDL_StartTextInput", windowId, error);
        return false;
    }
    error.clear();
    return true;
}

bool SdlTextInputPlatform::SetTextInputArea(molga::WindowId windowId, molga::PixelRectU32 rect,
                                            std::int32_t cursorOffset, std::string& error) {
    SDL_Window* window = ResolveWindow(windowId, error);
    if (window == nullptr) return false;
    // 포인터 매핑과 같은 배율 규칙(밀도 우선, 픽셀/논리 크기 대체)을 쓴다. 디스플레이 배율은
    // 창 픽셀 밀도가 아니므로 대신 쓰지 않는다.
    molga::WindowMetrics metrics;
    std::optional<molga::WindowPixelsPerPoint> scale;
    if (molga::QueryWindowMetrics(windowId, metrics)) {
        scale = molga::ResolveWindowPixelsPerPoint(metrics);
    }
    if (!scale) {
        error = "window " + std::to_string(windowId) +
                " has no usable pixel density; the text input area was not changed";
        return false;
    }
    const std::optional<detail::SdlTextInputAreaValues> values =
        detail::ConvertTextInputAreaToWindowCoordinates(rect, cursorOffset, scale->x, scale->y);
    if (!values) {
        error = "text input area {" + std::to_string(rect.x) + "," + std::to_string(rect.y) +
                "," + std::to_string(rect.width) + "," + std::to_string(rect.height) +
                "} cursor " + std::to_string(cursorOffset) + " for window " +
                std::to_string(windowId) +
                " is not representable in SDL window coordinates; the area was not changed";
        return false;
    }
    const SDL_Rect sdlRect{values->x, values->y, values->width, values->height};
    if (!SDL_SetTextInputArea(window, &sdlRect, values->cursor)) {
        CopySdlError("SDL_SetTextInputArea", windowId, error);
        return false;
    }
    error.clear();
    return true;
}

}  // namespace molga::platform

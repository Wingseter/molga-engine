#pragma once

#include "Platform/TextInputArbiter.h"
#include "Platform/Window.h"
#include "Rendering/GraphicsDevice.h"  // molga::PixelRectU32

#include <cstdint>
#include <optional>
#include <string>

namespace molga::platform {

// 엔진 소유 코드에서 SDL 텍스트 입력 수명 함수를 부르는 유일한 구현. 소유권 정책은 없다 —
// 중재기가 정한 호출 하나를 정확히 한 번 하고, 실패하면 SDL 오류 문자열을 **복사**해
// 돌려준다(SDL_GetError 포인터는 다음 SDL 호출에서 바뀐다). 진단과 심각도는 중재기가 정한다.
// 창은 호출마다 id로 다시 찾는다: 죽은 창의 포인터를 들고 있지 않는다. 메인 스레드 전용.
class SdlTextInputPlatform final : public ITextInputPlatform {
public:
    bool ClearComposition(molga::WindowId windowId, std::string& error) override;
    bool StopTextInput(molga::WindowId windowId, std::string& error) override;
    bool StartTextInput(molga::WindowId windowId, std::string& error) override;
    // rect와 cursorOffset은 창 물리 픽셀이다. SDL은 창 좌표(점)를 받으므로 여기서 한 번만
    // 변환한다 — 물리 픽셀을 그대로 넘기면 macOS 2x에서 IME 영역이 두 배 자리에 뜬다.
    bool SetTextInputArea(molga::WindowId windowId, molga::PixelRectU32 rect,
                          std::int32_t cursorOffset, std::string& error) override;
};

namespace detail {

// SDL_Rect와 커서에 그대로 들어갈 창 좌표 값. SDL 타입을 노출하지 않으려고 따로 둔다.
struct SdlTextInputAreaValues {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    int cursor = 0;
};

// 물리 픽셀 영역 -> 창 좌표. 가까운 가장자리는 floor, 먼 가장자리는 ceil(원래 0인 크기는
// 0으로 남긴다), 커서는 rect.x 기준이며 0 <= cursorOffset <= rect.width를 포함 범위로 받는다.
// 커서 == 너비는 변환된 먼 가장자리다. 배율이 유한한 양수가 아니거나, 어떤 값이든 SDL int로
// 표현되지 않으면 nullopt — 감긴 값이나 지어낸 배율로 SDL을 부르지 않는다.
std::optional<SdlTextInputAreaValues> ConvertTextInputAreaToWindowCoordinates(
    molga::PixelRectU32 rect, std::int32_t cursorOffset, double windowPixelsPerPointX,
    double windowPixelsPerPointY) noexcept;

}  // namespace detail

}  // namespace molga::platform

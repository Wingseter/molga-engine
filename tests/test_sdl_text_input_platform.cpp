// Task 13.2: SDL 텍스트 입력 어댑터의 순수 좌표 변환. 엔진은 창 물리 픽셀을 넘기고
// SDL_SetTextInputArea는 창 좌표(점)를 받으므로, 변환은 이 경계에서 정확히 한 번 일어난다.
// 비디오도 장치도 초기화하지 않는다 — 실제 SDL 호출은 test_platform_sdl의 I7이 본다.
#include "doctest.h"

#include "Platform/SdlTextInputPlatform.h"
#include "Rendering/GraphicsDevice.h"

#include <cstdint>
#include <limits>
#include <optional>

using molga::PixelRectU32;
using molga::platform::detail::ConvertTextInputAreaToWindowCoordinates;
using molga::platform::detail::SdlTextInputAreaValues;

namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr std::uint32_t kU32Max = std::numeric_limits<std::uint32_t>::max();
constexpr std::int32_t kIntMax = std::numeric_limits<int>::max();

// 다섯 필드를 모두 비교한다. 한 필드라도 빠지면 반올림 방향 실수가 숨는다.
void CheckArea(const std::optional<SdlTextInputAreaValues>& actual, int x, int y, int width,
               int height, int cursor) {
    REQUIRE(actual.has_value());
    CHECK(actual->x == x);
    CHECK(actual->y == y);
    CHECK(actual->width == width);
    CHECK(actual->height == height);
    CHECK(actual->cursor == cursor);
}

}  // namespace

TEST_CASE("text input area converts physical pixels to window coordinates once") {
    SUBCASE("1x keeps the physical values") {
        CheckArea(ConvertTextInputAreaToWindowCoordinates({20, 40, 100, 30}, 10, 1.0, 1.0),
                  20, 40, 100, 30, 10);
    }
    SUBCASE("2x halves every edge and the relative cursor") {
        CheckArea(ConvertTextInputAreaToWindowCoordinates({20, 40, 100, 30}, 10, 2.0, 2.0),
                  10, 20, 50, 15, 5);
    }
    SUBCASE("2x floors the near edges and ceils the far edges") {
        // x0=floor(10.5)=10, x1=ceil(61)=61, y0=floor(20.5)=20, y1=ceil(36)=36,
        // cursor=floor((21+9)/2)-10=5.
        CheckArea(ConvertTextInputAreaToWindowCoordinates({21, 41, 101, 31}, 9, 2.0, 2.0),
                  10, 20, 51, 16, 5);
    }
    SUBCASE("anisotropic scales convert each axis with its own density") {
        // X는 2배, Y는 1배. x0=10, x1=ceil(121/2)=61, cursor=floor(31/2)-10=5.
        CheckArea(ConvertTextInputAreaToWindowCoordinates({20, 40, 101, 30}, 11, 2.0, 1.0),
                  10, 40, 51, 30, 5);
    }
}

TEST_CASE("text input cursor range is inclusive of the end-of-line caret") {
    const PixelRectU32 rect{20, 40, 101, 30};  // 2x에서 먼 가장자리가 분수(121/2)다.
    SUBCASE("cursor 0 is the start of the converted rect") {
        CheckArea(ConvertTextInputAreaToWindowCoordinates(rect, 0, 2.0, 2.0), 10, 20, 51, 15, 0);
    }
    SUBCASE("cursor == width is the converted far edge, not one unit inward") {
        // floor(121/2)-10=50이면 줄 끝 caret이 한 칸 안쪽으로 밀린다. x1-x0=51이어야 한다.
        CheckArea(ConvertTextInputAreaToWindowCoordinates(rect, 101, 2.0, 2.0), 10, 20, 51, 15,
                  51);
    }
    SUBCASE("cursor == width + 1 is rejected") {
        CHECK_FALSE(ConvertTextInputAreaToWindowCoordinates(rect, 102, 2.0, 2.0).has_value());
    }
    SUBCASE("a negative cursor is rejected") {
        CHECK_FALSE(ConvertTextInputAreaToWindowCoordinates(rect, -1, 2.0, 2.0).has_value());
        CHECK_FALSE(ConvertTextInputAreaToWindowCoordinates(
                        rect, std::numeric_limits<std::int32_t>::min(), 1.0, 1.0)
                        .has_value());
    }
    SUBCASE("1x end caret equals the width") {
        CheckArea(ConvertTextInputAreaToWindowCoordinates({20, 40, 100, 30}, 100, 1.0, 1.0), 20,
                  40, 100, 30, 100);
    }
}

TEST_CASE("text input area keeps representable zero extents") {
    // 어댑터는 변환 경계이지 가시성 정책이 아니다. 0 너비/높이는 0으로 남고 바깥으로
    // 한 칸 넓어지지 않는다.
    CheckArea(ConvertTextInputAreaToWindowCoordinates({21, 41, 0, 0}, 0, 2.0, 2.0), 10, 20, 0, 0,
              0);
    CheckArea(ConvertTextInputAreaToWindowCoordinates({20, 40, 0, 30}, 0, 1.0, 1.0), 20, 40, 0,
              30, 0);
    CHECK_FALSE(ConvertTextInputAreaToWindowCoordinates({20, 40, 0, 30}, 1, 1.0, 1.0).has_value());
}

TEST_CASE("text input area rejects invalid scales without fabricating a density") {
    const PixelRectU32 rect{20, 40, 100, 30};
    for (const double bad : {0.0, -1.0, -2.0, kNaN, kInf, -kInf}) {
        CAPTURE(bad);
        CHECK_FALSE(ConvertTextInputAreaToWindowCoordinates(rect, 10, bad, 1.0).has_value());
        CHECK_FALSE(ConvertTextInputAreaToWindowCoordinates(rect, 10, 1.0, bad).has_value());
    }
    // 아주 작은 양의 배율은 유한하지만 결과가 int 범위를 넘는다.
    CHECK_FALSE(ConvertTextInputAreaToWindowCoordinates(rect, 10, 1e-300, 1.0).has_value());
}

TEST_CASE("text input area checks every SDL int field and far edge before narrowing") {
    SUBCASE("unsigned origin above INT_MAX at 1x") {
        CHECK_FALSE(
            ConvertTextInputAreaToWindowCoordinates({kU32Max, 0, 0, 0}, 0, 1.0, 1.0).has_value());
        CHECK_FALSE(
            ConvertTextInputAreaToWindowCoordinates({0, kU32Max, 0, 0}, 0, 1.0, 1.0).has_value());
    }
    SUBCASE("far edge one past INT_MAX") {
        const auto intMax = static_cast<std::uint32_t>(kIntMax);
        CHECK_FALSE(
            ConvertTextInputAreaToWindowCoordinates({intMax, 0, 1, 0}, 0, 1.0, 1.0).has_value());
        CHECK_FALSE(
            ConvertTextInputAreaToWindowCoordinates({0, intMax, 0, 1}, 0, 1.0, 1.0).has_value());
        // 끝 가장자리가 정확히 INT_MAX면 표현된다.
        CheckArea(ConvertTextInputAreaToWindowCoordinates({intMax - 1, 0, 1, 0}, 1, 1.0, 1.0),
                  kIntMax - 1, 0, 1, 0, 1);
    }
    SUBCASE("uint32 endpoints that would wrap in 32-bit addition") {
        CHECK_FALSE(ConvertTextInputAreaToWindowCoordinates({kU32Max, 0, kU32Max, 0}, 0, 1.0, 1.0)
                        .has_value());
        CHECK_FALSE(ConvertTextInputAreaToWindowCoordinates({0, 0, kU32Max, 1}, 0, 1.0, 1.0)
                        .has_value());
    }
    SUBCASE("MAX endpoints that become representable at 2x") {
        // floor(4294967295/2)=INT_MAX. 0 너비라 먼 가장자리도 INT_MAX다.
        CheckArea(ConvertTextInputAreaToWindowCoordinates({kU32Max, 0, 0, 0}, 0, 2.0, 2.0),
                  kIntMax, 0, 0, 0, 0);
        // 너비 1이면 먼 가장자리 ceil(4294967296/2)=2^31이 넘친다.
        CHECK_FALSE(
            ConvertTextInputAreaToWindowCoordinates({kU32Max, 0, 1, 0}, 0, 2.0, 2.0).has_value());
    }
}

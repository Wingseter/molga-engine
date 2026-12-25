#pragma once

#include "Platform/TextInputOwner.h"
#include "Platform/Window.h"

#include <cstdint>
#include <string>

namespace molga::platform {

enum class NativeTextEventKind : std::uint8_t { Editing, Commit };

// SDL 텍스트/편집 이벤트 하나를 **값으로** 깊이 복사한 기록. utf8은 소유하는 복사본이고
// SDL 포인터는 어디에도 남지 않는다. sequence는 바깥 NativeInputEvent::sequence와 같다.
// editingStart/Length는 SDL이 정의한 UTF-8 **문자** 수이지 바이트가 아니다.
struct NativeTextEvent {
    std::uint64_t sequence = 0;
    molga::WindowId windowId = 0;
    std::uint64_t timestampNanoseconds = 0;
    NativeTextEventKind kind = NativeTextEventKind::Commit;
    std::string utf8;
    std::int32_t editingStartUtf8Characters = 0;
    std::int32_t editingLengthUtf8Characters = 0;
    // ingest 시각의 불변 도장. 이후 소유권이 바뀌어도 바뀌지 않는다.
    TextInputOwnerStamp ownerAtIngest;
};

}  // namespace molga::platform

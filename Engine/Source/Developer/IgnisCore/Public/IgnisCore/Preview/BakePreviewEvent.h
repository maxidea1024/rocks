#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::ignis {

// worker가 부모에게 미리보기를 알리는 확장 사건의 이름이다(Docs/Design/ProgressReporting 10.4절).
inline constexpr StringView BakePreviewEventName = "ignis.preview";

enum class BakePreviewEventKind : uint8 {
    // tile 묶음 파일 하나를 썼다.
    Tiles,
    // 볼륨 파일 하나를 썼다.
    Volume,
    // 초벌이 끝났다. 앞에 온 묶음들이 모든 할당을 덮는다.
    Initial,
    // 미리보기를 멈췄다. 뒤로는 사건이 없고 굽기는 계속한다.
    Stopped
};

// 미리보기 사건 하나다(Docs/Design/Ignis 14.20.5절).
struct BakePreviewEvent {
    friend constexpr bool operator==(const BakePreviewEvent&,
                                     const BakePreviewEvent&) noexcept = default;

    BakePreviewEventKind kind = BakePreviewEventKind::Tiles;
    // Tiles와 Volume이면 파일의 번호(1부터), Initial이면 앞서 온 볼륨의 수(0이나 1), Stopped면
    // 0이다.
    uint32 number = 0;
};

// 사건의 글자다. 예: "17 tiles", "18 volume", "0 initial 1", "0 stopped"
//
// 실패: OutOfMemory.
ROCKS_IGNISCORE_API Result<String> FormatBakePreviewEvent(const BakePreviewEvent& event,
                                                          Allocator& allocator) noexcept;

// FormatBakePreviewEvent의 글자를 읽는다. 그 밖의 글자는 InvalidArgument다.
ROCKS_IGNISCORE_API Result<BakePreviewEvent> ParseBakePreviewEvent(StringView text) noexcept;

} // namespace rocks::ignis

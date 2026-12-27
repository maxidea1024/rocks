#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Memory/SharedPtr.h>
#include <UiFramework/Application/Platform.h>

namespace rocks {

struct TerrainRegionClip;

// 지형의 복사본을 OS 클립보드로 주고받는다(Docs/Design/Terrain 8.9.7절). 다른 편집기 창에서 복사한
// 것을 받는 길이다. 실패는 모두 Warning 로그고, 부르는 쪽은 가진 복사본으로 이어 간다.
//
// 사용 예:
//   if (auto clip = clipboard.TakeNew(held.Get())) { held = Move(clip); }
//   clipboard.Write(*held);
//
// 창의 이벤트 스레드(편집기 UI 스레드) 전용이다.
class TerrainRegionClipboard final {
public:
    // platform의 함수가 null이면 클립보드가 없는 것으로 본다.
    explicit TerrainRegionClipboard(const ui::Platform& platform) noexcept : platform_(platform) {
    }

    // 클립보드에 held와 다른 복사본이 있으면 읽어 준다. 없거나, 같거나, 읽지 못하면 null이다. 같은
    // 손상된 글자는 한 번만 알린다. Write나 Clear가 클립보드를 바꾸지 못했으면 그때 남은 것도 새
    // 것이 아니다. held는 null일 수 있다.
    SharedPtr<const TerrainRegionClip> TakeNew(const TerrainRegionClip* held) noexcept;

    void Write(const TerrainRegionClip& clip) noexcept;

    // 클립보드에 있는 것이 지형의 복사본이면 비운다. 다른 글자는 건드리지 않는다.
    void Clear() noexcept;

private:
    // 지금 클립보드에 있는 복사본을 새 것으로 보지 않는다. 클립보드를 읽지 못하면 마지막으로 본
    // 것이다.
    void IgnorePresent() noexcept;

    ui::Platform platform_;
    // 클립보드에서 마지막으로 본 복사본이다.
    Guid seen_{};
    // 읽지 못했거나, 바꾸지 못해 남은 옛 복사본이다.
    Guid ignored_{};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

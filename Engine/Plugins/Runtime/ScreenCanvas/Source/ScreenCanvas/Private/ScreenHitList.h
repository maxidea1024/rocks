#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <ScreenCanvasBase/ScreenHitOptions.h>
#include <UiCore/Geometry.h>

namespace rocks {

class ScreenCanvasSource;

// 플레이어 하나의 한 프레임 눌림 영역이다(Docs/Design/ScreenCanvas 6장). 자리는 게임 viewport의
// 픽셀이다.
class ROCKS_SCREENCANVAS_API ScreenHitList {
public:
    // 이름을 견주는 값이 늘어나지 않게 하는 상한이다.
    static constexpr usize MaxAreas = 1024;

    struct Area {
        // RemoveSource한 소스의 영역이면 null이다. 사건을 보내는 도중에도 번호가 바뀌지 않는다.
        ScreenCanvasSource* source = nullptr;
        ui::Geometry place;
        // 이름의 자리(text_)와 길이다.
        usize nameStart = 0;
        usize nameSize = 0;
        uint64 nameHash = 0;
        // 더한 차례(소스, 그 안의 영역)다.
        uint32 sourceOrder = 0;
        uint32 order = 0;
        int32 priority = 0;
        uint32 clip = 0;
        bool consumesInput = true;
        // 이번 판정에서 포인터 아래였다.
        bool hit = false;
    };

    explicit ScreenHitList(Allocator& allocator) noexcept;

    // 비우고 screen(플레이어의 화면)을 바깥 자르기(0번)로 둔다. 오류: OutOfMemory.
    Result<void> Begin(const ui::Geometry& screen) noexcept;
    // 이 뒤의 영역은 source의 것이다.
    void BeginSource(ScreenCanvasSource& source) noexcept;
    // parent 안에서 다시 자르는 자리를 더하고 번호를 돌려준다. 오류: OutOfMemory.
    Result<uint32> AddClip(uint32 parent, const ui::Geometry& place) noexcept;
    // 오류: 한 소스 안에서 이름이 겹침(AlreadyExists), 상한을 넘음(CapacityExceeded), OutOfMemory.
    Result<void> Add(StringView name, const ui::Geometry& place, uint32 clip,
                     const ScreenHitOptions& options) noexcept;
    // 다 넣었다. 받는 차례로 세운다.
    void Finish() noexcept;
    void RemoveSource(const ScreenCanvasSource& source) noexcept;

    // 받는 차례다(Finish 뒤).
    Span<Area> Areas() noexcept;
    const Area* Find(const ScreenCanvasSource* source, StringView name) const noexcept;
    StringView NameOf(const Area& area) const noexcept;
    // 잘리지 않고 보이는 자리 안인지다.
    bool Contains(const Area& area, Vec2 position) const noexcept;
    // visitor(const ui::Geometry&)를 영역을 자르는 자리마다 부른다.
    template <class Visitor>
    void ForEachClip(const Area& area, Visitor&& visitor) const noexcept {
        for (uint32 clip = area.clip; clip != NoClip; clip = clips_[clip].parent) {
            visitor(clips_[clip].place);
        }
    }

    // 플레이어 화면의 왼쪽 위다.
    Vec2 Origin() const noexcept;

private:
    static constexpr uint32 NoClip = NumericLimits<uint32>::Max();

    struct ClipPlace {
        ui::Geometry place;
        uint32 parent = NoClip;
    };

    Array<Area> areas_;
    Array<ClipPlace> clips_;
    Array<char> text_;
    ScreenCanvasSource* source_ = nullptr;
    // 지금 소스의 첫 영역과 차례다.
    usize sourceFirst_ = 0;
    uint32 sourceOrder_ = 0;
};

} // namespace rocks

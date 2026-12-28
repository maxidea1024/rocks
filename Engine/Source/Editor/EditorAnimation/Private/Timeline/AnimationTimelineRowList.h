#pragma once

#include "AnimationTimelineRowSource.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class MenuAnchor;
class TextShaper;
class TrackLaneView;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationTimelineRowCell;

// 타임라인의 왼쪽에 있는 줄 이름들이다(Docs/Design/AnimationComposition 13.14.5절). 높이와 넘긴
// 거리는 옆의 TrackLaneView를 따른다. 보이는 줄의 요소만 만들고, 휠은 트랙을 넘긴다.
//
// 사용 예(AnimationTimelineView):
//   auto rows = SharedPtr<AnimationTimelineRowList>::TryMake(allocator, allocator);
//   (void)rows.Value()->Initialize({.source = source, .lanes = lanes, .shaper = shaper});
//   rows.Value()->Update();     // 프레임마다
//   rows.Value()->Release();    // 소스가 사라지기 전에
//
// 스레드: UI 스레드 전용이다.
class AnimationTimelineRowList final : public ui::Element {
    ROCKS_UI_ELEMENT(AnimationTimelineRowList, ui::Element)

public:
    struct Args {
        AnimationTimelineRowSource* source = nullptr;
        SharedPtr<ui::TrackLaneView> lanes{};
        SharedPtr<ui::TextShaper> shaper{};
        // 이름 칸의 클립보드다.
        ui::Platform platform{};
    };

    explicit AnimationTimelineRowList(Allocator& allocator) noexcept;
    ~AnimationTimelineRowList() noexcept override;

    // 한 번만 부른다(AlreadyExists). 오류: 재료가 모자람 InvalidArgument, 할당 실패.
    Result<void> Initialize(Args&& args) noexcept;

    // 소스, 넘긴 거리, 높이가 바뀌었으면 보이는 줄을 다시 짠다. 바뀌지 않았으면 싸다. 실패는
    // Warning 로그를 한 번 남기고 다음에 바뀔 때 다시 한다.
    void Update() noexcept;
    // 열린 메뉴를 닫고 줄을 비우고 소스를 놓는다. 여러 번 불러도 된다.
    void Release() noexcept;

    // 마지막에 누른 이름의 줄이다. 트랙을 누르면 지운다(PressTrack). 없으면 None이다.
    ui::TrackItemId PressedRow() const noexcept {
        return pressedRow_;
    }

    // 트랙의 row 줄을 눌렀다. 줄 밖이거나 번호가 없는 줄이면 None이다.
    void PressTrack(ui::TrackItemId row) noexcept {
        pressedRow_ = ui::TrackItemId::None;
        lastRow_ = row;
    }

    // 이름이든 트랙이든 마지막에 누른 줄이다. 번호가 없는 줄이면 None이다.
    ui::TrackItemId LastPressedRow() const noexcept {
        return lastRow_;
    }

    // ---- 줄이 부른다 ----

    void SetCollapsed(usize lane, bool collapsed) noexcept;
    // 번호가 없는 줄이면 row가 None이다.
    void PressRow(ui::TrackItemId row, uint32 user) noexcept;
    Text RenameProblem(ui::TrackItemId row, StringView name) const noexcept;
    void RenameRow(ui::TrackItemId row, StringView name) noexcept;

    const ui::Platform& ClipboardPlatform() const noexcept {
        return args_.platform;
    }

    Result<SharedPtr<ui::Element>> MakeRowMenu(usize lane, ui::MenuAnchor& anchor) noexcept;
    // 누른 자리에 줄의 메뉴를 연다.
    void OpenRowMenu(usize lane, const ui::PointerEvent& event) noexcept;

    // ---- 시험 ----

    // 지금 보이는 줄의 요소다. 보이지 않으면 null이다.
    AnimationTimelineRowCell* FindCell(usize lane) const noexcept;

    usize CellCount() const noexcept {
        return cells_.Size();
    }

    ui::MenuAnchor* ContextMenu() const noexcept {
        return contextMenu_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;

private:
    Result<void> ReadTops() noexcept;
    // [first, first + count) 줄의 요소를 짠다. 자리가 같고 소스가 그대로면 다시 묶지 않는다. 이름을
    // 고치는 요소는 줄이 밀려도 그 줄을 따라가고, 줄이 보이지 않게 되면 쓰지 않고 닫는다.
    Result<void> ShowRows(usize first, usize count, bool rebind) noexcept;
    Result<void> KeepRenamedCell(usize first, usize count) noexcept;
    Result<void> AddCell() noexcept;
    void RemoveCells(usize count) noexcept;

    Allocator& allocator_;
    Args args_{};
    // 오른쪽 클릭이 메뉴를 여는 자리다. 자식 0번이다.
    SharedPtr<ui::MenuAnchor> contextMenu_;
    usize contextLane_ = 0;
    // 줄마다 위쪽 자리이고 마지막은 전체 높이다.
    Array<double> tops_;
    // 위에서부터 보이는 줄의 요소다.
    Array<SharedPtr<AnimationTimelineRowCell>> cells_;
    usize firstLane_ = 0;
    ui::TrackItemId pressedRow_ = ui::TrackItemId::None;
    ui::TrackItemId lastRow_ = ui::TrackItemId::None;
    uint64 revision_ = 0;
    double offset_ = 0.0;
    float height_ = -1.0f;
};

} // namespace rocks::editor

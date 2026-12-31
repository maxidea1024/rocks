#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class ListView;
class MenuAnchor;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// Curve Editor의 왼쪽에 있는 커브의 목록이다(Docs/Design/AnimationComposition 13.16.9절 — UE
// SCurveEditorTree). 이름을 커브의 색으로 보인다. 여럿을 고를 수 있고, 오른쪽 단추의 메뉴가 고른
// 것을 목록에서 뺀다.
//
// 사용 예:
//   auto list = SharedPtr<AnimationCurveEditorList>::TryMake(allocator, allocator, shaper);
//   (void)list.Value()->Initialize({.onSelected = show, .onStopped = stop});
//   (void)list.Value()->SetRows(Move(rows));
//
// UI 스레드 전용이다.
class AnimationCurveEditorList final : public ui::Element, public ui::TableRowSource {
    ROCKS_UI_ELEMENT(AnimationCurveEditorList, ui::Element)

public:
    struct Row {
        // 커브의 번호다.
        uint32 number = 0;
        Text name{};
        LinearColor color = LinearColor::White();
        bool isSelected = false;
    };

    struct Calls {
        // 사용자가 고른 것을 바꿨다. IsSelected로 읽는다.
        Delegate<void()> onSelected{};
        // 고른 것을 목록에서 뺀다.
        Delegate<void()> onStopped{};
    };

    AnimationCurveEditorList(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~AnimationCurveEditorList() noexcept override;

    // 오류: 두 번 AlreadyExists, 빈 shaper나 묶지 않은 함수 InvalidArgument, 부품과 할당의 오류.
    Result<void> Initialize(Calls&& calls) noexcept;
    // 메뉴를 닫고 줄과 함수를 놓는다. 요소는 탭이 더 쥘 수 있다.
    void Release() noexcept;

    // 줄을 바꾸고 isSelected인 것만 고른다. onSelected는 부르지 않는다. 처리기 안에서 불러도 된다.
    Result<void> SetRows(Array<Row>&& rows) noexcept;
    bool IsSelected(uint32 number) const noexcept;
    bool HasSelection() const noexcept;

    ui::ListView* List() const noexcept {
        return list_.Get();
    }

    ui::MenuAnchor* Menu() const noexcept {
        return menu_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;

    // ---- ui::TableRowSource ----

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

private:
    // window의 줄이 고르지 않은 것이면 그것만 고른다.
    void SelectAt(Vec2 window) noexcept;
    Result<SharedPtr<ui::Element>> MakeMenu() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    Calls calls_{};
    Array<Row> rows_;
    SharedPtr<ui::ListView> list_;
    SharedPtr<ui::MenuAnchor> menu_;
};

} // namespace rocks::editor

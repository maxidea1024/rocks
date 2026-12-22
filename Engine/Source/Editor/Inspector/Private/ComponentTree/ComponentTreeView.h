#pragma once

#include "ComponentTreeModel.h"
#include "ComponentTreeRowSource.h"

#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorFramework/Style/ClassIconCache.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/SelectionCause.h>

namespace rocks {

class TypeRegistry;
class World;

} // namespace rocks

namespace rocks::ui {

class TextShaper;
class TreeView;

} // namespace rocks::ui

namespace rocks::editor {

// Inspector의 컴포넌트 트리다(Docs/Design/RocksStrata 47.4절 — UE SSubobjectInstanceEditor). Actor
// 하나의 트리를 보이고, 사용자가 고른 것을 SetOnPicked로 알린다. 편집기 선택은 바꾸지 않는다(고른
// 것을 어디에 쓸지는 InspectorPanel이 정한다 — 잠긴 탭은 선택을 바꾸지 않는다).
//
// - 처음 보는 항목은 펼친다. 사용자가 접은 항목은 다시 지어도 접힌 채다.
// - Actor 행이 고른 것에 들어 있으면 Actor만 알린다. 모두 푸는 일은 무시하고 앞 고름으로
//   되돌린다(47.1절).
//
// 사용 예(InspectorPanel):
//   (void)tree->Initialize();
//   tree->SetOnPicked(ComponentTreeView::PickedHandler::CreateLambda(
//       [this](Span<const ObjectHandle> picked) noexcept { OnTreePicked(picked); }));
//   (void)tree->Show(world, types, actor);
//   tree->SetPicked(components);
//
// 소유 스레드(편집기 UI 스레드) 전용이다.
class ComponentTreeView final : public ui::Element {
    ROCKS_UI_ELEMENT(ComponentTreeView, ui::Element)

public:
    // 고른 컴포넌트 목록이다(트리 순서). 비면 Actor 행을 골랐다.
    using PickedHandler = Delegate<void(Span<const ObjectHandle>)>;

    ComponentTreeView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~ComponentTreeView() noexcept override;

    // 트리를 만든다. 한 번만 부른다(AlreadyExists). 오류: 할당 실패.
    Result<void> Initialize() noexcept;

    // actor의 트리를 보인다(같은 Actor면 다시 짓는다 — 고름은 남은 항목만 이어진다). types는 클래스
    // 아이콘을 찾는 등록부다(null이면 기본 아이콘). 오류: 모델 짓기 오류 — 행은 비지만 Actor와
    // 고름은 남아 다시 부르면 이어진다.
    Result<void> Show(World& world, TypeRegistry* types, ObjectHandle actor) noexcept;
    void Clear() noexcept;

    // 고른 컴포넌트를 트리에 보인다(알리지 않는다). 비었거나 트리에 있는 것이 없으면 Actor
    // 행이다.
    void SetPicked(Span<const ObjectHandle> components) noexcept;
    void SetOnPicked(PickedHandler&& handler) noexcept;

    // 보이려는 Actor다(짓지 못해 행이 비었어도 그 Actor다 — Clear 뒤에는 null).
    ObjectHandle Actor() const noexcept {
        return actor_;
    }

    // 고른 컴포넌트다(비면 Actor 행). 다음 Show·SetPicked·사용자 고르기까지 유효하다.
    Span<const ObjectHandle> Picked() const noexcept {
        return picked_.View();
    }

    const ComponentTreeModel& Model() const noexcept {
        return model_;
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    ui::TreeView* Tree() const noexcept {
        return tree_.Get();
    }

    ui::VectorImageKey ClassIcon(TypeId type) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    void OnTreeSelectionChanged(ui::SelectionCause cause) noexcept;
    // 행만 비운다(Actor와 고름은 남는다).
    void ClearRows() noexcept;
    // 처음 보는 항목을 펼치고 기억을 지금 항목으로 바꾼다.
    void ExpandNewItems() noexcept;
    // 고른 컴포넌트의 접힌 조상을 펼친다(밖에서 온 선택이 숨어 있지 않게).
    void RevealPicked() noexcept;
    // 트리 선택이 이미 picked_ 가운데 보이는 행 그대로인지다.
    bool TreeShowsPicked() const noexcept;
    // picked_를 트리 선택으로 보인다. 접힌 부모 아래의 것은 펼칠 때 다시 보인다.
    void ShowPicked() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ComponentTreeModel model_;
    ComponentTreeRowSource source_;
    ClassIconCache icons_;
    TypeRegistry* types_ = nullptr;
    ObjectHandle actor_{};
    SharedPtr<ui::TreeView> tree_;
    PickedHandler pickedHandler_;
    // 지금 고른 컴포넌트다(비면 Actor 행).
    Array<ObjectHandle> picked_;
    // 펼침을 이미 정한 항목 키다.
    HashSet<uint64> known_;
    // 코드가 트리 선택을 바꾸는 중이다(알리지 않는다).
    bool syncing_ = false;
};

} // namespace rocks::editor

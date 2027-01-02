#include "ComponentTreeView.h"

#include "../InspectorLog.h"
#include "ComponentTreeHost.h"
#include "ComponentTreeRow.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

// 바탕 둘레의 여백(왼쪽·위·오른쪽·아래)이다. 좌우 2는 UE SActorDetails의 ComponentsBox, 위 4는
// SSubobjectInstanceEditor의 빈 머리 칸이다.
constexpr Vec4 ComponentTreeMargin{2.0f, 4.0f, 2.0f, 0.0f};
// 바탕과 트리 사이, 바탕의 모서리다(UE "SCSEditor.Background" — Recessed, 4).
constexpr Vec4 ComponentTreeBackPadding{4.0f, 4.0f, 4.0f, 4.0f};
constexpr float ComponentTreeBackRadius = 4.0f;

void WarnComponentTree(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogInspector, "The component tree could not {Action} ({Error})", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

ComponentTreeView::ComponentTreeView(Allocator& allocator,
                                     SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), model_(allocator),
      source_(*this), icons_(allocator), picked_(allocator), known_(allocator) {
}

ComponentTreeView::~ComponentTreeView() noexcept {
    frameTimer_.Reset();
    if (contextMenu_) {
        contextMenu_->DisconnectMenu();
    }
}

Result<void> ComponentTreeView::Initialize(ComponentTreeHost* host) noexcept {
    if (tree_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto tree = SharedPtr<ui::TreeView>::TryMake(allocator_, allocator_, source_);
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    tree.Value()->SetHighlightsSelectionAncestors(true);
    auto ready = tree.Value()->SetRowHeight(ComponentTreeRowHeight);
    // 둥근 바탕이 트리를 여백 4로 감싼다(UE SSubobjectInstanceEditor "SCSEditor.Background").
    auto back = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!back) {
        return Result<void>::Failure(back.Error());
    }

    if (ready) {
        ready =
            back.Value()->Construct({.content = tree.Value(), .padding = ComponentTreeBackPadding});
    }

    if (ready) {
        ready = back.Value()->SetStyleBrush(
            ui::StyleBrush::RoundedBox(ui::ThemeSlot::Recessed, ComponentTreeBackRadius));
    }

    if (ready) {
        ready = TryAddChild(back.Value());
    }

    if (!ready) {
        return ready;
    }

    back_ = back.Value();

    tree_ = tree.Value();
    tree_->SetRowStyle(ui::DefaultAlternatingTableRowStyle());
    tree_->SetSelectionMode(ui::ListSelectionMode::Multi);
    tree_->SetOnSelectionChanged(Delegate<void(ui::SelectionCause)>::CreateLambda(
        [this](ui::SelectionCause cause) noexcept { OnTreeSelectionChanged(cause); }));
    // 접으면 다시 채움이 숨은 행을 트리 선택에서 뺀다 — 펼치면 다시 보인다(Outliner와 같다).
    tree_->SetOnExpansionChanged(
        Delegate<void(uint64, bool)>::CreateLambda([this](uint64, bool expanded) noexcept {
            if (expanded && !syncing_) {
                ShowPicked();
            }
        }));
    host_ = host;
    return host_ != nullptr ? BuildEditing() : Result<void>::Success();
}

Result<void> ComponentTreeView::Show(World& world, TypeRegistry* types,
                                     ObjectHandle actor) noexcept {
    if (!tree_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    types_ = types;
    if (actor != actor_) {
        picked_.Clear();
        known_.Clear();
        StopPendingRename();
        actor_ = actor;
    }

    ComponentTreeModel next(allocator_);
    if (auto built = next.Rebuild(world, actor); !built) {
        ClearRows();
        return built;
    }

    // 문서가 바뀔 때마다 부른다 — 같으면 행을 다시 묶지 않는다.
    if (next.IsSame(model_)) {
        return Result<void>::Success();
    }

    model_ = Move(next);
    ExpandNewItems();
    tree_->Refresh();
    // 사라진 컴포넌트는 고름에서 뺀다.
    usize kept = 0;
    for (const ObjectHandle component : picked_) {
        if (model_.FindByObject(component) != ComponentTreeNoItem) {
            picked_[kept++] = component;
        }
    }

    (void)picked_.TryResize(kept);
    ShowPicked();
    InvalidateLayout();
    return Result<void>::Success();
}

void ComponentTreeView::Clear() noexcept {
    actor_ = {};
    picked_.Clear();
    known_.Clear();
    StopPendingRename();
    ClearRows();
}

void ComponentTreeView::ClearRows() noexcept {
    model_.Clear();
    if (tree_) {
        syncing_ = true;
        tree_->ClearSelection();
        syncing_ = false;
        tree_->Refresh();
    }
}

void ComponentTreeView::ExpandNewItems() noexcept {
    HashSet<uint64> current(allocator_);
    for (uint32 index = 0; index < model_.ItemCount(); ++index) {
        const ComponentTreeItem& item = model_.Item(index);
        // 잎은 펼칠 것이 없다 — 자식이 생기면 그때가 처음이다.
        if (item.children.IsEmpty()) {
            continue;
        }

        if (!known_.Contains(item.key)) {
            syncing_ = true;
            WarnComponentTree(tree_->SetExpanded(item.key, true), "expand a new item");
            syncing_ = false;
        }

        if (!current.Add(item.key)) {
            Log::Warning(LogInspector, "The component tree could not remember its open items");
            return;
        }
    }

    known_ = Move(current);
}

void ComponentTreeView::SetPicked(Span<const ObjectHandle> components) noexcept {
    picked_.Clear();
    for (const ObjectHandle component : components) {
        const uint32 index = model_.FindByObject(component);
        if (index == ComponentTreeNoItem || index == ComponentTreeActorItem) {
            continue;
        }

        if (!picked_.TryPushBack(component)) {
            Log::Warning(LogInspector, "The component tree could not show the whole selection");
            break;
        }
    }

    RevealPicked();
    ShowPicked();
}

void ComponentTreeView::RevealPicked() noexcept {
    syncing_ = true;
    for (const ObjectHandle component : picked_) {
        for (uint32 parent = model_.Item(model_.FindByObject(component)).parent;
             parent != ComponentTreeNoItem; parent = model_.Item(parent).parent) {
            WarnComponentTree(tree_->SetExpanded(model_.Item(parent).key, true),
                              "open a selected component");
        }
    }

    syncing_ = false;
}

void ComponentTreeView::SetOnPicked(PickedHandler&& handler) noexcept {
    pickedHandler_ = Move(handler);
}

bool ComponentTreeView::TreeShowsPicked() const noexcept {
    if (picked_.IsEmpty()) {
        return tree_->SelectedKeys().Size() == 1 &&
               tree_->IsSelected(model_.Item(ComponentTreeActorItem).key);
    }

    usize shown = 0;
    for (const ObjectHandle component : picked_) {
        const uint64 key = model_.Item(model_.FindByObject(component)).key;
        if (!tree_->FindIndex(key)) {
            continue;
        }

        if (!tree_->IsSelected(key)) {
            return false;
        }

        ++shown;
    }

    return tree_->SelectedKeys().Size() == shown;
}

void ComponentTreeView::ShowPicked() noexcept {
    // 같으면 그대로 둔다 — 비웠다 고르면 Shift 범위의 기준 행을 잃는다.
    if (!tree_ || model_.ItemCount() == 0 || TreeShowsPicked()) {
        return;
    }

    syncing_ = true;
    tree_->ClearSelection();
    if (picked_.IsEmpty()) {
        WarnComponentTree(tree_->SetItemSelection(model_.Item(ComponentTreeActorItem).key, true),
                          "show the selected actor");
    }

    for (const ObjectHandle component : picked_) {
        const uint64 key = model_.Item(model_.FindByObject(component)).key;
        // 접힌 부모 아래의 행은 고를 수 없다(펼칠 때 다시 맞춘다).
        if (tree_->FindIndex(key)) {
            WarnComponentTree(tree_->SetItemSelection(key, true), "show a selected component");
        }
    }

    syncing_ = false;
}

void ComponentTreeView::PickOnly(uint64 key) noexcept {
    // 비우기와 고르기가 알림을 두 번 내지 않게 한 번에 알린다.
    syncing_ = true;
    tree_->ClearSelection();
    WarnComponentTree(tree_->SetItemSelection(key, true), "select the pressed component");
    syncing_ = false;
    OnTreeSelectionChanged(ui::SelectionCause::Pointer);
}

void ComponentTreeView::OnTreeSelectionChanged(ui::SelectionCause cause) noexcept {
    // 코드가 고른 것과 다시 채움 정리(접힌 부모 아래 행을 뺌)는 사용자가 고른 것이 아니다 —
    // 편집기 선택은 그대로 둔다(Outliner와 같다).
    if (syncing_ || cause == ui::SelectionCause::Direct || model_.ItemCount() == 0) {
        return;
    }

    // 고른 것을 모두 푸는 일은 무시한다(47.1절).
    if (tree_->SelectedKeys().IsEmpty()) {
        ShowPicked();
        return;
    }

    Array<ObjectHandle> next(allocator_);
    // Actor 행이 들어 있으면 Actor만 남는다.
    if (!tree_->IsSelected(model_.Item(ComponentTreeActorItem).key)) {
        for (const uint64 key : tree_->SelectedKeys()) {
            const uint32 index = model_.FindByKey(key);
            if (index != ComponentTreeNoItem && !next.TryPushBack(model_.Item(index).object)) {
                Log::Warning(LogInspector, "The component tree could not read its selection");
                ShowPicked();
                return;
            }
        }
    }

    picked_ = Move(next);
    ShowPicked();
    // 처리기가 이 보기를 다시 채울 수 있다 — 넘기는 목록은 사본이다.
    Array<ObjectHandle> told(allocator_);
    if (!told.TryAppend(picked_.View())) {
        Log::Warning(LogInspector, "The component tree could not report its selection");
        return;
    }

    pickedHandler_.ExecuteIfBound(told.View());
}

ui::VectorImageKey ComponentTreeView::ClassIcon(TypeId type) noexcept {
    return icons_.Find(types_, type);
}

Vec2 ComponentTreeView::ComputeDesiredSize(float) const noexcept {
    if (!back_) {
        return {};
    }

    const Vec2 size = back_->GetDesiredSize();
    return {size.x + ComponentTreeMargin.x + ComponentTreeMargin.z,
            size.y + ComponentTreeMargin.y + ComponentTreeMargin.w};
}

Result<void> ComponentTreeView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!tree_) {
        return Result<void>::Success();
    }

    if (contextMenu_) {
        // 메뉴 자리는 열 때 준 점이다(크기 없는 anchor).
        if (auto placed =
                contextMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}));
            !placed) {
            return placed;
        }
    }

    const float width = geometry.size.x - ComponentTreeMargin.x - ComponentTreeMargin.z;
    const float height = geometry.size.y - ComponentTreeMargin.y - ComponentTreeMargin.w;
    return back_->ArrangeIfNeeded(
        geometry.MakeChild({width > 0 ? width : 0, height > 0 ? height : 0},
                           {1, 0, 0, 1, ComponentTreeMargin.x, ComponentTreeMargin.y}, {}, {}));
}

} // namespace rocks::editor

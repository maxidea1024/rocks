#include "InspectorPanel.h"

#include "ComponentTree/ComponentTreeView.h"
#include "InspectorLog.h"
#include "InspectorNameArea.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Inspector/InspectorView.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiFramework/Layout/Splitter.h>

namespace rocks::editor {

namespace {

// 트리와 속성 칸의 최소 높이다(UE SActorDetails — MinSize 80).
constexpr float InspectorSplitMinHeight = 80.0f;
// 트리 높이 몫의 범위다(손상된 설정이 한쪽을 없애지 않게).
constexpr float InspectorMinTreeRatio = 0.05f;
constexpr float InspectorMaxTreeRatio = 0.95f;
// 이름 줄의 왼쪽과 위 여백이다(UE SActorDetails — 10·4·0·0).
constexpr float InspectorNameAreaLeft = 10.0f;
constexpr float InspectorNameAreaTop = 4.0f;
// 컴포넌트 트리와 속성 사이 막대의 두께와 색이다(UE SActorDetails PhysicalSplitterHandleSize,
// StarshipStyle "SplitterDark"). 잡는 폭은 기본 그대로다.
constexpr float InspectorSplitThickness = 2.0f;
constexpr Color InspectorSplitColor{32, 32, 32, 255};
constexpr Color InspectorSplitHoverColor{96, 96, 96, 255};
// 되돌리기 열의 최소 폭이다(UE SActorDetails RightColumnMinWidth).
constexpr float InspectorRightColumnWidth = 44.0f;
// splitter 칸 번호다.
constexpr usize InspectorTreeSlot = 0;
constexpr usize InspectorViewSlot = 1;
// 트리에서 고른 기록의 제목이다(UE SActorDetails).
constexpr StringView InspectorTreePickTitle = "Clicking on Component (tree view)";

} // namespace

InspectorPanel::InspectorPanel(Allocator& allocator, EditorLevelSession& session,
                               EditorWorldSource& worldSource, SharedPtr<ui::TextShaper> shaper,
                               ui::Platform platform, const InspectorValueEditors& editors,
                               const InspectorClassLayouts& layouts, InspectorAssetContext assets,
                               StringView viewId, InspectorViewState& state,
                               InspectorPreferences& preferences) noexcept
    : Element(allocator), allocator_(allocator), session_(session), worldSource_(worldSource),
      shaper_(Move(shaper)), platform_(platform), editors_(editors), layouts_(layouts),
      assets_(assets), viewId_(viewId), state_(state), preferences_(preferences),
      selected_(allocator) {
}

InspectorPanel::~InspectorPanel() noexcept {
    StopWatchingSelection();
    if (listening_) {
        worldSource_.RemoveListener(*this);
    }
}

Result<void> InspectorPanel::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto view = SharedPtr<InspectorView>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    view_ = view.Value();
    auto built = view_->Initialize({.editors = &editors_,
                                    .viewId = viewId_,
                                    .state = &state_,
                                    .layouts = &layouts_,
                                    .preferences = &preferences_,
                                    .lockable = true,
                                    .customNameArea = true,
                                    .editGate = &placedPrefabs_,
                                    .notifications = shell_.notifications,
                                    .rightColumnWidth = InspectorRightColumnWidth});
    view_->SetAssetContext(assets_);
    if (built) {
        built = BuildSplit();
    }

    if (built) {
        built = worldSource_.AddListener(*this);
    }

    if (!built) {
        return built;
    }

    listening_ = true;
    initialized_ = true;
    // 풀리면 지금 선택을 따른다(UE는 다음 선택 바뀜까지 옛 객체를 보인다 — 29장 ST6d3a).
    view_->SetOnLockChanged(Delegate<void(bool)>::CreateLambda([this](bool locked) noexcept {
        if (!locked) {
            Follow();
        }
    }));
    WatchSelection();
    Follow();
    return Result<void>::Success();
}

void InspectorPanel::OnWorldReleasing(EditorWorldSource&) noexcept {
    // 잠금이 풀리며 옛 선택을 다시 보이지 않게 먼저 적는다.
    releasing_ = true;
    StopWatchingSelection();
    ShowComponents({}, {});
    // 실패는 보기가 알린다(대상 없음 안내가 된다).
    (void)view_->SetTargets({});
}

void InspectorPanel::OnWorldChanged(EditorWorldSource&) noexcept {
    releasing_ = false;
    WatchSelection();
    Follow();
}

void InspectorPanel::OnSelectionChanged(const SelectionSet&, const SelectionEvent&) noexcept {
    Follow();
}

void InspectorPanel::StopWatchingSelection() noexcept {
    if (document_ == nullptr) {
        return;
    }

    document_->Selection().RemoveListener(*this);
    document_->RemoveListener(*this);
    document_ = nullptr;
}

void InspectorPanel::WatchSelection() noexcept {
    WorldDocument* document = worldSource_.Document();
    if (document == nullptr) {
        return;
    }

    if (auto added = document->Selection().AddListener(*this); !added) {
        // 구독 없이는 선택이 Inspector에 닿지 않는다 — 레벨 바뀜에서 다시 한다.
        Log::Warning(LogInspector,
                     "The Inspector could not watch the level selection; it shows the selection "
                     "of the moment the level opened ({Error})",
                     ErrorCodeName(added.Error()));
        return;
    }

    if (auto added = document->AddListener(*this); !added) {
        // 트리는 다음 선택 바뀜에서 다시 짓는다.
        Log::Warning(LogInspector,
                     "The Inspector could not watch the level; its component tree follows the "
                     "next selection ({Error})",
                     ErrorCodeName(added.Error()));
    }

    document_ = document;
}

void InspectorPanel::OnWorldAdvanced(EditorWorldSource&, bool structureChanged) noexcept {
    if (structureChanged) {
        SyncComponents();
    }

    view_->FollowLiveValues();
}

void InspectorPanel::OnRevisionChanged(const EditDocument&, uint64) noexcept {
    SyncComponents();
}

void InspectorPanel::SyncComponents() noexcept {
    // 컴포넌트가 더해지거나 빠지거나 부착이 바뀌었을 수 있다. 바뀐 것이 없으면 트리는 그대로다.
    const ObjectHandle actor = components_->Actor();
    World* world = worldSource_.GetWorld();
    WorldDocument* document = worldSource_.Document();
    if (actor.IsNull() || world == nullptr || document == nullptr) {
        return;
    }

    if (world->IsPendingDestroy(actor) || world->GetOwningActor(actor) != actor) {
        // 선택 정리와 보기의 대상 빼기가 뒤따른다.
        ShowComponents({}, {});
        return;
    }

    const usize picked = components_->Picked().Size();
    if (!ShowTree(*world, actor)) {
        return;
    }

    // 잠긴 탭이 보던 컴포넌트가 사라졌다. 보기에 맡기면 볼 것이 없어 잠금이 풀린다 — Actor가 살아
    // 있으니 남은 것(없으면 Actor)을 보인다. 잠기지 않은 탭은 편집기 선택이 정리되며 따라간다.
    if (view_->IsLocked() && components_->Picked().Size() != picked) {
        ShowOwnTargets(*document, actor, components_->Picked());
    }
}

void InspectorPanel::Follow() noexcept {
    if (releasing_) {
        return;
    }

    WorldDocument* document = worldSource_.Document();
    if (!worldSource_.IsOpen() || document == nullptr) {
        ShowComponents({}, {});
        if (auto shown = view_->ShowMessage(Text(InspectorNoLevelText)); !shown) {
            Log::Warning(LogInspector, "The Inspector could not show its empty text ({Error})",
                         ErrorCodeName(shown.Error()));
        }

        return;
    }

    // 잠긴 보기는 선택을 따르지 않는다(29장 ST6d3a — UE SActorDetails bOverrideLock 없음). World가
    // 바뀌면 OnWorldReleasing이 먼저 풀었다.
    if (view_->IsLocked()) {
        return;
    }

    if (auto read = selected_.Read(document->GetWorld(), document->Selection().Elements()); !read) {
        Log::Warning(LogInspector, "The Inspector could not read the level selection ({Error})",
                     ErrorCodeName(read.Error()));
    }

    ShowRead(*document);
}

void InspectorPanel::OnInspectRequested(EditorWorldSource&,
                                        Span<const ObjectHandle> objects) noexcept {
    WorldDocument* document = worldSource_.Document();
    if (document == nullptr || view_->IsLocked()) {
        return;
    }

    if (auto read = selected_.Read(document->GetWorld(), objects); !read) {
        Log::Warning(LogInspector, "The Inspector could not read the requested objects ({Error})",
                     ErrorCodeName(read.Error()));
        return;
    }

    if (!selected_.Actors().IsEmpty() || !selected_.Components().IsEmpty()) {
        ShowRead(*document);
        return;
    }

    // Actor도 컴포넌트도 아닌 레벨의 객체다(지형의 edit layer 등). 트리에 보일 Actor가 없다.
    Array<ObjectHandle> others(allocator_);
    for (const ObjectHandle object : objects) {
        if (!document->Contains(object)) {
            continue;
        }

        if (auto added = others.TryPushBack(object); !added) {
            Log::Warning(LogInspector,
                         "The Inspector could not read the requested objects ({Error})",
                         ErrorCodeName(added.Error()));
            return;
        }
    }

    if (others.IsEmpty()) {
        Follow();
        return;
    }

    ShowComponents({}, {});
    // 실패는 보기가 알린다.
    (void)view_->SetTargets(
        {.document = document, .commands = &worldSource_.Commands(), .objects = others.View()});
}

ObjectHandle InspectorPanel::ReadActor(World& world) const noexcept {
    const Span<const ObjectHandle> actors = selected_.Actors();
    if (!actors.IsEmpty()) {
        return actors.Size() == 1 ? actors[0] : ObjectHandle{};
    }

    ObjectHandle owner{};
    for (const ObjectHandle component : selected_.Components()) {
        const ObjectHandle actor = world.GetOwningActor(component);
        if (!owner.IsNull() && actor != owner) {
            return {};
        }

        owner = actor;
    }

    return owner;
}

void InspectorPanel::ShowRead(WorldDocument& document) noexcept {
    const Span<const ObjectHandle> actors = selected_.Actors();
    const Span<const ObjectHandle> components = selected_.Components();
    ShowComponents(ReadActor(document.GetWorld()), components);
    // 실패는 보기가 알린다(대상 없음 안내가 된다).
    (void)view_->SetTargets({.document = &document,
                             .commands = &worldSource_.Commands(),
                             .objects = components.IsEmpty() ? actors : components});
}

Result<void> InspectorPanel::BuildSplit() noexcept {
    auto tree = SharedPtr<ComponentTreeView>::TryMake(allocator_, allocator_, shaper_);
    auto split = SharedPtr<ui::Splitter>::TryMake(allocator_, allocator_);
    if (!tree || !split) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto built = tree.Value()->Initialize(this);
    if (built) {
        tree.Value()->SetVisibility(ui::Visibility::Collapsed);
        split.Value()->SetOrientation(ui::StackDirection::Vertical);
        built = split.Value()->SetStyle(
            {.handle = ui::StyleBrush::Color(LinearColor::FromSRGB(InspectorSplitColor)),
             .handleHighlight =
                 ui::StyleBrush::Color(LinearColor::FromSRGB(InspectorSplitHoverColor)),
             .handleSize = InspectorSplitThickness});
    }

    if (built) {
        built = split.Value()->AddSlot(
            tree.Value(),
            {.minSize = InspectorSplitMinHeight,
             .onResized = Delegate<void(float)>::CreateLambda([this](float value) noexcept {
                 treeShare_ = value;
                 resizing_ = true;
             })});
    }

    if (built) {
        built = split.Value()->AddSlot(
            view_, {.minSize = InspectorSplitMinHeight,
                    .onResized = Delegate<void(float)>::CreateLambda([this](float value) noexcept {
                        viewShare_ = value;
                        resizing_ = true;
                    })});
    }

    // 값은 사용자 설정이다 — 탭 넷이 같은 몫을 쓴다.
    if (built) {
        built = split.Value()->SetSlotValueSource(
            InspectorTreeSlot, Delegate<float()>::CreateLambda([this]() noexcept {
                return resizing_ ? treeShare_ : ComponentTreeRatio();
            }));
    }

    if (built) {
        built = split.Value()->SetSlotValueSource(
            InspectorViewSlot, Delegate<float()>::CreateLambda([this]() noexcept {
                return resizing_ ? viewShare_ : 1.0f - ComponentTreeRatio();
            }));
    }

    // 이름 줄은 트리 위에 있다(47.1절 — Tab 순서도 먼저다).
    nameArea_ = view_->SharedNameArea();
    if (built) {
        built = TryAddChild(nameArea_);
    }

    if (built) {
        built = TryAddChild(split.Value());
    }

    if (!built) {
        return built;
    }

    components_ = tree.Value();
    components_->SetOnPicked(ComponentTreeView::PickedHandler::CreateLambda(
        [this](Span<const ObjectHandle> picked) noexcept { OnComponentsPicked(picked); }));
    view_->NameArea()->SetNameEditing(
        {.canEdit = Delegate<bool()>::CreateLambda([this]() noexcept { return CanEdit(); }),
         .verify = Delegate<bool(StringView, Text&)>::CreateLambda(
             [](StringView text, Text& error) noexcept { return VerifyActorName(text, error); }),
         .commit = Delegate<void(StringView)>::CreateLambda(
             [this](StringView text) noexcept { RenameActors(text); })});
    split_ = split.Value();
    split_->SetOnFinishedResizing(
        Delegate<void()>::CreateLambda([this]() noexcept { SaveSplit(); }));
    return BuildAddButton();
}

float InspectorPanel::ComponentTreeRatio() const noexcept {
    const float ratio = preferences_.Values().componentTreeRatio;
    if (!math::IsFinite(ratio)) {
        return InspectorUserSettings{}.componentTreeRatio;
    }

    return math::Clamp(ratio, InspectorMinTreeRatio, InspectorMaxTreeRatio);
}

void InspectorPanel::SaveSplit() noexcept {
    const float total = treeShare_ + viewShare_;
    if (!resizing_) {
        return;
    }

    resizing_ = false;
    if (total > 0.0f) {
        // 실패는 설정이 Error로 알린다(몫은 앞 값으로 돌아간다).
        (void)preferences_.SetComponentTreeRatio(treeShare_ / total);
    }

    split_->InvalidateLayout();
}

void InspectorPanel::ShowComponents(ObjectHandle actor,
                                    Span<const ObjectHandle> components) noexcept {
    World* world = worldSource_.GetWorld();
    if (actor.IsNull() || world == nullptr) {
        components_->Clear();
        components_->SetVisibility(ui::Visibility::Collapsed);
        InvalidateLayout();
        return;
    }

    if (ShowTree(*world, actor)) {
        components_->SetPicked(components);
    }
}

bool InspectorPanel::ShowTree(World& world, ObjectHandle actor) noexcept {
    const auto shown = components_->Show(world, worldSource_.Types(), actor);
    if (!shown) {
        Log::Warning(LogInspector, "The component tree could not be built ({Error})",
                     ErrorCodeName(shown.Error()));
    }

    const ui::Visibility visibility = shown ? ui::Visibility::Visible : ui::Visibility::Collapsed;
    if (components_->GetVisibility() != visibility) {
        components_->SetVisibility(visibility);
        InvalidateLayout();
    }

    return shown.IsOk();
}

void InspectorPanel::ShowOwnTargets(WorldDocument& document, ObjectHandle actor,
                                    Span<const ObjectHandle> components) noexcept {
    // 실패는 보기가 알린다(대상 없음 안내가 된다).
    const Span<const ObjectHandle> self(&actor, 1);
    (void)view_->SetTargets({.document = &document,
                             .commands = &worldSource_.Commands(),
                             .objects = components.IsEmpty() ? self : components});
}

void InspectorPanel::OnComponentsPicked(Span<const ObjectHandle> components) noexcept {
    WorldDocument* document = worldSource_.Document();
    const ObjectHandle actor = components_->Actor();
    if (document == nullptr || actor.IsNull()) {
        return;
    }

    if (view_->IsLocked()) {
        // 잠긴 탭은 자기 속성만 바꾼다(47.1절).
        ShowOwnTargets(*document, actor, components);
        return;
    }

    Array<ObjectHandle> handles(allocator_);
    auto listed = handles.TryPushBack(actor);
    if (listed) {
        listed = handles.TryAppend(components);
    }

    if (!listed) {
        Log::Warning(LogInspector, "The picked components could not be listed ({Error})",
                     ErrorCodeName(listed.Error()));
        Follow();
        return;
    }

    CommandHeader header;
    header.document = document->Id();
    header.expectedRevision = AnyRevision;
    const uint64 selectionSerial = document->Selection().Serial();
    const CommandResult result = worldSource_.Commands().Select(
        header, SelectionEdit{.mode = SelectionMode::Replace, .handles = handles.View()},
        InspectorTreePickTitle);
    if (!result.IsSuccess()) {
        Log::Warning(LogInspector,
                     "The picked components could not be selected ({Status}, {Issue})",
                     CommandStatusName(result.status), CommandIssueName(result.issue));
        // 트리를 편집기 선택으로 되돌린다.
        Follow();
        return;
    }

    // 편집 모드가 보여 달라고 한 객체를 보이는 동안(RequestInspect) 레벨 선택과 같은 줄을 고르면
    // 선택이 바뀌지 않아 알림이 없다.
    if (document->Selection().Serial() == selectionSerial) {
        Follow();
    }
}

Vec2 InspectorPanel::ComputeDesiredSize(float) const noexcept {
    Vec2 size = split_ ? split_->GetDesiredSize() : Vec2{};
    if (nameArea_ && nameArea_->GetVisibility() != ui::Visibility::Collapsed) {
        const Vec2 name = nameArea_->GetDesiredSize();
        size.x = size.x > name.x ? size.x : name.x;
        size.y += name.y + InspectorNameAreaTop;
    }

    return size;
}

Result<void> InspectorPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!split_) {
        return Result<void>::Success();
    }

    // 위에서부터 이름 줄, 트리와 속성이다.
    float top = 0.0f;
    if (nameArea_ && nameArea_->GetVisibility() != ui::Visibility::Collapsed) {
        const float wanted = nameArea_->GetDesiredSize().y;
        const float width = geometry.size.x - InspectorNameAreaLeft;
        if (auto placed = nameArea_->ArrangeIfNeeded(geometry.MakeChild(
                {width > 0 ? width : 0, wanted},
                {1, 0, 0, 1, InspectorNameAreaLeft, InspectorNameAreaTop}, {}, {}));
            !placed) {
            return placed;
        }

        const float bottom = InspectorNameAreaTop + wanted;
        top = bottom < geometry.size.y ? bottom : geometry.size.y;
    }

    return split_->ArrangeIfNeeded(
        geometry.MakeChild({geometry.size.x, geometry.size.y - top}, {1, 0, 0, 1, 0, top}, {}, {}));
}

} // namespace rocks::editor

#include "InspectorPanel.h"

#include "ComponentTree/ComponentPicker.h"
#include "ComponentTree/ComponentTreeView.h"
#include "InspectorLog.h"
#include "InspectorNameArea.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/ActorRename.h>
#include <EditorBackend/WorldEditing/ComponentActions.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/LevelViewportKeys.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <Inspector/InspectorView.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextShaper.h>
#include <World/LevelScript.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/WorldSettings.generated.h>

// Inspector 패널의 컴포넌트 더하기와 트리 편집 host다(Docs/Design/RocksStrata 47.6.1절 4·6·7).
namespace rocks::editor {

namespace {

// 더하기 단추다(UE SComponentClassCombo "Add").
constexpr TextLiteral AddComponentText = Loc("Inspector.AddComponent", "Add");
constexpr TextLiteral AddComponentToolTip =
    Loc("Inspector.AddComponentToolTip", "Adds a new component to this actor");

constexpr TextLiteral DuplicateFailedText =
    Loc("Inspector.Duplicate.Failed", "The selection could not be duplicated.");

// 이름 검사 문구다(Outliner의 이름 바꾸기와 같은 글).
constexpr TextLiteral EmptyNameText = Loc("Inspector.Rename.Empty", "The name cannot be empty");
constexpr TextLiteral LongNameText = Loc("Inspector.Rename.TooLong", "The name is too long");

} // namespace

bool InspectorPanel::VerifyActorName(StringView text, Text& error) noexcept {
    switch (ActorRename::Validate(text)) {
    case ActorLabelIssue::None:
        return true;
    case ActorLabelIssue::Empty:
        error = EmptyNameText;
        return false;
    case ActorLabelIssue::TooLong:
        error = LongNameText;
        return false;
    }

    return false;
}

void InspectorPanel::RenameActors(StringView text) noexcept {
    const ComponentEditTarget target = EditTarget();
    Array<ObjectHandle> actors(allocator_);
    if (!target.IsValid() || !CanEdit()) {
        return;
    }

    if (auto listed = view_->NamedActors(actors); !listed) {
        Log::Warning(LogInspector, "The actors to rename could not be listed ({Error})",
                     ErrorCodeName(listed.Error()));
        return;
    }

    const CommandResult renamed =
        ActorRename::Rename({.allocator = target.allocator,
                             .world = target.world,
                             .document = target.document,
                             .commands = target.commands},
                            target.document->Revision(), actors.View(), text);
    if (!renamed.IsSuccess()) {
        Log::Warning(LogInspector, "The actors could not be renamed ({Status}, {Issue}, {Error})",
                     CommandStatusName(renamed.status), CommandIssueName(renamed.issue),
                     ErrorCodeName(renamed.error));
    }
}

ComponentEditTarget InspectorPanel::EditTarget() noexcept {
    WorldDocument* document = worldSource_.Document();
    World* world = worldSource_.GetWorld();
    if (!worldSource_.IsOpen() || document == nullptr || world == nullptr) {
        return {};
    }

    return {.allocator = &allocator_,
            .world = world,
            .document = document,
            .commands = &worldSource_.Commands(),
            .structure = &worldSource_.StructureCommands(),
            .selects = !view_->IsLocked()};
}

bool InspectorPanel::CanEdit() const noexcept {
    return worldSource_.IsOpen() &&
           (shell_.tryout == nullptr || !shell_.tryout->IsTryoutInProgress());
}

const EditorCommands* InspectorPanel::ShellCommands() const noexcept {
    return shell_.commands;
}

void InspectorPanel::FrameObject(ObjectHandle object) noexcept {
    const ObjectHandle objects[] = {object};
    worldSource_.RequestFrame(objects);
}

bool InspectorPanel::ProcessLevelKey(const ui::KeyChord& chord, bool repeat) noexcept {
    return shell_.levelKeys != nullptr && shell_.levelKeys->Process(chord, repeat);
}

bool InspectorPanel::ShowsAddButton() const noexcept {
    World* world = worldSource_.GetWorld();
    if (world == nullptr || !CanEdit() ||
        components_->GetVisibility() == ui::Visibility::Collapsed) {
        return false;
    }

    // WorldSettings에는 컴포넌트를 더하지 않는다(UE bHideComponentsTree).
    return !world->With<WorldSettings>(components_->Actor(), [](WorldSettings&) noexcept {}).IsOk();
}

Result<void> InspectorPanel::BuildAddButton() noexcept {
    auto button = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, shaper_);
    if (!button) {
        return Result<void>::Failure(button.Error());
    }

    auto built = button.Value()->Initialize(
        {.kind = ui::ActionButtonKind::Positive,
         .text = Text(AddComponentText),
         .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(this, &InspectorPanel::MakeAddMenu)});
    if (built) {
        built = ui::SetTextToolTip(*button.Value(), allocator_, shaper_, Text(AddComponentToolTip));
    }

    if (built) {
        // Tryout 시작·끝에는 알림이 없어 프레임마다 묻는다.
        built = button.Value()->BindVisibility(
            Delegate<ui::Visibility()>::CreateLambda([this]() noexcept {
                return ShowsAddButton() ? ui::Visibility::Visible : ui::Visibility::Collapsed;
            }));
    }

    if (built) {
        built = view_->NameArea()->SetCustomContent(button.Value());
    }

    if (!built) {
        return built;
    }

    // 열리면 검색 칸에 바로 쓴다.
    button.Value()->SetFocusMenuOnOpen(true);
    add_ = button.Value();
    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>> InspectorPanel::MakeAddMenu() noexcept {
    TypeRegistry* types = worldSource_.Types();
    World* world = worldSource_.GetWorld();
    if (types == nullptr || world == nullptr) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }

    // 레벨 스크립트는 충돌·그리기 컴포넌트를 갖지 못한다(LevelScript LD18 — World가 거부한다).
    const bool script =
        world->With<LevelScript>(components_->Actor(), [](LevelScript&) noexcept {}).IsOk();
    const TypeId excluded = script ? ObjectTypeIdOf<PrimitiveComponent>() : TypeId{};

    auto picker = SharedPtr<ComponentPicker>::TryMake(allocator_, allocator_, shaper_, platform_);
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *add_);
    if (!picker || !context) {
        return Result<SharedPtr<ui::Element>>::Failure(picker ? context.Error() : picker.Error());
    }

    if (auto ready =
            picker.Value()->Initialize(*types,
                                       ComponentPicker::PickedHandler::CreateLambda(
                                           [this](const ComponentCatalogEntry& entry) noexcept {
                                               // 닫은 뒤 더한다 — 초점이 돌아온 다음 이름 편집이
                                               // 열린다.
                                               add_->Close();
                                               AddComponent(entry);
                                           }),
                                       excluded);
        !ready) {
        Log::Warning(LogInspector, "The component list could not be built ({Error})",
                     ErrorCodeName(ready.Error()));
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    ui::MenuBuilder menu(context.Value(), add_.Get());
    menu.AddWidget(Text(), picker.Value());
    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<ui::Element>>::Success(panel.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(panel.Error());
}

void InspectorPanel::AddComponent(const ComponentCatalogEntry& entry) noexcept {
    const ComponentEditTarget target = EditTarget();
    const ObjectHandle actor = components_->Actor();
    if (!target.IsValid() || !CanEdit() || actor.IsNull()) {
        return;
    }

    ComponentAddRequest request{.actor = actor, .type = entry.type, .name = entry.shapeName};
    if (!entry.shapePath.IsEmpty()) {
        auto path = ParseLogicalPath(allocator_, entry.shapePath);
        const bool open = assets_.assets != nullptr && assets_.assets->IsOpen();
        auto mesh = path && open ? assets_.assets->Service().Index().FindByPath(path.Value())
                                 : Result<const AssetIndexEntry*>::Failure(
                                       path ? ErrorCode::NotReady : path.Error());
        if (!mesh) {
            // 빈 메시 컴포넌트로 조용히 바꾸지 않는다.
            Log::Warning(LogInspector,
                         "The basic shape '{Path}' could not be found ({Error}); no component is "
                         "added",
                         entry.shapePath, ErrorCodeName(mesh.Error()));
            return;
        }

        request.mesh = mesh.Value()->id;
    }

    for (const ObjectHandle picked : components_->Picked()) {
        if (target.world->With<SceneComponent>(picked, [](SceneComponent&) noexcept {})) {
            request.parent = picked;
            break;
        }
    }

    const CommandResult added = ComponentActions::Add(target, target.document->Revision(), request);
    if (!added.IsSuccess()) {
        Log::Warning(LogInspector, "The component could not be added ({Status}, {Issue}, {Error})",
                     CommandStatusName(added.status), CommandIssueName(added.issue),
                     ErrorCodeName(added.error));
        return;
    }

    const ObjectHandle created[] = {added.created};
    ShowCreatedComponents(target, actor, created);
}

void InspectorPanel::DuplicateComponents(Span<const ObjectHandle> components) noexcept {
    const ComponentEditTarget target = EditTarget();
    const ObjectHandle actor = components_->Actor();
    if (!target.IsValid() || !CanEdit() || actor.IsNull()) {
        return;
    }

    Array<ObjectHandle> copies(allocator_);
    const CommandResult made =
        ComponentActions::Duplicate(target, target.document->Revision(), components, copies);
    if (made.IsSuccess()) {
        ShowCreatedComponents(target, actor, copies.View());
        return;
    }

    Log::Warning(
        LogInspector, "The components could not be duplicated ({Status}, {Issue}, {Error})",
        CommandStatusName(made.status), CommandIssueName(made.issue), ErrorCodeName(made.error));
    if (shell_.notifications == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Text(DuplicateFailedText);
    info.defaultState = ui::NotificationCompletionState::Fail;
    if (shell_.notifications->HasShowLog()) {
        (void)shell_.notifications->AddShowLogLink(info);
    }

    // 알림을 띄우지 못하면 알림 서비스가 Warning을 남긴다.
    (void)shell_.notifications->Add(Move(info));
}

void InspectorPanel::ShowCreatedComponents(const ComponentEditTarget& target, ObjectHandle actor,
                                           Span<const ObjectHandle> created) noexcept {
    // 문서 알림이 트리를 다시 지었다. 잠긴 탭은 편집기 선택을 바꾸지 않았으므로 자기 고름을 바꾼다.
    if (!target.selects) {
        components_->SetPicked(created);
        ShowOwnTargets(*worldSource_.Document(), actor, created);
    }

    // 여럿의 이름은 한꺼번에 고칠 수 없다. 첫 것만 보인다.
    if (created.Size() > 1) {
        components_->RevealComponent(created[0]);
        return;
    }

    const ui::Application* application = ui::Application::Find(*this);
    components_->BeginRename(created[0], application != nullptr ? application->LastInputUser() : 0);
}

} // namespace rocks::editor

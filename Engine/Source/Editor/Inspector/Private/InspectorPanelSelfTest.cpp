#include "InspectorPanel.h"

#include "ComponentTree/ComponentCatalog.h"
#include "ComponentTree/ComponentTreeRow.h"
#include "ComponentTree/ComponentTreeView.h"
#include "InspectorLog.h"
#include "InspectorNameArea.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <Inspector/InspectorView.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <ToolElements/Inputs/TransformRowValue.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Text/TextLabel.h>
#include <World/Actor.generated.h>
#include <World/Lights/PointLight.generated.h>
#include <World/Lights/PointLight.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// Inspector 패널 self-test다(Docs/Design/RocksStrata 29장 29.5절): 레벨 상태와 보기가 맞는지 보고,
// self-test 프로젝트면 레벨을 만들어 열고 Actor 하나를 Spawn해 root SceneComponent를 붙여 고른
// 뒤 Inspector가 그 Actor를 보이고(Transform 구획 행·Enabled 행), 값 칸 handle로 값을 바꾸면 Actor
// 값·Transaction 제목("Edit Actor Enabled")이 맞고, 캡처(Inspector.ppm)한 프레임의 Scale 행 이름
// 뒤에 배율 잠금이 있고, Undo로 돌아가 값 칸이 다시 읽는지, 잠그면 다른 선택(label 붙은 Actor)에도
// 첫 Actor를 보이고 풀면 지금 선택을 따르는지, 컴포넌트 트리에서 고르면 선택·속성·이름 줄이
// 맞는지(47장 — InspectorComponents.ppm), 더하기 목록이 열리고(InspectorAddComponent.ppm)
// 도형을 더하면 이름 편집이 열리는지(InspectorRenameComponent.ppm), Ctrl+D가 그 도형을 복제하고
// 이름 편집을 여는지(InspectorDuplicateComponent.ppm), 문맥 메뉴가 열리는지
// (InspectorComponentMenu.ppm), 점 광원을 고르면 컴포넌트 행이
// 함께 보이는지 (InspectorActorFields.ppm), 선택을 비우면 대상 없음 안내인지 확인하고 레벨을 닫는다
// (셸 self-test는 레벨 없는 상태를 다시 본다).
namespace rocks::editor {

namespace {

// 만들 레벨 경로다(차 있으면 복제 이름 규칙의 첫 빈 경로).
constexpr StringView SelfTestLevelPath = "/Game/Maps/InspectorSelfTest";
// 바꿀 행이다(Actor의 Activation 범주 enabled — Edit bool).
constexpr StringView EnabledRow = "Actor/Activation/enabled";
constexpr StringView EnabledEditTitle = "Edit Actor Enabled";
// Actor 배치의 Transform 구획 행이다(root SceneComponent의 relativeTransform 멤버).
constexpr StringView TransformRows[] = {"Actor/Transform/relativeTransform.translation",
                                        "Actor/Transform/relativeTransform.rotation",
                                        "Actor/Transform/relativeTransform.scale"};
// 배율 잠금을 가진 비율 행이다(29장 ST6d2c2).
constexpr StringView ScaleRow = TransformRows[2];
// 캡처 파일 이름이다.
constexpr StringView InspectorCaptureFileName = "Inspector.ppm";
constexpr StringView InspectorTreeCaptureFileName = "InspectorComponents.ppm";
constexpr StringView InspectorFieldsCaptureFileName = "InspectorActorFields.ppm";
constexpr StringView InspectorAddCaptureFileName = "InspectorAddComponent.ppm";
constexpr StringView InspectorRenameCaptureFileName = "InspectorRenameComponent.ppm";
constexpr StringView InspectorDuplicateCaptureFileName = "InspectorDuplicateComponent.ppm";
constexpr StringView InspectorComponentMenuCaptureFileName = "InspectorComponentMenu.ppm";
// 더하기 흐름이 놓을 기본 도형이다.
constexpr StringView AddedShapePath = "/Engine/BasicShapes/Cube";
// 이름 편집이 열리기를 기다리는 프레임 수다(트리가 기다리는 상한과 같다).
constexpr uint32 RenameOpenFrames = 8;
// 점 광원 Actor를 골랐을 때의 컴포넌트 행과 Actor 자신의 행이다(47.5절 CT2 — 같은 범주).
constexpr StringView LightComponentRow = "PointLight/Rendering/pointLightComponent/visible";
constexpr StringView LightActorRow = "PointLight/Rendering/hidden";
// 잠금 흐름에서 두 번째로 고를 Actor의 label이다(이름 줄로 보는 Actor를 가린다).
constexpr StringView SelfTestLockLabel = "Inspector Lock Probe";

// element 아래(자신 포함)의 첫 변환 행 값 칸이다(없으면 null).
const ui::TransformRowValue* FindScaleValue(const ui::Element& element) noexcept {
    if (const auto* value = ui::ElementCast<ui::TransformRowValue>(&element); value != nullptr) {
        return value;
    }

    for (usize index = 0; index < element.ChildCount(); ++index) {
        if (const ui::Element* child = element.ChildAt(index); child != nullptr) {
            if (const ui::TransformRowValue* found = FindScaleValue(*child); found != nullptr) {
                return found;
            }
        }
    }

    return nullptr;
}

// target이 root 아래(자신 포함)에 놓였는지다.
bool HoldsElement(const ui::Element& root, const ui::Element& target) noexcept {
    for (const ui::Element* at = &target; at != nullptr; at = at->Parent()) {
        if (at == &root) {
            return true;
        }
    }

    return false;
}

} // namespace

bool InspectorPanel::SelfCheck(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogInspector, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };
    if (!expect(initialized_ && view_, "the Inspector panel is built")) {
        return false;
    }

    view_->FlushPending();
    const bool open = session_.IsOpen();
    expect(open || (!view_->IsShowingGrid() && view_->TargetCount() == 0),
           "the Inspector shows its empty text without a level");
    if (open && session_.Document() != nullptr) {
        // 컴포넌트를 골랐으면 그것이, 아니면 Actor가 대상이다(47장 STD292).
        LevelSelectionView selected(allocator_);
        const bool read = expect(
            selected
                .Read(session_.Document()->GetWorld(), session_.Document()->Selection().Elements())
                .IsOk(),
            "the level selection is read");
        const usize wanted = selected.Components().IsEmpty() ? selected.Actors().Size()
                                                             : selected.Components().Size();
        expect(!read || view_->TargetCount() == wanted, "the Inspector shows the level selection");
    }

    // 레벨 흐름은 콘텐츠를 만드므로 self-test 프로젝트에서만 한다(23장 STD58과 같다).
    if (context.scratchProject) {
        passed = CheckLevelFlow(context) && passed;
    } else {
        Log::Info(LogInspector, "The Inspector level checks are skipped on a user project");
    }

    // 게임 타입 검사는 콘텐츠를 쓰지 않으므로 사용자 프로젝트에서도 한다(30.4절 9 ST7e2).
    if (!context.selfTestType.IsEmpty()) {
        passed = CheckGameType(context.selfTestType) && passed;
    }

    return passed;
}

bool InspectorPanel::CheckLevelFlow(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogInspector, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };
    if (!expect(assets_.assets != nullptr && !session_.IsOpen(),
                "the Inspector level flow starts without a level and with an asset session")) {
        return false;
    }

    AssetOperationReport report(allocator_);
    AssetDiagnostic failure;
    if (!expect(assets_.assets->CreateLevel(SelfTestLevelPath, report).IsOk(),
                "the Inspector self-test level is created") ||
        !expect(session_.Open(report.id, &failure).IsOk() && session_.Document() != nullptr,
                "the Inspector self-test level opens")) {
        return false;
    }

    expect(!view_->IsShowingGrid() && view_->TargetCount() == 0,
           "the Inspector shows its empty text without a selection");
    const auto header = [this]() noexcept {
        WorldDocument& document = *session_.Document();
        return CommandHeader{.requestId = ++requestId_,
                             .document = document.Id(),
                             .expectedRevision = document.Revision()};
    };

    // Actor 하나를 Spawn해 고른다(선택 통지 → 보기가 그 Actor를 보인다).
    SpawnParams params;
    params.level = session_.Level();
    const CommandResult spawned =
        session_.StructureCommands().SpawnActor(header(), ObjectTypeIdOf<Actor>(), params);
    const ObjectHandle actor =
        spawned.status == CommandStatus::Success ? spawned.created : ObjectHandle{};
    // root SceneComponent를 붙인다(Transform 구획이 그 상대 Transform을 보인다 — 29장 ST6d2a).
    // root 지정 명령이 아직 없어 World에서 바로 정한다(레벨은 버리고 닫는다).
    bool rooted = false;
    if (!actor.IsNull() && session_.GetWorld() != nullptr) {
        const CommandResult added = session_.StructureCommands().AddComponent(
            header(), actor, ObjectTypeIdOf<SceneComponent>());
        if (added.status == CommandStatus::Success && !added.created.IsNull()) {
            auto set = session_.GetWorld()->With<Actor>(actor, [&added](Actor& value) noexcept {
                return value.SetRootComponent(added.created).IsOk();
            });
            rooted = set.IsOk() && set.Value();
        }
    }

    const ObjectHandle chosen[] = {actor};
    const bool selected =
        expect(!actor.IsNull(), "the Inspector self-test actor is spawned") &&
        expect(rooted, "the Inspector self-test actor has a root scene component") &&
        expect(session_.Commands()
                       .Select(header(), {.mode = SelectionMode::Replace, .handles = chosen})
                       .status == CommandStatus::Success,
               "the Inspector self-test actor is selected");
    if (selected) {
        view_->FlushPending();
        expect(view_->TargetCount() == 1 && view_->IsShowingGrid(),
               "the Inspector shows the selected actor");
        for (const StringView row : TransformRows) {
            expect(view_->FindField(row).IsValid(),
                   "the Inspector shows the Transform section rows of the root component");
        }
        FieldHandle enabled = view_->FindField(EnabledRow);
        FieldValue value(allocator_);
        const bool readable = expect(enabled.IsValid() && enabled.IsEditable(),
                                     "the Inspector shows the editable Enabled row") &&
                              expect(enabled.Read(value).IsOk() && value.boolean,
                                     "the Enabled row reads the actor value");
        if (readable) {
            value.boolean = false;
            auto set = enabled.Set(value);
            TransactionHistory& history = session_.Document()->History();
            expect(set.IsOk() && set.Value().IsSuccess(), "the Enabled row writes the value");
            view_->FlushPending();
            FieldValue written(allocator_);
            expect(enabled.Read(written).IsOk() && !written.boolean,
                   "the actor shows the written value");
            expect(history.NextUndoTitle() == EnabledEditTitle,
                   "the Inspector edit is one transaction titled Edit Actor Enabled");
            // 캡처는 프레임을 그린다 — 행과 값 칸이 생긴다(그 뒤 Undo가 칸을 다시 보인다).
            const bool captured = context.capture.IsBound() &&
                                  expect(context.capture.Execute(InspectorCaptureFileName),
                                         "the Inspector panel is captured");
            // 그린 Scale 행은 배율 칸이고 그 잠금 버튼이 같은 행 이름 뒤에 있다(29장 ST6d2c2).
            if (captured) {
                const ui::Element* scaleRow =
                    view_->Grid()->RowElement(view_->FindField(ScaleRow).Key());
                const ui::TransformRowValue* scale =
                    scaleRow != nullptr ? FindScaleValue(*scaleRow) : nullptr;
                const SharedPtr<ui::CheckBox> lock =
                    scale != nullptr ? scale->ScaleLock() : SharedPtr<ui::CheckBox>{};
                expect(lock && HoldsElement(*scaleRow, *lock),
                       "the Inspector Scale row shows the scale lock after its name");
            }
            expect(session_.Commands().Undo(header()).status == CommandStatus::Success,
                   "the Inspector edit is undone");
            view_->FlushPending();
            FieldValue restored(allocator_);
            expect(enabled.Read(restored).IsOk() && restored.boolean,
                   "the undo restores the actor value");
            expect(!captured || view_->LiveCellCount() != 0,
                   "the Inspector keeps its drawn value cells for the reread");
        }

        passed = CheckComponentTree(context, actor) && passed;
        passed = CheckComponentEdit(context, actor) && passed;
        passed = CheckComponentFields(context) && passed;
        // 다음 흐름은 첫 Actor에서 시작한다.
        const ObjectHandle first[] = {actor};
        expect(session_.Commands()
                       .Select(header(), {.mode = SelectionMode::Replace, .handles = first})
                       .status == CommandStatus::Success,
               "the Inspector self-test selects its first actor again");
        view_->FlushPending();

        // 잠그면 다른 선택에도 첫 Actor를 보이고, 풀면 지금 선택을 따른다(29장 ST6d3a).
        passed = CheckLock() && passed;

        // 선택을 비우면 대상 없음 안내다.
        expect(session_.Commands()
                       .Select(header(), {.mode = SelectionMode::Replace, .handles = {}})
                       .status == CommandStatus::Success,
               "the Inspector self-test selection is cleared");
        view_->FlushPending();
        expect(view_->TargetCount() == 0 && !view_->IsShowingGrid(),
               "the Inspector shows its empty text after the selection is cleared");
    }

    expect(session_.Close(true).IsOk(), "the Inspector self-test level closes");
    expect(!view_->IsShowingGrid() && view_->TargetCount() == 0,
           "the Inspector shows its empty text after the level closes");
    return passed;
}

bool InspectorPanel::CheckComponentTree(const PanelSelfCheckContext& context,
                                        ObjectHandle actor) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogInspector, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };
    const ComponentTreeModel& model = components_->Model();
    if (!expect(components_->GetVisibility() == ui::Visibility::Visible && model.Actor() == actor &&
                    model.ItemCount() == 2,
                "the Inspector shows the component tree of the selected actor")) {
        return passed;
    }

    // 행을 키보드로 옮겨 고른 것과 같은 길이다.
    ui::TreeView& tree = *components_->Tree();
    const auto pick = [&tree, &model](uint32 item) noexcept {
        auto row = tree.FindIndex(model.Item(item).key);
        return row.IsOk() && tree.NavigateToIndex(row.Value(), 0).IsOk();
    };
    // 루트 컴포넌트 행을 고른다.
    constexpr uint32 RootItem = ComponentTreeActorItem + 1;
    const ObjectHandle component = model.Item(RootItem).object;
    expect(pick(RootItem), "the component tree selects a component row");
    view_->FlushPending();
    const SelectionSet& selection = session_.Document()->Selection();
    expect(selection.Count() == 2 && selection.Contains(actor) && selection.Contains(component),
           "a component tree pick selects the actor and the component");
    expect(view_->TargetCount() == 1 && view_->IsShowingGrid(),
           "the Inspector shows the picked component");
    if (context.capture.IsBound()) {
        expect(context.capture.Execute(InspectorTreeCaptureFileName),
               "the Inspector component tree is captured");
    }

    expect(pick(ComponentTreeActorItem), "the component tree selects the actor row");
    view_->FlushPending();
    expect(selection.Count() == 1 && selection.Contains(actor),
           "the actor row clears the component selection");
    return passed;
}

bool InspectorPanel::CheckComponentEdit(const PanelSelfCheckContext& context,
                                        ObjectHandle actor) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogInspector, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };
    if (!context.drawFrames.IsBound() || session_.Types() == nullptr) {
        return passed;
    }

    // 단추 보이기는 프레임마다 정한다.
    if (!expect(context.drawFrames.Execute() && add_->GetVisibility() == ui::Visibility::Visible,
                "the Inspector shows the Add button for an actor")) {
        return passed;
    }

    if (expect(add_->Open().IsOk() && context.drawFrames.Execute() && add_->IsOpen(),
               "the component list opens") &&
        context.capture.IsBound()) {
        expect(context.capture.Execute(InspectorAddCaptureFileName),
               "the component list is captured");
    }

    add_->Close();
    expect(context.drawFrames.Execute() && !add_->IsOpen(), "the component list closes");

    Array<ComponentCatalogEntry> entries(allocator_);
    expect(ComponentCatalog::Collect(*session_.Types(), entries).IsOk(),
           "the component list is collected");
    const ComponentCatalogEntry* shape = nullptr;
    for (const ComponentCatalogEntry& entry : entries) {
        shape = entry.shapePath == AddedShapePath ? &entry : shape;
    }

    if (!expect(shape != nullptr, "the component list has the basic shapes")) {
        return passed;
    }

    const uint32 before = components_->Model().ItemCount();
    AddComponent(*shape);
    const ObjectHandle added =
        components_->Picked().Size() == 1 ? components_->Picked()[0] : ObjectHandle{};
    if (!expect(components_->Model().ItemCount() == before + 1 && !added.IsNull(),
                "the Inspector adds a basic shape component and selects it")) {
        return passed;
    }

    const SelectionSet& selection = session_.Document()->Selection();
    expect(selection.Count() == 2 && selection.Contains(actor) && selection.Contains(added),
           "the added component is selected with its actor");
    const auto editing = [this](ObjectHandle component) noexcept {
        const uint32 item = components_->Model().FindByObject(component);
        const ComponentTreeRow* row = item != ComponentTreeNoItem
                                          ? components_->RowFor(components_->Model().Item(item).key)
                                          : nullptr;
        return row != nullptr && row->Editor() != nullptr ? row->Editor() : nullptr;
    };
    // 이름 편집이 열리기를 기다려 fileName으로 찍고 닫는다.
    const auto captureName = [&](ObjectHandle component, StringView fileName,
                                 StringView openCheck) noexcept {
        bool opened = false;
        for (uint32 frame = 0; frame < RenameOpenFrames && !opened; ++frame) {
            const bool drawn = context.drawFrames.Execute();
            const ui::InlineEditableText* editor = editing(component);
            opened = drawn && editor != nullptr && editor->IsInEditMode();
        }

        if (!expect(opened, openCheck)) {
            return;
        }

        if (context.capture.IsBound()) {
            expect(context.capture.Execute(fileName), "the component name edit is captured");
        }

        if (ui::InlineEditableText* editor = editing(component)) {
            editor->CancelEditMode();
        }
    };
    captureName(added, InspectorRenameCaptureFileName,
                "the added component opens its name for editing");

    WorldDocument& document = *session_.Document();
    const auto undo = [&](StringView check) noexcept {
        expect(session_.Commands()
                       .Undo(CommandHeader{.requestId = ++requestId_, .document = document.Id()})
                       .status == CommandStatus::Success,
               check);
    };
    const input::InputEvent duplicateKey = input::InputEvent::KeyDown(input::Key::D);
    expect(
        components_
            ->OnKeyEvent({.input = duplicateKey, .chord = {.key = input::Key::D, .control = true}})
            .IsHandled(),
        "Ctrl+D works in the component tree");
    const ObjectHandle copy =
        components_->Picked().Size() == 1 ? components_->Picked()[0] : ObjectHandle{};
    if (expect(components_->Model().ItemCount() == before + 2 && !copy.IsNull() && copy != added,
               "Ctrl+D duplicates the component and selects the copy")) {
        captureName(copy, InspectorDuplicateCaptureFileName,
                    "the duplicated component opens its name for editing");
        ui::MenuAnchor* menu = components_->ContextMenu();
        if (expect(menu != nullptr && menu->Open().IsOk() && context.drawFrames.Execute() &&
                       menu->IsOpen(),
                   "the component menu opens")) {
            if (context.capture.IsBound()) {
                expect(context.capture.Execute(InspectorComponentMenuCaptureFileName),
                       "the component menu is captured");
            }

            menu->Close();
        }

        undo("the duplicated component is undone");
        view_->FlushPending();
        expect(components_->Model().ItemCount() == before + 1,
               "the undo removes the duplicated component from the tree");
    }

    undo("the added component is undone");
    view_->FlushPending();
    expect(components_->Model().ItemCount() == before,
           "the undo removes the added component from the tree");
    return passed;
}

bool InspectorPanel::CheckComponentFields(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogInspector, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };
    WorldDocument& document = *session_.Document();
    SpawnParams params;
    params.level = session_.Level();
    const CommandResult spawned = session_.StructureCommands().SpawnActor(
        CommandHeader{.requestId = ++requestId_,
                      .document = document.Id(),
                      .expectedRevision = document.Revision()},
        ObjectTypeIdOf<PointLight>(), params, true);
    if (!expect(spawned.status == CommandStatus::Success,
                "the Inspector self-test spawns and selects a point light")) {
        return passed;
    }

    view_->FlushPending();
    expect(view_->TargetCount() == 1 && view_->FindField(LightComponentRow).IsValid(),
           "the Inspector shows the component rows of the selected actor");
    expect(view_->FindField(LightActorRow).IsValid(),
           "the Inspector keeps the actor rows next to the component rows");
    if (context.capture.IsBound()) {
        expect(context.capture.Execute(InspectorFieldsCaptureFileName),
               "the Inspector component rows are captured");
    }

    return passed;
}

bool InspectorPanel::CheckLock() noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogInspector, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };
    const auto header = [this]() noexcept {
        WorldDocument& document = *session_.Document();
        return CommandHeader{.requestId = ++requestId_,
                             .document = document.Id(),
                             .expectedRevision = document.Revision()};
    };
    const auto shownName = [this]() noexcept {
        const InspectorNameArea* area = view_->NameArea();
        return area != nullptr && area->NameLabel() != nullptr ? area->NameLabel()->GetText()
                                                               : StringView();
    };

    if (!expect(view_->NameArea() != nullptr && view_->SetLocked(true).IsOk() && view_->IsLocked(),
                "the Inspector locks its selected actor")) {
        return passed;
    }

    // label 붙은 Actor 하나를 더 Spawn해 고른다(잠긴 보기는 따르지 않는다).
    SpawnParams params;
    params.level = session_.Level();
    const CommandResult spawned =
        session_.StructureCommands().SpawnActor(header(), ObjectTypeIdOf<Actor>(), params);
    const ObjectHandle other =
        spawned.status == CommandStatus::Success ? spawned.created : ObjectHandle{};
    bool labeled = false;
    if (!other.IsNull() && session_.GetWorld() != nullptr) {
        auto set = session_.GetWorld()->With<Actor>(
            other, [](Actor& value) noexcept { return value.SetLabel(SelfTestLockLabel).IsOk(); });
        labeled = set.IsOk() && set.Value();
    }

    const ObjectHandle chosen[] = {other};
    if (!expect(labeled, "the Inspector lock actor is spawned with a label") ||
        !expect(session_.Commands()
                        .Select(header(), {.mode = SelectionMode::Replace, .handles = chosen})
                        .status == CommandStatus::Success,
                "the Inspector lock actor is selected")) {
        (void)view_->SetLocked(false);
        return passed;
    }

    view_->FlushPending();
    expect(view_->IsLocked() && view_->TargetCount() == 1 && shownName() != SelfTestLockLabel &&
               view_->FindField(TransformRows[0]).IsValid(),
           "the locked Inspector keeps showing the first actor");

    // 풀면 지금 선택(label 붙은 Actor)을 보인다.
    expect(view_->SetLocked(false).IsOk(), "the Inspector unlocks");
    view_->FlushPending();
    expect(!view_->IsLocked() && view_->TargetCount() == 1 && shownName() == SelfTestLockLabel,
           "the unlocked Inspector follows the current selection");
    return passed;
}

} // namespace rocks::editor

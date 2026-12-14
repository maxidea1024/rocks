#include "OutlinerView.h"

#include "../Placement/PlacementMenus.h"
#include "OutlinerViewWarnings.h"

#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/CommandMenuItems.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <Object/TypeRegistry.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Text/TextLabel.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// Outliner 본체의 레벨 흐름 self-test다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md STD70 —
// self- test 프로젝트에서만): 레벨을 만들어 열고 Actor 둘을 Spawn → 부착 → 이름 바꾸기 → 고르기
// 양방향 → 지우기 → Undo → 저장 → 닫고 다시 열기를 화면 경로(트리 선택·이름 확정·지우기·문맥 메뉴
// Undo)로 하고 모델·트리 보이는 줄로 확인한 뒤 레벨을 닫는다(셸 self-test는 레벨 없는 상태를 다시
// 본다).
namespace rocks::editor {

namespace {

// 만들 레벨 경로다(STD68 — 차 있으면 복제 이름 규칙의 첫 빈 경로).
constexpr StringView SelfTestLevelPath = "/Game/Maps/SelfTestLevel";
// 바꿀 이름이다.
constexpr StringView SelfTestRenamedLabel = "SelfTestParent";
// 배치 메뉴 길로 놓는 타입이다(36장 36.4절 — PA3b).
constexpr StringView SelfTestPlacedType = "PointLight";

} // namespace

bool OutlinerView::CheckLevelFlow() noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogLevelEditor, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };
    if (!expect(assets_ != nullptr && !session_.IsOpen(),
                "the Outliner level flow starts without a level and with an asset session")) {
        return false;
    }

    // 만들고 연다(레벨 바뀜 → 다시 만들기, 빈 레벨이다).
    AssetOperationReport report(allocator_);
    AssetDiagnostic failure;
    if (!expect(assets_->CreateLevel(SelfTestLevelPath, report).IsOk(),
                "the self-test level is created") ||
        !expect(session_.Open(report.id, &failure).IsOk() && session_.Document() != nullptr,
                "the self-test level opens")) {
        return false;
    }

    const AssetId level = report.id;
    FlushRebuild();
    expect(model_.ItemCount() == 0 && stack_->GetVisibility() == ui::Visibility::Visible,
           "the Outliner shows the empty level");

    // Actor 둘을 Spawn한다 → 행 둘. 빈 Actor에 SceneComponent를 더하면 루트가 되어(17장 17.11절
    // c3 개정 20, UE AddNewSubobject) 부착할 수 있다.
    World& world = *session_.GetWorld();
    const auto header = [this]() noexcept {
        WorldDocument& document = *session_.Document();
        return CommandHeader{.requestId = ++requestId_,
                             .document = document.Id(),
                             .expectedRevision = document.Revision()};
    };
    const auto spawn = [this, &header]() noexcept {
        // 열린 레벨에 둔다(SpawnParams::level이 null이면 영구 Level이라 Outliner에 없다).
        SpawnParams params;
        params.level = session_.Level();
        const CommandResult spawned =
            session_.StructureCommands().SpawnActor(header(), ObjectTypeIdOf<Actor>(), params);
        WarnOutlinerCommand(spawned, "spawn a self-test actor");
        if (spawned.status != CommandStatus::Success) {
            return ObjectHandle{};
        }

        const CommandResult rooted = session_.StructureCommands().AddComponent(
            header(), spawned.created, ObjectTypeIdOf<SceneComponent>());
        WarnOutlinerCommand(rooted, "add the root of a self-test actor");
        return rooted.status == CommandStatus::Success ? spawned.created : ObjectHandle{};
    };
    const ObjectHandle parent = spawn();
    const ObjectHandle child = spawn();
    FlushRebuild();
    const auto keyOf = [this](ObjectHandle actor) noexcept {
        const uint32 index = model_.FindByActor(actor);
        return index != OutlinerNoItem ? model_.Item(index).key : uint64{0};
    };
    const auto listed = [this, &keyOf](ObjectHandle actor) noexcept {
        const uint64 key = keyOf(actor);
        return key != 0 && tree_->FindIndex(key).IsOk();
    };
    expect(!parent.IsNull() && !child.IsNull() && model_.ItemCount() == 2 && listed(parent) &&
               listed(child),
           "the Outliner lists the two spawned actors");

    // 부착 → 자식 행(부모를 펼치면 보인다).
    WorldDocument* document = session_.Document();
    const ObjectHandle dragged[] = {child};
    expect(OutlinerActions::CheckAttach(world, dragged, parent) == ActorAttachCheck::Allowed,
           "the Outliner allows attaching one actor to another");
    WarnOutlinerCommand(OutlinerActions::Attach(Target(), document->Revision(), dragged, parent),
                        "attach the self-test actor");
    FlushRebuild();
    const uint32 parentIndex = model_.FindByActor(parent);
    const uint32 childIndex = model_.FindByActor(child);
    WarnOutlinerFailure(tree_->SetExpanded(keyOf(parent), true), "expand the self-test parent");
    expect(childIndex != OutlinerNoItem && model_.Item(childIndex).parent == parentIndex &&
               model_.RootCount() == 1 && listed(child),
           "the attached actor is a child row");

    // 이름 바꾸기 확정(행 편집 상자의 확정 경로) → label.
    CommitRename(keyOf(parent), SelfTestRenamedLabel, ui::TextCommitReason::Enter);
    FlushRebuild();
    const uint32 renamed = model_.FindByActor(parent);
    expect(renamed != OutlinerNoItem && model_.Item(renamed).label.View() == SelfTestRenamedLabel,
           "renaming in the Outliner changes the actor label");

    // 고르기: 트리 → 문서 선택, 문서 선택 → 트리.
    const usize undoBeforeSelect = document->History().UndoCount();
    SelectOnlyRow(keyOf(parent));
    expect(document->Selection().Count() == 1 && document->Selection().Contains(parent),
           "selecting a row selects the actor");
    expect(document->History().UndoCount() == undoBeforeSelect + 1,
           "selecting one row records one selection change");
    const ObjectHandle only[] = {child};
    WarnOutlinerCommand(OutlinerActions::Select(Target(), only), "select the self-test child");
    expect(tree_->SelectedKeys().Size() == 1 && tree_->IsSelected(keyOf(child)),
           "the tree follows the document selection");

    // 접기: 다시 채움이 숨은 자식을 트리 선택에서 빼도 문서 선택은 그대로다(UE Direct 무시).
    // 다시 펼치면 트리가 문서 선택을 다시 보인다.
    const usize undoBeforeCollapse = document->History().UndoCount();
    WarnOutlinerFailure(tree_->SetExpanded(keyOf(parent), false), "collapse the self-test parent");
    WarnOutlinerFailure(tree_->Arrange(tree_->GetGeometry()), "arrange the collapsed tree");
    expect(!tree_->IsSelected(keyOf(child)) && document->Selection().Count() == 1 &&
               document->Selection().Contains(child) &&
               document->History().UndoCount() == undoBeforeCollapse,
           "collapsing a parent keeps the hidden child selected in the level");
    WarnOutlinerFailure(tree_->SetExpanded(keyOf(parent), true), "expand the self-test parent");
    expect(tree_->IsSelected(keyOf(child)), "expanding the parent shows the child selected again");

    // 하나 고름 → Rename 켜짐(재지정 가능한 바인딩 — 26장 STD88).
    expect(commands_ && commands_->IsEnabled(GenericRenameCommand),
           "Rename is enabled with one selected actor");

    // 지우기(고른 자식 — Delete 바인딩 chord를 범위 목록에 Process) → 행 하나, 문맥 메뉴 Undo → 둘.
    expect(commands_ &&
               commands_->Process(CommandShortcut(*commands_, GenericDeleteCommand), false),
           "the Delete chord runs the Outliner Delete command");
    FlushRebuild();
    expect(model_.ItemCount() == 1, "deleting the selected actor leaves one row");
    expect(CanStep(true), "the Outliner menu can undo the delete");
    Step(true);
    FlushRebuild();
    const uint32 restored = model_.FindByActor(child);
    expect(model_.ItemCount() == 2 && restored != OutlinerNoItem &&
               model_.Item(restored).parent == model_.FindByActor(parent),
           "undo brings the deleted child back under its parent");

    // 배치(36장 36.4절 — PA3b): 배치 메뉴 길로 PointLight를 놓으면 열린 레벨에 행이 생기고 그 행이
    // 골라진다(밖에서 바뀐 선택 — 보이기 일까지 한다). Undo로 행이 사라진다.
    expect(PlacementMenus::CanPlace(menuContext_), "placing is enabled with an open level");
    auto placedType = menuContext_.types != nullptr
                          ? menuContext_.types->AcquireByToolName(Span<const char>(
                                SelfTestPlacedType.Data(), SelfTestPlacedType.ByteCount()))
                          : Result<TypeLease>::Failure(ErrorCode::NotReady);
    if (expect(static_cast<bool>(placedType),
               "the Outliner menu context finds the PointLight type")) {
        const CommandResult placed =
            PlacementMenus::PlaceActor(allocator_, menuContext_, placedType.Value().Schema().id);
        WarnOutlinerCommand(placed, "place the self-test light");
        FlushRebuild();
        const uint64 placedKey = placed.IsSuccess() ? keyOf(placed.created) : 0;
        expect(placed.IsSuccess() && model_.ItemCount() == 3 && placedKey != 0 &&
                   listed(placed.created) && tree_->IsSelected(placedKey) &&
                   !revealSelectionPending_,
               "placing a PointLight lists and selects its row in the open level");
        Step(true);
        FlushRebuild();
        expect(model_.ItemCount() == 2 && model_.FindByActor(placed.created) == OutlinerNoItem,
               "undo removes the placed actor");
    }

    // 저장 → 깨끗, 닫고 다시 열기 → 같은 label·부착.
    expect(session_.Save(&failure).IsOk() && !session_.IsDirty(), "the self-test level saves");
    expect(session_.Close().IsOk() && session_.Open(level, &failure).IsOk(),
           "the self-test level reopens");
    FlushRebuild();
    uint32 reopenedParent = OutlinerNoItem;
    for (uint32 i = 0; i < model_.ItemCount(); ++i) {
        if (model_.Item(i).label.View() == SelfTestRenamedLabel) {
            reopenedParent = i;
        }
    }

    bool reattached = false;
    for (uint32 i = 0; i < model_.ItemCount(); ++i) {
        reattached = reattached ||
                     (reopenedParent != OutlinerNoItem && model_.Item(i).parent == reopenedParent);
    }

    expect(model_.ItemCount() == 2 && reopenedParent != OutlinerNoItem && reattached,
           "the reopened level keeps the label and the attachment");

    // 레벨을 닫는다(셸 self-test가 레벨 없는 상태를 본다).
    expect(session_.Close().IsOk(), "the self-test level closes");
    FlushRebuild();
    expect(model_.ItemCount() == 0 && empty_->GetVisibility() != ui::Visibility::Collapsed,
           "the Outliner returns to no level");
    return passed;
}

} // namespace rocks::editor

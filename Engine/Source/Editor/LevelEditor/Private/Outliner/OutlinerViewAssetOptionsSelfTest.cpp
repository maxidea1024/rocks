#include "OutlinerView.h"

#include "../LevelEditorLog.h"
#include "OutlinerViewWarnings.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/CommandMenuItems.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <LevelEditor/LevelEditorIds.h>
#include <Object/SoftObjectRef.h>
#include <Object/RuntimeTypeOps.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiCore/FocusCause.h>
#include <UiCore/KeyChord.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuHeading.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Menus/MenuSeparator.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextLabel.h>
#include <World/Actor.generated.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/PointLight.generated.h>
#include <World/World.h>

// Asset Options self-check다(Docs/Design/RocksStrata 36.4절 PA4c — 셸
// self-test의 Outliner 레벨 흐름에서): 참조가 없는 Actor에는 묶음이 없고, 엔진 머티리얼과 색인에
// 없는 id를 참조하는 PointLight에는 첫 묶음 "Asset Options"에 Browse to Asset(s)·"Edit
// M_DefaultSurface"가 있다. 행을 눌러 주 브라우저 선택·에셋 창 열림을 보고, 참조를 둘로 늘려 Edit
// Multiple Assets와 Ctrl+E 확인 대화상자(No — 열지 않음)를 본다. 끝나면 놓은 Actor를 되돌린다.
namespace rocks::editor {

namespace {

constexpr StringView AssetOptionsSelfTestHeading = "Asset Options";
// 배치 하위 메뉴다(묶음의 끝).
constexpr StringView AssetOptionsSelfTestPlace = "Place Actor";
constexpr StringView AssetOptionsSelfTestBrowse = "Browse to Asset(s)";
constexpr StringView AssetOptionsSelfTestEditOne = "Edit M_DefaultSurface";
constexpr StringView AssetOptionsSelfTestEditMany = "Edit Multiple Assets";
// 참조할 엔진 머티리얼이다(셸 에셋 창 검사와 같은 에셋 — 색인에 늘 있다).
constexpr StringView AssetOptionsSelfTestMaterialPath = "/Engine/Materials/M_DefaultSurface";
// 색인에 없는 참조다(세지 않는다).
constexpr AssetId AssetOptionsSelfTestMissing{Guid{0x5E1F7E57A55E7000ull, 0x00000000000000A4ull}};
// 메뉴 열림 캡처 파일 이름이다.
constexpr StringView AssetOptionsSelfTestCapture = "OutlinerAssetOptions.ppm";
// 확인 대화상자의 Yes·No 단추 번호다(MessageDialog YesNo — [Yes, No]).
constexpr usize AssetOptionsSelfTestYesButton = 0;
constexpr usize AssetOptionsSelfTestNoButton = 1;
// 끝에서 되돌릴 기록 상한이다(배치·값 쓰기·선택 단계 — 끝없이 돌지 않게).
constexpr usize AssetOptionsSelfTestMaxUndo = 32;

// 메뉴 안의 보이는 항목 하나다(행·머리·구분선 가운데 하나).
struct AssetOptionsSelfTestItem {
    ui::MenuRow* row = nullptr;
    ui::MenuHeading* heading = nullptr;
    bool separator = false;
};

// root 아래 메뉴 항목을 그린 차례로 모은다(행 안으로는 들어가지 않는다).
bool CollectAssetOptionsSelfTestItems(ui::Element* root,
                                      Array<AssetOptionsSelfTestItem>& out) noexcept {
    if (root == nullptr) {
        return true;
    }

    if (auto* row = ui::ElementCast<ui::MenuRow>(root); row != nullptr) {
        return static_cast<bool>(out.TryPushBack({.row = row}));
    }

    if (auto* heading = ui::ElementCast<ui::MenuHeading>(root); heading != nullptr) {
        return static_cast<bool>(out.TryPushBack({.heading = heading}));
    }

    if (ui::ElementCast<ui::MenuSeparator>(root) != nullptr) {
        return static_cast<bool>(out.TryPushBack({.separator = true}));
    }

    for (usize i = 0; i < root->ChildCount(); ++i) {
        if (!CollectAssetOptionsSelfTestItems(root->ChildAt(i), out)) {
            return false;
        }
    }

    return true;
}

// root 아래 첫 글자 레이블의 글이다(머리 글 — 없으면 빈 글).
StringView AssetOptionsSelfTestFirstText(ui::Element* root) noexcept {
    if (root == nullptr) {
        return {};
    }

    if (auto* label = ui::ElementCast<ui::TextLabel>(root); label != nullptr) {
        return label->GetText();
    }

    for (usize i = 0; i < root->ChildCount(); ++i) {
        if (const StringView text = AssetOptionsSelfTestFirstText(root->ChildAt(i));
            !text.IsEmpty()) {
            return text;
        }
    }

    return {};
}

// "Outliner" 묶음 바로 뒤가 "Asset Options" 머리이고 그 뒤가 rows 차례 행과 Place Actor, 그 뒤가
// 구분선(다음 묶음)인지다.
bool AssetOptionsSelfTestSectionIs(Span<const AssetOptionsSelfTestItem> items,
                                   Span<const StringView> rows) noexcept {
    // 둘째 묶음이라 첫 구분선 다음이 머리다.
    usize at = 0;
    while (at < items.Size() && !items[at].separator) {
        ++at;
    }

    ++at;
    if (items.Size() < at + rows.Size() + 3 || items[at].heading == nullptr ||
        !EqualsIgnoringAsciiCase(AssetOptionsSelfTestFirstText(items[at].heading),
                                 AssetOptionsSelfTestHeading)) {
        return false;
    }

    for (usize i = 0; i < rows.Size(); ++i) {
        const AssetOptionsSelfTestItem& item = items[at + 1 + i];
        if (item.row == nullptr || item.row->LabelText() != rows[i]) {
            return false;
        }
    }

    const AssetOptionsSelfTestItem& place = items[at + 1 + rows.Size()];
    return place.row != nullptr && place.row->LabelText() == AssetOptionsSelfTestPlace &&
           items[at + 2 + rows.Size()].separator;
}

ui::MenuRow* FindAssetOptionsSelfTestRow(Span<const AssetOptionsSelfTestItem> items,
                                         StringView label) noexcept {
    for (const AssetOptionsSelfTestItem& item : items) {
        if (item.row != nullptr && item.row->LabelText() == label) {
            return item.row;
        }
    }

    return nullptr;
}

// 보인 메뉴 항목을 Info로 남긴다(구조 검사 실패 — 조용한 실패 금지).
void LogAssetOptionsSelfTestItems(Span<const AssetOptionsSelfTestItem> items) noexcept {
    for (const AssetOptionsSelfTestItem& item : items) {
        const StringView text = item.row != nullptr ? item.row->LabelText()
                                : item.separator    ? StringView("|")
                                                    : AssetOptionsSelfTestFirstText(item.heading);
        Log::Info(LogLevelEditor, "Outliner menu item '{Text}' (row {Row}, heading {Heading})",
                  text, item.row != nullptr, item.heading != nullptr);
    }
}

} // namespace

bool OutlinerView::CheckAssetOptions(ObjectHandle child,
                                     const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogLevelEditor, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };
    WorldDocument* document = session_.Document();
    World* world = session_.GetWorld();
    if (!expect(document != nullptr && world != nullptr && contextMenu_ && levelCommands_ &&
                    menuContext_.assets != nullptr && menuContext_.browsing != nullptr &&
                    menuContext_.kinds != nullptr,
                "the Asset Options check has an open level, a context menu, the level commands "
                "and the asset services")) {
        return false;
    }

    const AssetIndex& index = menuContext_.assets->Service().Index();
    auto materialPath = ParseLogicalPath(allocator_, AssetOptionsSelfTestMaterialPath);
    AssetId materialId{};
    if (materialPath) {
        if (auto found = index.FindByPath(materialPath.Value()); found) {
            materialId = found.Value()->id;
        }
    }

    const AssetId levelId = session_.LevelId();
    if (!expect(!materialId.IsNull() && index.FindById(levelId).IsOk() &&
                    !index.FindById(AssetOptionsSelfTestMissing).IsOk(),
                "the engine material and the self-test level are indexed")) {
        return false;
    }

    const usize undoBefore = document->History().UndoCount();
    const auto header = [this, document]() noexcept {
        return CommandHeader{.requestId = ++requestId_,
                             .document = document->Id(),
                             .expectedRevision = document->Revision()};
    };
    const auto select = [this](ObjectHandle actor) noexcept {
        const ObjectHandle only[] = {actor};
        WarnOutlinerCommand(OutlinerActions::Select(Target(), only), "select a self-test actor");
        FlushRebuild();
    };
    Array<AssetOptionsSelfTestItem> items(allocator_);
    const auto closeMenu = [this]() noexcept {
        if (contextMenu_->IsOpen()) {
            contextMenu_->Close();
        }
    };
    const auto openMenu = [&]() noexcept {
        items.Clear();
        closeMenu();
        return contextMenu_->OpenAt(Vec2{}, 0, ui::FocusCause::Pointer).IsOk() &&
               CollectAssetOptionsSelfTestItems(contextMenu_->MenuContent(), items);
    };
    // 행의 단축키 칸이 명령의 지금 바인딩 Text인지다(Docs/Design/Localization 8.5절 LZ3k3b).
    const auto shortcutIs = [this](const ui::MenuRow* row, Guid id) noexcept {
        auto expected = ui::KeyChordText(CommandShortcut(*levelCommands_, id));
        return row != nullptr && expected && !expected.Value().IsEmpty() &&
               row->KeybindingText().IsIdentical(expected.Value());
    };

    // 참조가 없는 Actor의 묶음에는 배치만 있다.
    select(child);
    expect(openMenu() && !items.IsEmpty() && AssetOptionsSelfTestSectionIs(items.View(), {}),
           "the menu of an actor without asset references has only Place Actor in Asset Options");
    closeMenu();

    // PointLight를 놓고 루트의 Soft 참조 둘을 엔진 머티리얼·색인에 없는 id로 쓴다.
    SpawnParams params;
    params.level = session_.Level();
    const CommandResult spawned =
        session_.StructureCommands().SpawnActor(header(), ObjectTypeIdOf<PointLight>(), params);
    WarnOutlinerCommand(spawned, "spawn the Asset Options self-test light");
    const ObjectHandle light =
        spawned.status == CommandStatus::Success ? spawned.created : ObjectHandle{};
    ObjectHandle root{};
    if (!light.IsNull()) {
        (void)world->With<Actor>(light,
                                 [&root](Actor& actor) noexcept { root = actor.RootComponent(); });
    }

    // 참조는 Component setter로 직접 쓴다(편집 기록을 배치 하나로 둔다 — 되돌리기는 배치 취소가
    // 광원째 지운다).
    const auto setReference = [&](bool lightFunction, AssetId asset) noexcept {
        SoftObjectRef<Object> reference(allocator_);
        if (root.IsNull() || !reference.TryAssign(asset, StringView())) {
            return false;
        }

        auto set = world->With<LightComponent>(root, [&](LightComponent& value) noexcept {
            return lightFunction ? value.SetLightFunctionMaterial(reference)
                                 : value.SetIesTexture(reference);
        });
        if (!set) {
            Log::Warning(LogLevelEditor,
                         "The Outliner could not set a self-test light reference ({Error})",
                         ErrorCodeName(set.Error()));
            return false;
        }

        return true;
    };
    expect(!root.IsNull() && setReference(true, materialId) &&
               setReference(false, AssetOptionsSelfTestMissing),
           "the self-test light references the engine material and a missing asset");
    FlushRebuild();
    select(light);

    // 첫 묶음 "Asset Options": Browse to Asset(s)·Edit M_DefaultSurface(색인에 없는 참조는 세지
    // 않는다), 단축키 칸은 지금 바인딩이다.
    const StringView oneRows[] = {AssetOptionsSelfTestBrowse, AssetOptionsSelfTestEditOne};
    if (!expect(openMenu() && AssetOptionsSelfTestSectionIs(items.View(), oneRows),
                "Asset Options follows the folder section with Browse to Asset(s) and Edit "
                "M_DefaultSurface")) {
        LogAssetOptionsSelfTestItems(items.View());
    }

    ui::MenuRow* browseRow = FindAssetOptionsSelfTestRow(items.View(), AssetOptionsSelfTestBrowse);
    ui::MenuRow* editRow = FindAssetOptionsSelfTestRow(items.View(), AssetOptionsSelfTestEditOne);
    expect(browseRow != nullptr && browseRow->IsEnabled() && editRow != nullptr &&
               editRow->IsEnabled() && shortcutIs(browseRow, LevelEditorBrowseToAssetCommand) &&
               shortcutIs(editRow, LevelEditorEditAssetCommand),
           "Browse to Asset(s) and Edit are enabled and show Ctrl+B and Ctrl+E");
    if (context.capture.IsBound()) {
        expect(context.capture.Execute(AssetOptionsSelfTestCapture),
               "the Asset Options menu is captured");
    }

    // Browse 행: 주 브라우저 선택이 그 머티리얼 하나다.
    if (browseRow != nullptr) {
        browseRow->Invoke();
    }

    closeMenu();
    Array<AssetId> browsed(allocator_);
    expect(browseRow != nullptr && menuContext_.browsing->SelectedAssets(browsed).IsOk() &&
               browsed.Size() == 1 && browsed[0] == materialId,
           "the Browse to Asset(s) row selects the referenced material in the Asset Browser");

    // Edit 행: 그 머티리얼 편집 창이 열린다(검사가 닫는다).
    if (context.assetEditorOpen.IsBound() && context.closeAssetEditor.IsBound()) {
        editRow = openMenu()
                      ? FindAssetOptionsSelfTestRow(items.View(), AssetOptionsSelfTestEditOne)
                      : nullptr;
        if (editRow != nullptr) {
            editRow->Invoke();
        }

        closeMenu();
        const bool opened = editRow != nullptr && context.assetEditorOpen.Execute(materialId);
        expect(opened, "the Edit row opens the referenced material");
        expect(!opened || context.closeAssetEditor.Execute(materialId),
               "the opened material window closes again");
    } else {
        Log::Info(LogLevelEditor,
                  "The Edit row is not invoked without the shell asset window functions");
    }

    // 참조 둘: Edit Multiple Assets(Ctrl+Shift+E), Ctrl+E는 먼저 묻고 No면 열지 않는다.
    expect(setReference(false, levelId), "the self-test light references the self-test level too");
    FlushRebuild();
    const StringView manyRows[] = {AssetOptionsSelfTestBrowse, AssetOptionsSelfTestEditMany};
    if (!expect(openMenu() && AssetOptionsSelfTestSectionIs(items.View(), manyRows),
                "two references show Edit Multiple Assets")) {
        LogAssetOptionsSelfTestItems(items.View());
    }

    expect(shortcutIs(FindAssetOptionsSelfTestRow(items.View(), AssetOptionsSelfTestEditMany),
                      LevelEditorEditAssetsCommand),
           "Edit Multiple Assets shows Ctrl+Shift+E");
    closeMenu();
    // 명령 단축키를 Outliner에 보낸다(바인딩은 지금 명령 목록 값).
    const auto pressCommand = [this](Guid id) noexcept {
        const ui::KeyChord chord = CommandShortcut(*levelCommands_, id);
        const ui::KeyEvent key{.input = input::InputEvent::KeyDown(chord.key), .chord = chord};
        return OnKeyEvent(key).IsHandled();
    };
    const bool asked = pressCommand(LevelEditorEditAssetCommand) && actorMenu_.EditConfirm() &&
                       actorMenu_.EditConfirm()->IsOpen();
    expect(asked, "Ctrl+E with two references asks before opening them");
    if (asked) {
        const SharedPtr<ui::MessageDialog> dialog = actorMenu_.EditConfirm();
        expect(dialog->PressButton(AssetOptionsSelfTestNoButton).IsOk() &&
                   !actorMenu_.EditConfirm() &&
                   (!context.assetEditorOpen.IsBound() ||
                    !context.assetEditorOpen.Execute(materialId)) &&
                   session_.LevelId() == levelId,
               "answering No opens nothing");
    }

    actorMenu_.CloseEditConfirm();
    // Yes는 대답 때 다시 모은 참조를 연다: 물은 동안 둘째 참조를 색인에 없는 id로 되돌리면 그
    // 머티리얼만 열린다(레벨 에셋을 열면 편집 중인 레벨이 바뀌므로 검사는 레벨을 열지 않는다).
    if (context.assetEditorOpen.IsBound() && context.closeAssetEditor.IsBound()) {
        const bool askedAgain = pressCommand(LevelEditorEditAssetCommand) &&
                                actorMenu_.EditConfirm() && actorMenu_.EditConfirm()->IsOpen();
        expect(askedAgain, "Ctrl+E asks again with two references");
        expect(setReference(false, AssetOptionsSelfTestMissing),
               "the self-test light drops the level reference while asking");
        if (askedAgain) {
            const SharedPtr<ui::MessageDialog> dialog = actorMenu_.EditConfirm();
            const bool opened = dialog->PressButton(AssetOptionsSelfTestYesButton).IsOk() &&
                                !actorMenu_.EditConfirm() &&
                                context.assetEditorOpen.Execute(materialId) &&
                                session_.LevelId() == levelId;
            expect(opened, "answering Yes opens the references collected at the answer");
            expect(!opened || context.closeAssetEditor.Execute(materialId),
                   "the material window opened by Yes closes again");
        }

        actorMenu_.CloseEditConfirm();
        // Ctrl+Shift+E는 묻지 않고 연다(참조 하나 — 레벨은 열지 않는다).
        const bool opened = pressCommand(LevelEditorEditAssetsCommand) &&
                            !actorMenu_.EditConfirm() &&
                            context.assetEditorOpen.Execute(materialId);
        expect(opened, "Ctrl+Shift+E opens the referenced material without asking");
        expect(!opened || context.closeAssetEditor.Execute(materialId),
               "the material window opened by Ctrl+Shift+E closes again");
    } else {
        Log::Info(LogLevelEditor, "The Yes and Ctrl+Shift+E checks are skipped without the shell "
                                  "asset window functions");
    }

    // Ctrl+B: 주 브라우저를 다른 에셋(레벨)으로 옮겨 둔 뒤 누르면 그 머티리얼로 찾아간다.
    const AssetId levelOnly[] = {levelId};
    browsed.Clear();
    expect(menuContext_.browsing->ShowAssets(levelOnly).IsOk() &&
               pressCommand(LevelEditorBrowseToAssetCommand) &&
               menuContext_.browsing->SelectedAssets(browsed).IsOk() && browsed.Size() == 1 &&
               browsed[0] == materialId,
           "Ctrl+B browses to the referenced material");
    // 배치·선택 기록을 모두 되돌린다(처음의 선택으로 — 참조 값은 setter로 써서 기록이 없고 배치
    // 취소가 광원째 지운다).
    for (usize step = 0; step < AssetOptionsSelfTestMaxUndo &&
                         document->History().UndoCount() > undoBefore && CanStep(true);
         ++step) {
        Step(true);
    }

    FlushRebuild();
    expect(document->History().UndoCount() == undoBefore && document->Selection().Count() == 1 &&
               document->Selection().Contains(child),
           "undo removes the self-test light and restores the selection");
    return passed;
}

} // namespace rocks::editor

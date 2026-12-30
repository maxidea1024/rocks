#include "WorldSettingsPanel.h"

#include "InspectorLog.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <Inspector/InspectorView.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

// World Settings 패널 self-test다(Docs/Design/RocksStrata 41.3절 5): 주 툴바 Settings 메뉴 첫
// 항목이 World Settings이고, 레벨이 없으면 빈 안내, self-test 프로젝트면 레벨을 만들어 열어 보기가
// 유효 WorldSettings 하나(이름 줄 없음·값 열 0.5)를 보이고, Director Override 행을 바꾸면
// Transaction 하나이고 캡처(WorldSettings.ppm) 뒤 Undo가 되돌리는지 보고 레벨을 닫는다.
namespace rocks::editor {

namespace {

// 만들 레벨 경로다(차 있으면 복제 이름 규칙의 첫 빈 경로).
constexpr StringView WorldSettingsSelfTestLevelPath = "/Game/Maps/WorldSettingsSelfTest";
// 바꿀 행이다(WorldSettings Director 범주 directorOverride — Edit ClassRef<Actor>).
constexpr StringView WorldSettingsDirectorRow = "WorldSettings/Director/directorOverride";
constexpr StringView WorldSettingsDirectorEditTitle = "Edit Director Override";
// Settings 메뉴 항목 이름이다(모듈 등록과 같다 — UE FLevelEditorCommands::WorldProperties).
constexpr StringView WorldSettingsMenuEntry = "WorldProperties";
// 캡처 파일 이름이다.
constexpr StringView WorldSettingsCaptureFileName = "WorldSettings.ppm";

// 메뉴 menu의 section 묶음 첫 항목 이름이 entry인지다(목록을 못 얻으면 거짓).
bool IsFirstMenuEntry(Allocator& allocator, MenuRegistry& menus, StringView menu,
                      StringView section, StringView entry) noexcept {
    Array<MenuOutlineItem> outline(allocator);
    if (!menus.Outline(menu, outline)) {
        return false;
    }

    bool inSection = false;
    for (const MenuOutlineItem& item : outline) {
        if (item.kind == MenuOutlineKind::Section) {
            inSection = item.name == section;
        } else if (inSection) {
            return item.name == entry;
        }
    }

    return false;
}

// element를 담은 도킹 영역이다(없으면 null).
const ui::DockManager* WorldSettingsDockArea(const ui::Element& element) noexcept {
    for (const ui::Element* at = element.Parent(); at != nullptr; at = at->Parent()) {
        if (const auto* area = ui::ElementCast<ui::DockManager>(at); area != nullptr) {
            return area;
        }
    }

    return nullptr;
}

// 두 탭이 같은 묶음인지다(열린 탭 머리 감싼 요소의 부모 — 묶음의 탭 줄 — 가 같다).
bool WorldSettingsSharesStack(const ui::DockManager& area, StringView first,
                              StringView second) noexcept {
    const ui::Element* left = area.TabHeader(first);
    const ui::Element* right = area.TabHeader(second);
    return left != nullptr && right != nullptr && left->Parent() != nullptr &&
           left->Parent() == right->Parent();
}

} // namespace

bool WorldSettingsPanel::SelfCheck(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogInspector, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };
    if (!expect(initialized_ && view_, "the World Settings panel is built")) {
        return false;
    }

    expect(menus_ != nullptr &&
               IsFirstMenuEntry(allocator_, *menus_, ShellToolBarSettingsMenuName,
                                ShellToolBarSettingsMenuSection, WorldSettingsMenuEntry),
           "the World Settings entry is first in the main tool bar Settings menu");
    // 기본 자리는 Inspector와 같은 묶음의 탭이다(41.3절 3 — UE Details 묶음의 닫힌 탭).
    const ui::DockManager* area = WorldSettingsDockArea(*this);
    expect(area != nullptr &&
               WorldSettingsSharesStack(*area, InspectorDefaultViewId, WorldSettingsViewId),
           "the World Settings panel opens in the Inspector tab stack");
    expect(view_->NameArea() == nullptr, "the World Settings view has no name area");
    expect(view_->Grid() != nullptr &&
               view_->Grid()->Columns().ValueRatio() == WorldSettingsValueColumnRatio,
           "the World Settings view splits its columns evenly");
    FlushPending();
    expect(session_.IsOpen() || (!view_->IsShowingGrid() && view_->TargetCount() == 0),
           "the World Settings panel shows its empty text without a level");

    // 레벨 흐름은 콘텐츠를 만드므로 self-test 프로젝트에서만 한다(23장 STD58과 같다).
    if (context.scratchProject && !session_.IsOpen()) {
        passed = CheckEdit(context) && passed;
    } else {
        Log::Info(LogInspector, "The World Settings level checks are skipped");
    }

    return passed;
}

bool WorldSettingsPanel::CheckEdit(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogInspector, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };
    if (!expect(assets_.assets != nullptr, "the World Settings level flow has an asset session")) {
        return false;
    }

    AssetOperationReport report(allocator_);
    AssetDiagnostic failure;
    if (!expect(assets_.assets->CreateLevel(WorldSettingsSelfTestLevelPath, report).IsOk(),
                "the World Settings self-test level is created") ||
        !expect(session_.Open(report.id, &failure).IsOk() && session_.Document() != nullptr &&
                    session_.GetWorld() != nullptr,
                "the World Settings self-test level opens")) {
        return false;
    }

    FlushPending();
    const ObjectHandle settings = session_.GetWorld()->WorldSettingsActor();
    expect(!settings.IsNull() && target_ == settings && view_->TargetCount() == 1 &&
               view_->IsShowingGrid(),
           "the World Settings panel shows the effective WorldSettings of the level");
    FieldHandle director = view_->FindField(WorldSettingsDirectorRow);
    FieldValue value(allocator_);
    const bool readable =
        expect(director.IsValid() && director.IsEditable(),
               "the World Settings panel shows the editable Director Override row") &&
        expect(director.Read(value).IsOk() && value.guid == TypeId{},
               "the Director Override row reads the empty level value");
    if (readable) {
        value.guid = ObjectTypeIdOf<Actor>();
        auto set = director.Set(value);
        TransactionHistory& history = session_.Document()->History();
        expect(set.IsOk() && set.Value().IsSuccess(), "the Director Override row writes the value");
        expect(history.NextUndoTitle() == WorldSettingsDirectorEditTitle,
               "the World Settings edit is one transaction titled Edit Director Override");
        if (context.capture.IsBound()) {
            expect(context.capture.Execute(WorldSettingsCaptureFileName),
                   "the World Settings panel is captured");
        }

        const WorldDocument& document = *session_.Document();
        expect(session_.Commands()
                       .Undo(CommandHeader{.requestId = ++requestId_,
                                           .document = document.Id(),
                                           .expectedRevision = document.Revision()})
                       .status == CommandStatus::Success,
               "the World Settings edit is undone");
        view_->FlushPending();
        FieldValue restored(allocator_);
        expect(director.Read(restored).IsOk() && restored.guid == TypeId{},
               "the undo restores the Director Override value");
    }

    expect(session_.Close(true).IsOk(), "the World Settings self-test level closes");
    expect(!view_->IsShowingGrid() && view_->TargetCount() == 0 && target_.IsNull(),
           "the World Settings panel shows its empty text after the level closes");
    return passed;
}

} // namespace rocks::editor

#include "LanguageOptionCells.h"
#include "SettingsEditorLog.h"
#include "SettingsPanel.h"
#include "SettingsSession.h"
#include "SettingsTarget.h"
#include "SettingsView.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/Json.h>
#include <EditorFramework/Menus/MenuOutlineItem.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <Inspector/FieldHandle.h>
#include <Inspector/InspectorView.h>
#include <Localization/TextContext.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiFramework/Controls/Button.h>

// 설정 패널 self-test다(Docs/Design/RocksStrata 31장 세부 15). 셸이 패널을 열어 부르고 닫는다.
// Edit › Configuration에 패널 항목이 있는지, Project Settings Physics 절·Editor Preferences
// Inspector·Region & Language 절 행 값이(Loading & Saving 절은 Load on Startup 행이 서는지) config
// 값과 같은지, 쓸 층이 없으면 읽기 전용으로 보이는지 본다. 미리보기 게임 언어 행은 후보 콤보이고 첫
// 후보가 원문 언어다(Docs/Design/Localization 8.4절 LZ5e4). 패널·절마다 캡처를 남긴다.
namespace rocks::editor {

namespace {

// Project Settings에서 볼 절·행이다(Physics 기본 중력 — 대리 객체의 FlattenStruct 멤버는 자기
// 범주에 선다).
constexpr StringView SelfTestPhysicsBranch = "Engine";
constexpr StringView SelfTestPhysicsSection = "Physics";
constexpr StringView SelfTestGravityField = "defaultGravityZ";
constexpr StringView SelfTestGravityRow = "SettingsSectionObject/Constants/value/defaultGravityZ";
// Editor Preferences 절의 branch다.
constexpr StringView SelfTestEditorBranch = "Editor";
// Editor Preferences에서 볼 절·행이다(Inspector 배율 잠금 — UserConfig bool).
constexpr StringView SelfTestInspectorSection = "Inspector";
constexpr StringView SelfTestScaleRatioField = "preserveScaleRatio";
// Editor Preferences에서 볼 시작 프로젝트 행이다(사용자 정의 행 — 43장 STD262).
constexpr StringView SelfTestLoadingSection = "LoadingSaving";
constexpr StringView SelfTestLoadOnStartupRow = "SettingsSectionObject/Startup/LoadOnStartup";
constexpr StringView SelfTestScaleRatioRow =
    "SettingsSectionObject/Transform/value/preserveScaleRatio";
// Editor Preferences에서 볼 언어 절·행이다(UserConfig String, 후보 함수 — LZ5e4·LZ5e5a4).
constexpr StringView SelfTestRegionSection = "RegionAndLanguage";
constexpr StringView SelfTestPreviewLanguageField = "previewGameLanguage";
constexpr StringView SelfTestPreviewLanguageRow =
    "SettingsSectionObject/Internationalization/value/previewGameLanguage";
constexpr StringView SelfTestEditorLanguageField = "editorLanguage";
constexpr StringView SelfTestEditorFormatRow =
    "SettingsSectionObject/Internationalization/value/editorFormatCulture";
// en UI에서 원문 언어 후보의 글자다(LZ5e5b4).
constexpr StringView SelfTestSourceLanguageName = "English";
// en UI에서 빈 값 항목의 글자다(LZ5e5c — Inspector.Combo.None).
constexpr StringView SelfTestEmptyOptionName = "None";
constexpr StringView SelfTestEditorLanguageRow =
    "SettingsSectionObject/Internationalization/value/editorLanguage";
// 캡처 파일 이름이다.
constexpr StringView ProjectSettingsCaptureFileName = "ProjectSettings.ppm";
constexpr StringView EditorPreferencesCaptureFileName = "EditorPreferences.ppm";
constexpr StringView LoadingSavingCaptureFileName = "LoadingSaving.ppm";
constexpr StringView RegionAndLanguageCaptureFileName = "RegionAndLanguage.ppm";

// 카탈로그에서 branch.section 절의 형식이다(없으면 빈 TypeId).
TypeId FindSelfTestSection(const SettingsCatalog& catalog, StringView branch,
                           StringView section) noexcept {
    for (const SettingsCatalogSection& entry : catalog.Sections()) {
        if (entry.branch == branch && entry.section == section) {
            return entry.type;
        }
    }

    return TypeId{};
}

// menu의 section 묶음에 id 항목이 있는지다(Edit › Configuration·주 툴바 Settings 메뉴 — 목록을
// 못 얻으면 거짓).
bool HasMenuEntry(Allocator& allocator, MenuRegistry& menus, StringView menu, StringView section,
                  StringView id) noexcept {
    Array<MenuOutlineItem> outline(allocator);
    if (!menus.Outline(menu, outline)) {
        return false;
    }

    bool inSection = false;
    for (const MenuOutlineItem& item : outline) {
        if (item.kind == MenuOutlineKind::Section) {
            inSection = item.name == section;
        } else if (inSection && item.name == id) {
            return true;
        }
    }

    return false;
}

// menu의 마지막 묶음이 section이고 머리글이 있는지다(셸이 Configuration을 Last로 선언한다 — 이
// 모듈이 셸보다 먼저 항목을 더해도 셸의 자리·머리글이 선다, 25.5절 1).
bool LastSectionHasHeading(Allocator& allocator, MenuRegistry& menus, StringView menu,
                           StringView section) noexcept {
    Array<MenuOutlineItem> outline(allocator);
    if (!menus.Outline(menu, outline)) {
        return false;
    }

    const MenuOutlineItem* last = nullptr;
    for (const MenuOutlineItem& item : outline) {
        if (item.kind == MenuOutlineKind::Section) {
            last = &item;
        }
    }

    return last != nullptr && last->name == section && last->heading != nullptr &&
           !last->heading->IsEmpty();
}

// element 아래(자신 포함)의 첫 검색 콤보다(없으면 null).
const ui::SearchableComboBox* FindCombo(const ui::Element& element) noexcept {
    if (const auto* combo = ui::ElementCast<ui::SearchableComboBox>(&element); combo != nullptr) {
        return combo;
    }

    for (usize index = 0; index < element.ChildCount(); ++index) {
        if (const ui::Element* child = element.ChildAt(index); child != nullptr) {
            if (const ui::SearchableComboBox* found = FindCombo(*child); found != nullptr) {
                return found;
            }
        }
    }

    return nullptr;
}

// 실패한 검사를 Error로 남기는 기록이다.
struct SelfCheckLog {
    bool passed = true;

    bool Expect(bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogSettingsEditor, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    }
};

// Region & Language 절의 언어 후보 행 하나와 그 검사 이름이다(LZ5e4·LZ5e5a4).
struct LanguageRowCheck {
    StringView row;
    // 후보가 원문 언어로 시작해야 하면 그 검사 이름이다(빈 값이면 보지 않는다 — 서식 언어 후보는
    // 태그 순이다).
    StringView optionsCheck;
    StringView comboCheck;
    StringView labelCheck;
    // 맨 앞에 빈 값 "None" 항목이 있어야 하는지다(LZ5e5c — 미리보기 게임 언어만).
    bool offersEmpty;
    StringView emptyCheck;
};

constexpr LanguageRowCheck SelfTestLanguageRows[] = {
    {.row = SelfTestEditorLanguageRow,
     .optionsCheck = "the editor language options start with the source language",
     .comboCheck = "the editor language row is an options combo box with language names",
     .labelCheck = "the source language has a name for the editor language row",
     .offersEmpty = false,
     .emptyCheck = "the editor language row has no None option"},
    {.row = SelfTestEditorFormatRow,
     .optionsCheck = "",
     .comboCheck = "the editor region format row is an options combo box with language names",
     .labelCheck = "the source language has a name for the editor region format row",
     .offersEmpty = false,
     .emptyCheck = "the editor region format row has no None option"},
    {.row = SelfTestPreviewLanguageRow,
     .optionsCheck = "the preview game language options start with the source language",
     .comboCheck = "the preview game language row is an options combo box with language names",
     .labelCheck = "the source language has a name for the preview game language row",
     .offersEmpty = true,
     .emptyCheck = "the preview game language row starts with the None option"},
};

// 행의 후보가 원문 언어로 시작하는지 본다(완전한 이름의 static 후보 함수가 struct 주인 행에서
// 불린다).
void ExpectSourceFirst(InspectorView& inspector, const LanguageRowCheck& check,
                       Allocator& allocator, SelfCheckLog& log) noexcept {
    const FieldHandle handle = inspector.FindField(check.row);
    Array<String> options(allocator);
    log.Expect(handle.ValueOptions(options).IsOk() && !options.IsEmpty() &&
                   options[0].View() == SourceTextCulture,
               check.optionsCheck);
}

// 그린 행의 값 칸이 원문 언어 항목이 든 후보 콤보이고(지금 값이 후보 밖이면 그 값이 후보 앞에 더
// 있다) 쓸 층이 있을 때만 켜지는지 본다. 항목 글자는 언어 이름이다(LZ5e5b4 — 원문 언어 항목은 지금
// UI 언어로 지은 글자, en UI면 "English"). 미리보기 게임 언어 칸만 맨 앞이 빈 값 항목이다
// (LZ5e5c).
void ExpectOptionsCombo(InspectorView& inspector, const LanguageRowCheck& check, bool editable,
                        Allocator& allocator, SelfCheckLog& log) noexcept {
    const FieldHandle handle = inspector.FindField(check.row);
    const ui::Element* row =
        inspector.Grid() != nullptr ? inspector.Grid()->RowElement(handle.Key()) : nullptr;
    const ui::SearchableComboBox* combo = row != nullptr ? FindCombo(*row) : nullptr;
    String sourceLabel(allocator);
    bool labeled = LanguageOptionLabel(SourceTextCulture, sourceLabel).IsOk();
    // en UI면 글자를 리터럴로도 본다(labeler가 태그를 그대로 내도 통과하지 않게).
    const TextContextProvider* provider = DefaultTextContextProvider();
    const bool englishUi =
        provider == nullptr || provider->Acquire().Culture() == SourceTextCulture;
    if (englishUi) {
        labeled = labeled && sourceLabel.View() == SelfTestSourceLanguageName;
    }

    bool offersSource = false;
    for (usize index = 0; combo != nullptr && index < combo->OptionCount(); ++index) {
        offersSource = offersSource || combo->OptionAt(index) == sourceLabel.View();
    }

    log.Expect(labeled, check.labelCheck);

    log.Expect(combo != nullptr && offersSource && combo->IsEnabled() == editable,
               check.comboCheck);

    // 빈 값 항목(LZ5e5c): en UI면 글자로 본다. 다른 UI 언어는 번역 글자라 Offered 칸의 맨 앞이
    // 원문 언어 항목이 아닌지만 본다(후보 밖 값이 있어도 틀리게 실패하지 않게).
    bool emptyShown = false;
    for (usize index = 0; combo != nullptr && index < combo->OptionCount(); ++index) {
        emptyShown = emptyShown || combo->OptionAt(index) == SelfTestEmptyOptionName;
    }

    const bool emptyFirst = combo != nullptr && combo->OptionCount() > 1 &&
                            combo->OptionAt(0) == SelfTestEmptyOptionName;
    const bool sourceNotFirst =
        combo != nullptr && combo->OptionCount() > 1 && combo->OptionAt(0) != sourceLabel.View();
    if (englishUi) {
        log.Expect(check.offersEmpty ? emptyFirst : !emptyShown, check.emptyCheck);
    } else if (check.offersEmpty) {
        log.Expect(sourceNotFirst, check.emptyCheck);
    }
}

} // namespace

bool SettingsPanel::SelfCheck(const PanelSelfCheckContext& context, MenuRegistry& menus) noexcept {
    SelfCheckLog log;
    log.Expect(
        HasMenuEntry(allocator_, menus, ShellEditMenuName, ShellEditConfigurationSection, panelId_),
        "the Edit menu Configuration section has the settings panel entry");
    log.Expect(
        LastSectionHasHeading(allocator_, menus, ShellEditMenuName, ShellEditConfigurationSection),
        "the Edit menu Configuration section is last and has its heading");
    log.Expect(HasMenuEntry(allocator_, menus, ShellToolBarSettingsMenuName,
                            ShellToolBarSettingsMenuSection, panelId_),
               "the main tool bar Settings menu has the settings panel entry");
    if (!log.Expect(initialized_ && session_ != nullptr && view_,
                    "the settings panel holds the settings session and its view")) {
        return false;
    }

    const bool checked = container_ == SettingsContainer::ProjectSettings
                             ? CheckProjectSettings(context)
                             : CheckEditorPreferences(context);
    return checked && log.passed;
}

bool SettingsPanel::CheckProjectSettings(const PanelSelfCheckContext& context) noexcept {
    SelfCheckLog log;
    const TypeId physics =
        FindSelfTestSection(session_->Catalog(), SelfTestPhysicsBranch, SelfTestPhysicsSection);
    FieldValue shown(allocator_);
    JsonDocument config(allocator_);
    if (CheckShownSection(physics, SelfTestGravityRow, shown, config)) {
        auto configured = config.Root().Find(SelfTestGravityField).TryGetDouble();
        log.Expect(configured && static_cast<float>(configured.Value()) == shown.float32,
                   "the Physics default gravity row shows the config value");
    } else {
        log.passed = false;
    }

    if (context.capture.IsBound()) {
        log.Expect(context.capture.Execute(ProjectSettingsCaptureFileName),
                   "the Project Settings panel is captured");
    }

    return log.passed;
}

bool SettingsPanel::CheckEditorPreferences(const PanelSelfCheckContext& context) noexcept {
    SelfCheckLog log;
    const TypeId inspector =
        FindSelfTestSection(session_->Catalog(), SelfTestEditorBranch, SelfTestInspectorSection);
    FieldValue shown(allocator_);
    JsonDocument config(allocator_);
    if (CheckShownSection(inspector, SelfTestScaleRatioRow, shown, config)) {
        const JsonValue configured = config.Root().Find(SelfTestScaleRatioField);
        log.Expect(configured.IsBool() && configured.GetBool() == shown.boolean,
                   "the Inspector scale ratio row shows the config value");
    } else {
        log.passed = false;
    }

    if (context.capture.IsBound()) {
        log.Expect(context.capture.Execute(EditorPreferencesCaptureFileName),
                   "the Editor Preferences panel is captured");
    }

    // Loading & Saving 절의 Startup 범주에 "Load on Startup" 콤보 행이 선다(43장 STD262).
    const TypeId loading =
        FindSelfTestSection(session_->Catalog(), SelfTestEditorBranch, SelfTestLoadingSection);
    const bool loadingShown = view_->Select(loading).IsOk();
    log.Expect(loadingShown && view_->Inspector()->FindField(SelfTestLoadOnStartupRow).Key() != 0,
               "the Loading & Saving section has the Load on Startup row");
    if (context.capture.IsBound()) {
        log.Expect(context.capture.Execute(LoadingSavingCaptureFileName),
                   "the Loading & Saving section is captured");
    }

    return CheckRegionAndLanguage(context) && log.passed;
}

bool SettingsPanel::CheckRegionAndLanguage(const PanelSelfCheckContext& context) noexcept {
    SelfCheckLog log;
    const TypeId region =
        FindSelfTestSection(session_->Catalog(), SelfTestEditorBranch, SelfTestRegionSection);
    FieldValue shown(allocator_);
    JsonDocument config(allocator_);
    if (!CheckShownSection(region, SelfTestPreviewLanguageRow, shown, config)) {
        return false;
    }

    // 빈 값(원문 언어)은 config에 빈 문자열로 나간다.
    const JsonValue configured = config.Root().Find(SelfTestPreviewLanguageField);
    log.Expect(configured.IsString() && configured.GetString() == shown.string.View(),
               "the preview game language row shows the config value");
    InspectorView* inspector = view_->Inspector();
    FieldValue editorShown(allocator_);
    const JsonValue editorConfigured = config.Root().Find(SelfTestEditorLanguageField);
    log.Expect(inspector->FindField(SelfTestEditorLanguageRow).Read(editorShown).IsOk() &&
                   editorConfigured.IsString() &&
                   editorConfigured.GetString() == editorShown.string.View(),
               "the editor language row shows the config value");

    // 후보는 완전한 이름의 static 함수(EditorCultureOptions·PreviewCultureOptions)이고 첫 항목이
    // 원문 언어다.
    for (const LanguageRowCheck& check : SelfTestLanguageRows) {
        if (!check.optionsCheck.IsEmpty()) {
            ExpectSourceFirst(*inspector, check, allocator_, log);
        }
    }

    // 캡처는 프레임을 그린다 — 행과 값 칸이 생긴다.
    if (context.capture.IsBound() &&
        log.Expect(context.capture.Execute(RegionAndLanguageCaptureFileName),
                   "the Region & Language section is captured")) {
        for (const LanguageRowCheck& check : SelfTestLanguageRows) {
            ExpectOptionsCombo(*inspector, check, view_->IsEditable(), allocator_, log);
        }
    }

    return log.passed;
}

bool SettingsPanel::CheckShownSection(TypeId type, StringView row, FieldValue& shown,
                                      JsonDocument& config) noexcept {
    SelfCheckLog log;
    if (!log.Expect(type != TypeId{} && view_->Select(type).IsOk() && view_->SelectedType() == type,
                    "the settings panel selects its self-test section")) {
        return false;
    }

    InspectorView* inspector = view_->Inspector();
    if (!log.Expect(inspector != nullptr && inspector->IsShowingGrid(),
                    "the settings panel shows the section rows")) {
        return false;
    }

    inspector->FlushPending();
    const FieldHandle handle = inspector->FindField(row);
    const bool read = log.Expect(handle.IsValid() && handle.Read(shown).IsOk(),
                                 "the settings self-test row reads its value") &&
                      log.Expect(session_->ExportConfigValue(type, config).IsOk(),
                                 "the settings section config value is exported");

    // 쓸 수 있는 층이 없으면(사람 없는 실행은 Sealed라 사용자 층이 없고, 설정은 self-test
    // 프로젝트를 열기 전에 시작한다 — STD36) 읽기 전용 안내를 보이고 행·Reset이 꺼진다.
    // 쓰기·Reset 흐름은 EditorTests(SettingsSession_*·SettingsView_*)가 본다.
    const bool writable = session_->Target().CanWrite(container_);
    log.Expect(view_->IsEditable() == writable,
               "the settings section is editable only with a writable layer");
    if (!writable) {
        log.Expect(!view_->Notice().IsEmpty() && view_->SaveLine().IsEmpty() &&
                       view_->ResetButton() != nullptr && !view_->ResetButton()->IsEnabled() &&
                       (!handle.IsValid() || !handle.IsEditable()),
                   "the read-only settings section shows its notice and disables editing");
    }

    return read && log.passed;
}

} // namespace rocks::editor

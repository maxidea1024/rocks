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
// Inspector·Region & Language 절 행 값이 config 값과 같은지, 쓸 층이 없으면 읽기 전용으로 보이는지
// 본다. 미리보기 게임 언어 행은 후보 콤보이고 첫 후보가 원문 언어다(Docs/Design/Localization 8.4절
// LZ5e4). 패널·절마다 캡처를 남긴다.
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
constexpr StringView SelfTestScaleRatioRow =
    "SettingsSectionObject/Transform/value/preserveScaleRatio";
// Editor Preferences에서 볼 미리보기 게임 언어 절·행이다(UserConfig String, 후보 함수 — LZ5e4).
constexpr StringView SelfTestRegionSection = "RegionAndLanguage";
constexpr StringView SelfTestPreviewLanguageField = "previewGameLanguage";
constexpr StringView SelfTestPreviewLanguageRow =
    "SettingsSectionObject/Internationalization/value/previewGameLanguage";
// 캡처 파일 이름이다.
constexpr StringView ProjectSettingsCaptureFileName = "ProjectSettings.ppm";
constexpr StringView EditorPreferencesCaptureFileName = "EditorPreferences.ppm";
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

    // 후보는 완전한 이름의 static 함수(PreviewCultureOptions)이고 첫 항목이 원문 언어다.
    InspectorView* inspector = view_->Inspector();
    const FieldHandle handle = inspector->FindField(SelfTestPreviewLanguageRow);
    Array<String> options(allocator_);
    log.Expect(handle.ValueOptions(options).IsOk() && !options.IsEmpty() &&
                   options[0].View() == SourceTextCulture,
               "the preview game language options start with the source language");

    // 캡처는 프레임을 그린다 — 행과 값 칸이 생긴다. 값 칸은 원문 언어 항목이 든 후보 콤보이고(지금
    // 값이 후보 밖이면 그 값이 맨 앞에 더 있다) 쓸 층이 있을 때만 켜진다.
    if (context.capture.IsBound() &&
        log.Expect(context.capture.Execute(RegionAndLanguageCaptureFileName),
                   "the Region & Language section is captured")) {
        const ui::Element* row =
            inspector->Grid() != nullptr ? inspector->Grid()->RowElement(handle.Key()) : nullptr;
        const ui::SearchableComboBox* combo = row != nullptr ? FindCombo(*row) : nullptr;
        bool offersSource = false;
        for (usize index = 0; combo != nullptr && index < combo->OptionCount(); ++index) {
            offersSource = offersSource || combo->OptionAt(index) == SourceTextCulture;
        }

        log.Expect(combo != nullptr && offersSource && combo->IsEnabled() == view_->IsEditable(),
                   "the preview game language row is an options combo box");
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

#include "StartupProjectLayout.h"

#include <EditorBackend/Documents/LoadingSavingSettings.generated.h>
#include <EditorBackend/Documents/LoadingSavingSettings.h>
#include <EditorFramework/Shell/StartupProject.h>
#include <EditorFramework/Shell/StartupProjectCombo.h>
#include <Localization/Loc.h>
#include <SettingsEditor/SettingsSectionObject.generated.h>
#include <SettingsEditor/SettingsSectionObject.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

// 행이 서는 범주와 행 이름이다(범주는 LoadingSavingSettings의 "Startup"과 같다).
constexpr StringView StartupRowCategory = "Startup";
constexpr StringView StartupRowTag = "LoadOnStartup";
constexpr TextLiteral StartupRowText =
    Loc("SettingsEditor.StartupProject.LoadOnStartup", "Load on Startup");
constexpr TextLiteral StartupRowFilterText =
    Loc("SettingsEditor.StartupProject.Filter", "Load on Startup Home Panel Most Recent Project");

} // namespace

InspectorInstanceLayout StartupProjectLayout::MakeLayout() noexcept {
    return {.type = TypeIdOf<SettingsSectionObject>(),
            .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                this, &StartupProjectLayout::Customize)};
}

Result<void> StartupProjectLayout::Customize(InspectorLayoutBuilder& layout) noexcept {
    if (startup_ == nullptr || section_ != GeneratedType<LoadingSavingSettings>::Id()) {
        return Result<void>::Success();
    }

    rowUi_ = layout.RowUi();
    refresh_ = layout.RefreshRequest();
    InspectorCustomRow row;
    row.tag = StartupRowTag;
    row.name = Text(StartupRowText);
    row.filterText = Text(StartupRowFilterText);
    row.makeValue = InspectorRowFactory::CreateRaw(this, &StartupProjectLayout::MakeCombo);
    row.reset = Delegate<void()>::CreateRaw(this, &StartupProjectLayout::Reset);
    row.resetVisible = Delegate<bool()>::CreateRaw(this, &StartupProjectLayout::IsResetVisible);
    return layout.AddCustomRow(StartupRowCategory, Move(row));
}

Result<SharedPtr<ui::Element>> StartupProjectLayout::MakeCombo(Allocator& allocator) noexcept {
    // 화살표 보임이 값에 달려 있어 바뀌면 행을 다시 짓는다.
    auto combo = MakeStartupProjectCombo(
        allocator, rowUi_.shaper,
        {.startup = startup_,
         .notifications = notifications_,
         .fontSize = rowUi_.fontSize,
         .onChanged = Delegate<void()>::CreateRaw(&refresh_, &InspectorRefreshRequest::Request)});
    return combo ? Result<SharedPtr<ui::Element>>::Success(combo.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(combo.Error());
}

void StartupProjectLayout::Reset() noexcept {
    // 실패하면 알리고 값은 그대로다(다시 지은 행이 지금 값을 보인다).
    (void)ChangeStartupProject(*allocator_, *startup_, StartupProjectMode::HomePanel,
                               notifications_);
    refresh_.Request();
}

bool StartupProjectLayout::IsResetVisible() const noexcept {
    return startup_->CanChange() && startup_->Mode() != StartupProjectMode::HomePanel;
}

} // namespace rocks::editor

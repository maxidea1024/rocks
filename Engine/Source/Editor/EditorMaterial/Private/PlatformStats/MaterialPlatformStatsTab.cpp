#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPlatformStatsTab.h"

#include "../EditorMaterialLog.h"
#include "MaterialPlatformChoice.h"
#include "MaterialPlatformStats.h"
#include "MaterialPlatformTable.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral PlatformCopyText =
    Loc("MaterialEditor.PlatformStats.CopyStats", "Copy Stats");
constexpr TextLiteral PlatformCopyToolTip =
    Loc("MaterialEditor.PlatformStats.CopyStatsToolTip", "Copy all stats to the clipboard");
constexpr TextLiteral PlatformSettingsText =
    Loc("MaterialEditor.PlatformStats.Settings", "Settings");
constexpr TextLiteral PlatformSettingsToolTip =
    Loc("MaterialEditor.PlatformStats.SettingsToolTip",
        "Choose the platforms and the material qualities to analyze");
constexpr TextLiteral PlatformsHeading = Loc("MaterialEditor.PlatformStats.Platforms", "Platforms");
constexpr TextLiteral PlatformDerivedHeading =
    Loc("MaterialEditor.PlatformStats.DerivedInstances", "Derived Material Instances");

// 파생 인스턴스를 다루는 방법 하나다.
struct PlatformDerivedChoice {
    MaterialDerivedInstanceStats value;
    TextLiteral name;
    TextLiteral toolTip;
};

constexpr PlatformDerivedChoice PlatformDerivedChoices[] = {
    {MaterialDerivedInstanceStats::Ignore,
     Loc("MaterialEditor.PlatformStats.IgnoreDerived", "Ignore derived material instances"),
     Loc("MaterialEditor.PlatformStats.IgnoreDerivedToolTip", "Analyze only the material")},
    {MaterialDerivedInstanceStats::Compile,
     Loc("MaterialEditor.PlatformStats.CompileDerived", "Compile derived material instances"),
     Loc("MaterialEditor.PlatformStats.CompileDerivedToolTip",
         "Compile the material instances that have their own shaders and show their errors")},
    {MaterialDerivedInstanceStats::Show,
     Loc("MaterialEditor.PlatformStats.ShowDerived", "Show stats for derived material instances"),
     Loc("MaterialEditor.PlatformStats.ShowDerivedToolTip",
         "Add a column for each material instance that has its own shaders")},
};

constexpr TextLiteral PlatformQualitiesHeading =
    Loc("MaterialEditor.PlatformStats.GlobalQuality", "Global Quality Settings");
constexpr TextLiteral PlatformUncompilableToolTip =
    Loc("MaterialEditor.PlatformStats.CannotCompile",
        "{Description}\nThis computer cannot compile shaders for this platform");
constexpr TextLiteral PlatformNoTargetText =
    Loc("MaterialEditor.PlatformStats.NoTarget",
        "The platforms cannot be analyzed: the target profile could not be read. See the Output "
        "Log.");

// 단추 줄의 여백과 두 단추의 틈이다.
constexpr float PlatformBarPadding = 4.0f;
constexpr float PlatformButtonGap = 4.0f;
constexpr float PlatformNoticePadding = 4.0f;
constexpr float PlatformNoticeHeight = 24.0f;
// 알림 넷이 보이는 높이다. 더 많으면 그 안에서 넘긴다.
constexpr float PlatformNoticesMaximumHeight = PlatformNoticeHeight * 4.0f;

ui::VectorImageKey PlatformNoticeIcon(MaterialPlatformNoticeKind kind) noexcept {
    switch (kind) {
    case MaterialPlatformNoticeKind::Error:
        return ui::icons::Error;
    case MaterialPlatformNoticeKind::Warning:
        return ui::icons::Warning;
    case MaterialPlatformNoticeKind::Info:
        break;
    }

    return ui::icons::Info;
}

ui::ThemeSlot PlatformNoticeColor(MaterialPlatformNoticeKind kind) noexcept {
    switch (kind) {
    case MaterialPlatformNoticeKind::Error:
        return ui::ThemeSlot::Error;
    case MaterialPlatformNoticeKind::Warning:
        return ui::ThemeSlot::Warning;
    case MaterialPlatformNoticeKind::Info:
        break;
    }

    return ui::ThemeSlot::Foreground;
}

} // namespace

MaterialPlatformStatsTab::MaterialPlatformStatsTab(Allocator& allocator) noexcept
    : allocator_(allocator), grid_(allocator), copyText_(allocator) {
}

MaterialPlatformStatsTab::~MaterialPlatformStatsTab() noexcept {
    Stop();
}

Result<void> MaterialPlatformStatsTab::Start(Args&& args) noexcept {
    if (content_ || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto content = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto bar = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto noticeScroll = SharedPtr<ui::ScrollView>::TryMake(allocator_, allocator_);
    if (!content || !bar || !noticeScroll) {
        return Result<void>::Failure(!content ? content.Error()
                                     : !bar   ? bar.Error()
                                              : noticeScroll.Error());
    }

    shaper_ = args.shaper;
    Result<void> built = BuildButtons(args);
    if (built) {
        built = grid_.Initialize(args.shaper);
    }

    if (built) {
        built = bar.Value()->TryAddSlot(copy_, {.after = PlatformButtonGap});
    }

    if (built) {
        built = bar.Value()->TryAddSlot(settings_, {});
    }

    if (built) {
        built = content.Value()->TryAddSlot(bar.Value(), {.before = PlatformBarPadding,
                                                          .after = PlatformBarPadding,
                                                          .crossBefore = PlatformBarPadding,
                                                          .crossAfter = PlatformBarPadding,
                                                          .alignment = ui::StackAlignment::End});
    }

    if (built) {
        built = content.Value()->TryAddSlot(noticeScroll.Value(),
                                            {.maxSize = PlatformNoticesMaximumHeight});
    }

    if (built) {
        built = content.Value()->TryAddSlot(grid_.Content(), ui::Fill(1));
    }

    if (!built) {
        return built;
    }

    const bool isReady = args.stats != nullptr && args.choice != nullptr;
    stats_ = isReady ? args.stats : nullptr;
    choice_ = isReady ? args.choice : nullptr;
    platform_ = args.platform;
    hasDerivedInstances_ = args.hasDerivedInstances;
    noticeScroll_ = Move(noticeScroll.Value());
    content_ = Move(content.Value());
    copy_->SetEnabled(false);
    settings_->SetEnabled(isReady);
    if (isReady) {
        return Result<void>::Success();
    }

    MaterialPlatformNotice notice{.kind = MaterialPlatformNoticeKind::Warning,
                                  .text = Text(PlatformNoTargetText)};
    return ShowNotices({&notice, 1});
}

Result<void> MaterialPlatformStatsTab::BuildButtons(const Args& args) noexcept {
    auto copy = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, args.shaper);
    auto settings = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, args.shaper);
    if (!copy || !settings) {
        return Result<void>::Failure(!copy ? copy.Error() : settings.Error());
    }

    // 단추는 이 객체보다 오래 살 수 있어 Stop이 콜백을 뗀다.
    Result<void> built = copy.Value()->Initialize(
        {.text = Text(PlatformCopyText),
         .icon = ui::icons::Copy,
         .onClicked = Delegate<void()>::CreateRaw(this, &MaterialPlatformStatsTab::CopyStats)});
    if (built) {
        built =
            ui::SetTextToolTip(*copy.Value(), allocator_, args.shaper, Text(PlatformCopyToolTip));
    }

    if (built) {
        built =
            settings.Value()->Initialize({.text = Text(PlatformSettingsText),
                                          .icon = ui::icons::Settings,
                                          .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                              this, &MaterialPlatformStatsTab::MakeSettingsMenu),
                                          .hasDownArrow = true});
    }

    if (built) {
        built = ui::SetTextToolTip(*settings.Value(), allocator_, args.shaper,
                                   Text(PlatformSettingsToolTip));
    }

    copy_ = Move(copy.Value());
    settings_ = Move(settings.Value());
    if (!built) {
        Stop();
    }

    return built;
}

void MaterialPlatformStatsTab::Stop() noexcept {
    stats_ = nullptr;
    choice_ = nullptr;
    if (copy_) {
        // 콜백을 비우면 메뉴 단추가 되므로 아무 일도 하지 않는 것으로 바꾼다.
        copy_->SetOnClicked(Delegate<void()>::CreateLambda([]() noexcept {}));
        copy_->SetEnabled(false);
    }

    if (settings_) {
        settings_->DisconnectMenu();
        settings_->SetEnabled(false);
    }
}

SharedPtr<ui::Element> MaterialPlatformStatsTab::Content() const noexcept {
    return content_;
}

usize MaterialPlatformStatsTab::NoticeCount() const noexcept {
    return notices_ ? notices_->ChildCount() : 0;
}

bool MaterialPlatformStatsTab::NeedsFrames(bool isShown) const noexcept {
    return isShown && stats_ != nullptr && stats_->Revision() != shownRevision_;
}

void MaterialPlatformStatsTab::Update(bool isShown) noexcept {
    if (NeedsFrames(isShown)) {
        Refresh();
    }
}

void MaterialPlatformStatsTab::Refresh() noexcept {
    // 실패해도 다음 변경까지 되풀이하지 않는다.
    shownRevision_ = stats_->Revision();
    const MaterialPlatformStatsView view = stats_->View();
    MaterialPlatformTable table(allocator_);
    copyText_.Clear();
    Result<void> shown = BuildMaterialPlatformTable(view, table);
    if (shown) {
        shown = grid_.Show(table);
    }

    if (shown) {
        shown = ShowNotices(table.notices.View());
    }

    if (shown) {
        shown = WriteMaterialPlatformStatsText(view, copyText_);
    }

    copy_->SetEnabled(!copyText_.IsEmpty());
    if (!shown) {
        Log::Warning(LogEditorMaterial, "The material platform stats could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

Result<void>
MaterialPlatformStatsTab::ShowNotices(Span<const MaterialPlatformNotice> notices) noexcept {
    auto list = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    for (const MaterialPlatformNotice& notice : notices) {
        auto made = MakeNotice(notice);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto added = list.Value()->TryAddSlot(made.Value(), {}); !added) {
            return added;
        }
    }

    if (notices_) {
        (void)noticeScroll_->RemoveChild(*notices_);
        notices_.Reset();
    }

    if (auto added = noticeScroll_->TryAddChild(list.Value()); !added) {
        return added;
    }

    notices_ = Move(list.Value());
    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>>
MaterialPlatformStatsTab::MakeNotice(const MaterialPlatformNotice& notice) const noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto label = ui::MakePlainLabel(allocator_, shaper_, notice.text, ui::NormalFontSize);
    if (!line || !icon || !label) {
        return Made::Failure(!line ? line.Error() : !icon ? icon.Error() : label.Error());
    }

    icon.Value()->SetDesiredSize(ui::icons::Icon16);
    Result<void> ready = icon.Value()->SetStyleBrush(ui::StyleBrush::Svg(
        PlatformNoticeIcon(notice.kind), ui::icons::Icon16, PlatformNoticeColor(notice.kind)));
    // 긴 글은 말줄임하고 툴팁이 모두 보인다.
    if (ready) {
        ready = ui::EnableEllipsis(*label.Value(), allocator_, shaper_, ui::NormalFontSize);
    }

    if (ready) {
        ready = ui::SetTextToolTip(*label.Value(), allocator_, shaper_, notice.text);
    }

    if (ready) {
        ready = line.Value()->TryAddSlot(icon.Value(), {.before = PlatformNoticePadding,
                                                        .after = PlatformNoticePadding,
                                                        .crossBefore = PlatformNoticePadding,
                                                        .crossAfter = PlatformNoticePadding,
                                                        .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ui::StackSlot slot = ui::Fill(1);
        slot.after = PlatformNoticePadding;
        slot.alignment = ui::StackAlignment::Center;
        ready = line.Value()->TryAddSlot(label.Value(), slot);
    }

    return ready ? Made::Success(line.Value()) : Made::Failure(ready.Error());
}

Result<SharedPtr<ui::Element>> MaterialPlatformStatsTab::MakeSettingsMenu() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    if (stats_ == nullptr || choice_ == nullptr) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, *settings_, shaper_, *settings_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), settings_.Get());
    menu.BeginSection(Text(PlatformsHeading));
    for (usize number = 0; number < MaterialPlatformCategoryCount; ++number) {
        const auto category = static_cast<MaterialPlatformCategory>(number);
        bool hasPlatform = false;
        for (const MaterialPlatform& platform : stats_->Platforms().items) {
            hasPlatform = hasPlatform || platform.category == category;
        }

        // 형식이 없는 갈래는 빈 메뉴가 되므로 두지 않는다.
        if (hasPlatform) {
            menu.AddSubMenu(
                MaterialPlatformCategoryLabel(category),
                ui::MenuFill::CreateLambda([this, category](ui::MenuBuilder& child) noexcept {
                    return FillPlatforms(child, category);
                }));
        }
    }

    if (hasDerivedInstances_) {
        AddDerivedChoices(menu);
    }

    menu.AddSeparator();
    menu.AddSubMenu(Text(PlatformQualitiesHeading),
                    ui::MenuFill::CreateRaw(this, &MaterialPlatformStatsTab::FillQualities));
    auto panel = menu.MakePanel();
    return panel ? Made::Success(panel.Value()) : Made::Failure(panel.Error());
}

void MaterialPlatformStatsTab::AddDerivedChoices(ui::MenuBuilder& menu) noexcept {
    menu.BeginSection(Text(PlatformDerivedHeading));
    for (const PlatformDerivedChoice& item : PlatformDerivedChoices) {
        const MaterialDerivedInstanceStats value = item.value;
        menu.AddEntry(Text(item.name),
                      {.execute = Delegate<void()>::CreateLambda([this, value]() noexcept {
                           if (choice_ != nullptr) {
                               // 실패는 고르는 쪽이 로그에 남긴다.
                               (void)choice_->SetDerivedInstances(value);
                           }
                       }),
                       .isChecked = Delegate<bool()>::CreateLambda([this, value]() noexcept {
                           return choice_ != nullptr && choice_->DerivedInstances() == value;
                       }),
                       .check = ui::MenuCheckKind::Radio,
                       .toolTip = Text(item.toolTip),
                       .keepsMenuOpen = true});
    }
}

Result<void> MaterialPlatformStatsTab::FillPlatforms(ui::MenuBuilder& menu,
                                                     MaterialPlatformCategory category) noexcept {
    if (stats_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 형식 목록은 모델이 사는 동안 바뀌지 않는다.
    for (const MaterialPlatform& platform : stats_->Platforms().items) {
        if (platform.category != category) {
            continue;
        }

        const MaterialPlatform* item = &platform;
        Text description = MaterialPlatformDescription(platform);
        menu.AddEntry(
            MaterialPlatformLabel(platform),
            {.execute =
                 Delegate<void()>::CreateLambda([this, item]() noexcept { TogglePlatform(*item); }),
             .canExecute = Delegate<bool()>::CreateLambda(
                 [this, item]() noexcept { return choice_ != nullptr && item->canCompile; }),
             .isChecked = Delegate<bool()>::CreateLambda(
                 [this, item]() noexcept { return choice_ != nullptr && choice_->IsShown(*item); }),
             .check = ui::MenuCheckKind::Check,
             .toolTip = platform.canCompile ? Move(description)
                                            : Text::Format(Text(PlatformUncompilableToolTip),
                                                           {{"Description", Move(description)}}),
             .keepsMenuOpen = true});
    }

    return Result<void>::Success();
}

Result<void> MaterialPlatformStatsTab::FillQualities(ui::MenuBuilder& menu) noexcept {
    for (const material::MaterialQualityLevel quality : MaterialPlatformQualities) {
        menu.AddEntry(MaterialPlatformQualityLabel(quality),
                      {.execute = Delegate<void()>::CreateLambda(
                           [this, quality]() noexcept { ToggleQuality(quality); }),
                       .isChecked = Delegate<bool()>::CreateLambda([this, quality]() noexcept {
                           return choice_ != nullptr && choice_->IsShown(quality);
                       }),
                       .check = ui::MenuCheckKind::Check,
                       .keepsMenuOpen = true});
    }

    return Result<void>::Success();
}

void MaterialPlatformStatsTab::TogglePlatform(const MaterialPlatform& platform) noexcept {
    if (choice_ != nullptr) {
        // 실패는 고르는 쪽이 로그에 남긴다.
        (void)choice_->Show(platform, !choice_->IsShown(platform));
    }
}

void MaterialPlatformStatsTab::ToggleQuality(material::MaterialQualityLevel quality) noexcept {
    if (choice_ != nullptr) {
        (void)choice_->Show(quality, !choice_->IsShown(quality));
    }
}

void MaterialPlatformStatsTab::CopyStats() noexcept {
    if (platform_.writeClipboardText == nullptr || copyText_.IsEmpty()) {
        return;
    }

    if (auto written = platform_.writeClipboardText(copyText_.View()); !written) {
        Log::Warning(LogEditorMaterial, "The material platform stats could not be copied ({Error})",
                     ErrorCodeName(written.Error()));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

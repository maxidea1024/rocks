#include "HomeView.h"

#include "HomeStyle.h"
#include "HomeTiles.h"

#include <EditorFramework/Shell/StartupProjectCombo.h>

#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/TileView.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 뿌리 Overlay 층이다(홈 화면 위에 알림 목록).
constexpr int32 HomeContentLayer = 0;
constexpr int32 HomeNotificationLayer = 1;
// 로고는 정사각 SVG라 99×120 칸 안에 맞추면 99×99이고 세로 가운데다.
constexpr float HomeLogoSize = HomeLogoWidth;
constexpr float HomeLogoInset = (HomeLogoHeight - HomeLogoSize) * 0.5f;
// 머리 블록 아래 여백(24)과 머리 줄 위·아래 여백(64·48), "Recent Projects" 오른쪽 여백(8)이다.
constexpr float HomeHeaderBlockBottom = 24.0f;
constexpr float HomeHeaderRowTop = 64.0f;
constexpr float HomeHeaderRowBottom = 48.0f;
constexpr float HomeRecentHeaderGap = 8.0f;
// 타일 판 테두리 두께다(HomeScreen.RecentProjects.Background — White25 1 px).
constexpr float HomeTilePanelOutlineWidth = 1.0f;

constexpr TextLiteral HomeNewProjectText = Loc("Shell.Home.NewProject", "New Project");
constexpr TextLiteral HomeNewProjectToolTipText =
    Loc("Shell.Home.NewProjectToolTip", "Creates a new project from a template");
constexpr TextLiteral HomeMyProjectsText = Loc("Shell.Home.MyProjects", "My Projects");
constexpr TextLiteral HomeMyProjectsToolTipText =
    Loc("Shell.Home.MyProjectsToolTip", "Opens the Project Browser to choose a project");
constexpr TextLiteral HomeRecentProjectsText = Loc("Shell.Home.RecentProjects", "Recent Projects");
constexpr TextLiteral HomeSeeAllProjectsText = Loc("Shell.Home.SeeAllProjects", "See all projects");
constexpr TextLiteral HomeLoadOnStartupText = Loc("Shell.Home.LoadOnStartup", "Load on Startup");

// My Projects 아이콘이다(UE "Icons.FolderOpen" — Content/Ui/Icons/Common/FolderOpen.svg).
constexpr ui::VectorImageKey HomeMyProjectsIcon = ui::VectorImageKey::FromPath("Common/FolderOpen");

// 칠하지 않는 그릇 Frame이다(여백만).
Result<SharedPtr<ui::Frame>> MakePaddedFrame(Allocator& allocator, Vec4 padding) noexcept {
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!frame) {
        return Result<SharedPtr<ui::Frame>>::Failure(frame.Error());
    }

    Result<void> made = frame.Value()->SetStyleBrush(ui::StyleBrush::None());
    if (made) {
        made = frame.Value()->SetPadding(padding);
    }

    return made ? Result<SharedPtr<ui::Frame>>::Success(frame.Value())
                : Result<SharedPtr<ui::Frame>>::Failure(made.Error());
}

} // namespace

HomeView::HomeView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper, RecentProjects& recent,
                   ShellProjectSwitch& projects, EditorNotifications& notifications,
                   StartupProject& startup, ui::UiRenderer& renderer) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), recent_(recent),
      projects_(projects), editorNotifications_(notifications), startup_(startup),
      renderer_(renderer) {
}

HomeView::~HomeView() noexcept = default;

Result<void> HomeView::Initialize(Delegate<void(ProjectsWindowMode)>&& onBrowse,
                                  HomeNotificationPlace place) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    onBrowse_ = Move(onBrowse);
    auto root = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    auto background = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!root || !background || !row) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    root_ = root.Value();
    if (place == HomeNotificationPlace::Own) {
        const ui::Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                                     .writeClipboardText = &platform::WriteClipboardText};
        auto notifications =
            SharedPtr<ui::NotificationList>::TryMake(allocator_, allocator_, shaper_, clipboard);
        if (!notifications) {
            return Result<void>::Failure(notifications.Error());
        }

        notifications_ = notifications.Value();
    }

    auto left = BuildLeftColumn();
    if (!left) {
        return Result<void>::Failure(left.Error());
    }

    auto recent = BuildRecentSection();
    if (!recent) {
        return Result<void>::Failure(recent.Error());
    }

    // 뿌리 바탕(SHomeScreen #101014) 위에 왼쪽 열(내용 폭)과 오른쪽 구획(남는 폭)이다.
    Result<void> built =
        background.Value()->SetStyleBrush(ui::StyleBrush::Color(HomeBackgroundColor()));
    if (built) {
        built = row.Value()->TryAddSlot(left.Value(), ui::Auto);
    }

    if (built) {
        built = row.Value()->TryAddSlot(recent.Value(), ui::Fill(1));
    }

    if (built) {
        built = background.Value()->TryAddChild(row.Value());
    }

    if (built) {
        built = root_->TryAddSlot(background.Value(), HomeContentLayer);
    }

    if (built && notifications_) {
        built = root_->TryAddSlot(notifications_, HomeNotificationLayer);
    }

    if (built) {
        built = TryAddChild(root_);
    }

    if (!built) {
        return built;
    }

    initialized_ = true;
    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>> HomeView::MakeIconLabel(const ui::VectorImageKey& icon,
                                                       const Text& text) noexcept {
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto image = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto label = ui::MakeStyledLabel(
        allocator_, shaper_, text,
        ui::FontStyle{.typeface = ui::Typeface::Regular, .size = HomeButtonFontSize});
    if (!row || !image || !label) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::OutOfMemory);
    }

    const Vec2 iconSize{HomeButtonIconSize, HomeButtonIconSize};
    image.Value()->SetDesiredSize(iconSize);
    image.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    label.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    Result<void> built =
        image.Value()->SetStyleBrush(ui::StyleBrush::SvgForeground(icon, iconSize));
    if (built) {
        built = row.Value()->TryAddSlot(
            image.Value(), {.after = HomeButtonIconGap, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = row.Value()->TryAddSlot(label.Value(), {.alignment = ui::StackAlignment::Center});
    }

    return built ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(built.Error());
}

Result<SharedPtr<ui::Element>> HomeView::BuildLeftColumn() noexcept {
    auto column = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto logo = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto newProject = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto myProjects = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto newBox = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    auto myBox = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    auto columnBox = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    if (!column || !stack || !logo || !newProject || !myProjects || !newBox || !myBox ||
        !columnBox) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::OutOfMemory);
    }

    auto newContent = MakeIconLabel(ui::icons::PlusCircle, Text(HomeNewProjectText));
    auto myContent = MakeIconLabel(HomeMyProjectsIcon, Text(HomeMyProjectsText));
    if (!newContent || !myContent) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::OutOfMemory);
    }

    HomeView* self = this;
    // 왼쪽 열 바탕(ToolPanel.GroupBorder — 테마 Background)과 여백 8이다.
    Result<void> built =
        column.Value()->SetStyleBrush(ui::StyleBrush::Color(ui::ThemeSlot::Background));
    if (built) {
        built = column.Value()->SetPadding({HomeLeftColumnPadding, HomeLeftColumnPadding,
                                            HomeLeftColumnPadding, HomeLeftColumnPadding});
    }

    // 로고(HomeScreen.UnrealLogo 99×120 칸, 위아래 여백 32)다.
    logo.Value()->SetDesiredSize({HomeLogoSize, HomeLogoSize});
    if (built) {
        built = logo.Value()->SetStyleBrush(ui::StyleBrush::Svg(
            ui::icons::RocksLogo, {HomeLogoSize, HomeLogoSize}, ui::ThemeSlot::White));
    }

    if (built) {
        built = stack.Value()->TryAddSlot(logo.Value(), {.before = HomeLogoPadding + HomeLogoInset,
                                                         .after = HomeLogoPadding + HomeLogoInset,
                                                         .alignment = ui::StackAlignment::Center});
    }

    // New Project는 만들기 모드의 프로젝트 창을 연다(43.4.3절 8).
    if (built) {
        built = newProject.Value()->Construct(
            ui::Button::Args{.content = newContent.Value(),
                             .horizontalAlignment = ui::StackAlignment::Center,
                             .verticalAlignment = ui::StackAlignment::Center,
                             .onClicked = Delegate<void()>::CreateLambda([self]() noexcept {
                                 self->onBrowse_.ExecuteIfBound(ProjectsWindowMode::NewProject);
                             })});
    }

    if (built) {
        built = newProject.Value()->SetThemeStyle(HomeStyleKeys::CreateNewProjectButton,
                                                  &HomeCreateNewProjectButtonStyle);
    }

    if (built) {
        built =
            ui::SetTextToolTip(*newProject.Value(), allocator_, shaper_, HomeNewProjectToolTipText);
    }

    // My Projects는 Project Browser 창을 연다(43.4.1절 4).
    if (built) {
        built = myProjects.Value()->Construct(
            ui::Button::Args{.content = myContent.Value(),
                             .horizontalAlignment = ui::StackAlignment::Center,
                             .verticalAlignment = ui::StackAlignment::Center,
                             .onClicked = Delegate<void()>::CreateLambda([self]() noexcept {
                                 self->onBrowse_.ExecuteIfBound(ProjectsWindowMode::OpenProject);
                             })});
    }

    if (built) {
        built = myProjects.Value()->SetThemeStyle(HomeStyleKeys::MyFolderButton,
                                                  &HomeMyFolderButtonStyle);
    }

    if (built) {
        built =
            ui::SetTextToolTip(*myProjects.Value(), allocator_, shaper_, HomeMyProjectsToolTipText);
    }

    // 두 단추는 높이 28(SectionButtonCheckBoxHeight)이다.
    if (built) {
        built = newBox.Value()->SetHeightOverride(HomeSectionButtonHeight);
    }

    if (built) {
        built = myBox.Value()->SetHeightOverride(HomeSectionButtonHeight);
    }

    if (built) {
        built = newBox.Value()->TryAddChild(newProject.Value());
    }

    if (built) {
        built = myBox.Value()->TryAddChild(myProjects.Value());
    }

    if (built) {
        built = stack.Value()->TryAddSlot(newBox.Value(), {.after = HomeLeftColumnPadding,
                                                           .crossBefore = HomeLeftColumnPadding,
                                                           .crossAfter = HomeLeftColumnPadding});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(myBox.Value(), {.crossBefore = HomeLeftColumnPadding,
                                                          .crossAfter = HomeLeftColumnPadding});
    }

    if (built) {
        built = AddStartupSection(*stack.Value());
    }

    if (built) {
        built = column.Value()->TryAddChild(stack.Value());
    }

    // UE 열 폭(소셜 줄이 정하는 288)으로 고정한다.
    if (built) {
        built = columnBox.Value()->SetWidthOverride(HomeLeftColumnWidth);
    }

    if (built) {
        built = columnBox.Value()->TryAddChild(column.Value());
    }

    if (!built) {
        return Result<SharedPtr<ui::Element>>::Failure(built.Error());
    }

    newProject_ = newProject.Value();
    myProjects_ = myProjects.Value();
    return Result<SharedPtr<ui::Element>>::Success(columnBox.Value());
}

Result<void> HomeView::AddStartupSection(ui::VerticalStack& stack) noexcept {
    auto spacer = MakePaddedFrame(allocator_, {});
    auto label = ui::MakeStyledLabel(
        allocator_, shaper_, Text(HomeLoadOnStartupText),
        ui::FontStyle{.typeface = ui::Typeface::Regular, .size = HomeDefaultFontSize});
    if (!spacer || !label) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto combo = MakeStartupProjectCombo(allocator_, shaper_,
                                         {.startup = &startup_,
                                          .notifications = &editorNotifications_,
                                          .fontSize = HomeDefaultFontSize});
    if (!combo) {
        return Result<void>::Failure(combo.Error());
    }

    // 목록은 콤보 위로 펼친다(콤보가 창 바닥에 있다 — UE MenuPlacement_CenteredAboveAnchor).
    combo.Value()->Combo()->SetPlacement(ui::MenuPlacement::CenteredAbove);
    Result<void> built = combo.Value()->Combo()->SetThemeComboStyle(HomeStyleKeys::ComboButton,
                                                                    &HomeComboButtonStyle);
    if (built) {
        built = stack.TryAddSlot(spacer.Value(), ui::Fill(1));
    }

    if (built) {
        built = stack.TryAddSlot(label.Value(), {.crossBefore = HomeStartupHorizontalPadding,
                                                 .crossAfter = HomeStartupHorizontalPadding});
    }

    if (built) {
        built = stack.TryAddSlot(combo.Value(), {.before = HomeStartupComboTop,
                                                 .after = HomeStartupComboBottom,
                                                 .crossBefore = HomeStartupHorizontalPadding,
                                                 .crossAfter = HomeStartupHorizontalPadding});
    }

    if (built) {
        startupCombo_ = combo.Value();
    }

    return built;
}

Result<SharedPtr<ui::Element>> HomeView::BuildRecentSection() noexcept {
    auto section = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto block = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto center = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto header = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto title = ui::MakeStyledLabel(
        allocator_, shaper_, Text(HomeRecentProjectsText),
        ui::FontStyle{.typeface = ui::Typeface::Bold, .size = HomeRecentHeaderFontSize});
    auto seeAllLabel = ui::MakeStyledLabel(
        allocator_, shaper_, Text(HomeSeeAllProjectsText),
        ui::FontStyle{.typeface = ui::Typeface::Bold, .size = HomeDefaultFontSize});
    auto seeAll = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto panel = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto listBox = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    auto tiles = SharedPtr<HomeTiles>::TryMake(allocator_, allocator_, shaper_, recent_, projects_,
                                               editorNotifications_, renderer_);
    auto listPadding = MakePaddedFrame(allocator_, {HomeTileListPadding, HomeTileListPadding,
                                                    HomeTileListPadding, HomeTileListPadding});
    auto headerSpacer = MakePaddedFrame(allocator_, {});
    auto leftSpacer = MakePaddedFrame(allocator_, {});
    auto rightSpacer = MakePaddedFrame(allocator_, {});
    if (!section || !block || !center || !header || !title || !seeAllLabel || !seeAll || !panel ||
        !listBox || !tiles || !listPadding || !headerSpacer || !leftSpacer || !rightSpacer) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::OutOfMemory);
    }

    HomeView* self = this;
    title.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White));
    Result<void> built = tiles.Value()->Initialize();
    // 머리 줄: 왼쪽 "Recent Projects", 오른쪽 "See all projects"(내용 여백 16,8 — 스타일 0,4와 합해
    // 실제 16,12)다.
    if (built) {
        built = seeAll.Value()->Construct(ui::Button::Args{
            .content = seeAllLabel.Value(),
            .contentPadding = {HomeSeeAllHorizontalPadding, HomeSeeAllVerticalPadding,
                               HomeSeeAllHorizontalPadding, HomeSeeAllVerticalPadding},
            .horizontalAlignment = ui::StackAlignment::Center,
            .verticalAlignment = ui::StackAlignment::Center,
            .onClicked = Delegate<void()>::CreateLambda([self]() noexcept {
                self->onBrowse_.ExecuteIfBound(ProjectsWindowMode::OpenProject);
            })});
    }

    if (built) {
        built = seeAll.Value()->SetThemeStyle(HomeStyleKeys::SeeAllProjectsButton,
                                              &HomeSeeAllProjectsButtonStyle);
    }

    if (built) {
        built = header.Value()->TryAddSlot(
            title.Value(), {.after = HomeRecentHeaderGap, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = header.Value()->TryAddSlot(headerSpacer.Value(), ui::Fill(1));
    }

    if (built) {
        built =
            header.Value()->TryAddSlot(seeAll.Value(), {.alignment = ui::StackAlignment::Center});
    }

    // 타일 판(HomeScreen.RecentProjects.Background — #FFFFFF0D 반경 16, White25 1 px, 안 여백
    // 24, 경계에서 자른다) 안에 목록 칸(여백 8, 높이 172)이다.
    ui::StyleBrush panelBrush =
        ui::StyleBrush::RoundedBox(ui::ThemeSlot::White25, HomeTilePanelRadius,
                                   ui::ThemeSlot::White25, HomeTilePanelOutlineWidth);
    panelBrush.fill = ui::ColorRef::Specified(HomeTilePanelColor());
    if (built) {
        built = panel.Value()->SetStyleBrush(panelBrush);
    }

    if (built) {
        built = panel.Value()->SetPadding({HomeTilePanelPadding, HomeTilePanelPadding,
                                           HomeTilePanelPadding, HomeTilePanelPadding});
    }

    if (built) {
        panel.Value()->SetClipToBounds(true);
        built = listBox.Value()->SetHeightOverride(HomeTileListHeight);
    }

    if (built) {
        built = listBox.Value()->TryAddChild(tiles.Value());
    }

    if (built) {
        built = listPadding.Value()->TryAddChild(listBox.Value());
    }

    if (built) {
        built = panel.Value()->TryAddChild(listPadding.Value());
    }

    if (built) {
        built = center.Value()->TryAddSlot(
            header.Value(), {.before = HomeHeaderRowTop, .after = HomeHeaderRowBottom});
    }

    if (built) {
        built = center.Value()->TryAddSlot(panel.Value(), ui::Auto);
    }

    // 가로 0.125 / 0.75 / 0.125 칸이다(가운데만 내용).
    if (built) {
        built = block.Value()->TryAddSlot(leftSpacer.Value(), ui::Fill(HomeSideSpacerWeight));
    }

    if (built) {
        built = block.Value()->TryAddSlot(center.Value(), ui::Fill(HomeCenterWeight));
    }

    if (built) {
        built = block.Value()->TryAddSlot(rightSpacer.Value(), ui::Fill(HomeSideSpacerWeight));
    }

    // 남는 높이는 빈 바탕이다(UE 웹 구획 자리 — 11장 차이표).
    if (built) {
        built = section.Value()->TryAddSlot(block.Value(), {.after = HomeHeaderBlockBottom});
    }

    if (!built) {
        return Result<SharedPtr<ui::Element>>::Failure(built.Error());
    }

    tiles_ = tiles.Value();
    seeAll_ = seeAll.Value();
    return Result<SharedPtr<ui::Element>>::Success(section.Value());
}

void HomeView::Update() noexcept {
    if (tiles_) {
        tiles_->Update();
    }
}

void HomeView::Refresh() noexcept {
    if (tiles_) {
        tiles_->Refresh();
    }
}

ui::Element* HomeView::InitialFocus() const noexcept {
    if (tiles_ && tiles_->Count() != 0) {
        return tiles_->Tiles();
    }

    return myProjects_.Get();
}

Vec2 HomeView::ComputeDesiredSize(float) const noexcept {
    return root_ ? root_->GetDesiredSize() : Vec2{};
}

Result<void> HomeView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!root_) {
        return Result<void>::Success();
    }

    return root_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
}

} // namespace rocks::editor

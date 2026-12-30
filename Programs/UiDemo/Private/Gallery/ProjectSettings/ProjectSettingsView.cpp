#include "ProjectSettingsView.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Scrolling/ScrollView.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogSettings{"UiDemo.ProjectSettings"};
// 모든 설정 보기의 제목·설명이다.
constexpr StringView AllSettingsTitle = "All Settings";
constexpr StringView AllSettingsDescription = "Browse all showcase settings.";
constexpr StringView ShowcaseNotice = "Showcase settings - changes are not saved to a project.";
// 격자 보기 식별자(펼침 저장 키 앞 — UE SSettingsEditor ViewIdentifier)다.
constexpr StringView SettingsViewId = "ProjectSettings";
// 왼쪽 탐색·오른쪽 본문 나눔이다(처음 비율·최소 폭).
constexpr float NavigationRatio = 0.23f;
constexpr float NavigationMinWidth = 160.0f;
constexpr float DetailRatio = 0.77f;
constexpr float DetailMinWidth = 300.0f;

// 실패한 결과를 원인과 함께 경고한다(버리지 않는다 — 조용한 실패 금지).
void WarnSettings(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogSettings, "Project Settings could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

ProjectSettingsView::ProjectSettingsView(Allocator& allocator, GalleryContext& context,
                                         SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), context_(context), shaper_(Move(shaper)),
      navigation_(allocator) {
}

Result<void> ProjectSettingsView::Initialize() noexcept {
    const Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                             .writeClipboardText = &platform::WriteClipboardText};
    auto source =
        SharedPtr<ProjectSettingsSource>::TryMake(allocator_, allocator_, shaper_, clipboard);
    auto grid = SharedPtr<PropertyGrid>::TryMake(allocator_, allocator_, shaper_, clipboard);
    auto root = SharedPtr<Splitter>::TryMake(allocator_, allocator_);
    auto left = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto right = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto navScroll = SharedPtr<ScrollView>::TryMake(allocator_, allocator_);
    auto nav = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto search = SharedPtr<SearchBox>::TryMake(allocator_, allocator_, shaper_, clipboard);
    auto heading = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto title = MakeText(context_, "", LargeFont);
    auto description = MakeText(context_, "", SmallFont, ColorRef::FromTheme(ThemeSlot::White25));
    auto notice =
        MakeText(context_, ShowcaseNotice, SmallFont, ColorRef::FromTheme(ThemeSlot::White25));
    auto import = MakeTextButton(context_, "Import...", SimpleButtonStyleName, SimpleButtonStyle);
    auto exportButton =
        MakeTextButton(context_, "Export...", SimpleButtonStyleName, SimpleButtonStyle);
    auto all = MakeTextButton(context_, AllSettingsTitle, SimpleButtonStyleName, SimpleButtonStyle);
    auto allFrame = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    if (const ErrorCode failed =
            FirstError(source, grid, root, left, right, navScroll, nav, search, heading, title,
                       description, notice, import, exportButton, all, allFrame);
        failed != ErrorCode::None) {
        return Result<void>::Failure(failed);
    }

    source_ = source.Value();
    grid_ = grid.Value();
    title_ = title.Value();
    description_ = description.Value();
    search_ = search.Value();
    allNavigation_ = allFrame.Value();
    import.Value()->SetEnabled(false);
    exportButton.Value()->SetEnabled(false);
    auto ready = source_->Initialize();
    if (ready) {
        source_->SetGrid(grid_.Get());
        ready = source_->SetSection(ProjectSettingsSource::InitialSection());
    }

    // 격자는 위 줄을 숨기고 이 창의 검색 상자 글자를 받는다(UE bCustomFilterAreaLocation). 묶음
    // 이름도 찾도록 범주 이름 맞춤을 켠다(섹션 하나를 볼 때 묶음은 범주다 — 모든 설정과 같은 결과).
    if (ready) {
        ready = grid_->Initialize({.source = source_.Get(),
                                   .viewId = SettingsViewId,
                                   .viewOptions = {.showChildOnCategoryMatch = true},
                                   .showFilterArea = false});
    }

    PropertyGrid* gridPointer = grid_.Get();
    if (ready) {
        ready = search_->Initialize(
            {.fontSize = NormalFontSize,
             .onTextChanged =
                 Delegate<void(StringView)>::CreateLambda([gridPointer](StringView query) noexcept {
                     WarnSettings(gridPointer->SetSearchText(query), "filter the settings");
                 })});
    }

    if (ready) {
        ready = heading.Value()->TryAddSlot(title_, Fill(1));
    }

    if (ready) {
        ready = heading.Value()->TryAddSlot(exportButton.Value(), {.before = 6});
    }

    if (ready) {
        ready = heading.Value()->TryAddSlot(import.Value(), {.before = 4});
    }

    if (ready) {
        ready = right.Value()->TryAddSlot(
            search_, {.before = 8, .after = 8, .crossBefore = 8, .crossAfter = 8});
    }

    if (ready) {
        ready = right.Value()->TryAddSlot(
            heading.Value(), {.before = 4, .after = 3, .crossBefore = 10, .crossAfter = 8});
    }

    if (ready) {
        ready =
            right.Value()->TryAddSlot(description_, {.before = 3, .after = 6, .crossBefore = 10});
    }

    if (ready) {
        ready =
            right.Value()->TryAddSlot(notice.Value(), {.before = 4, .after = 8, .crossBefore = 10});
    }

    if (ready) {
        ready = right.Value()->TryAddSlot(grid_, Fill(1));
    }

    // 왼쪽 탐색: All Settings, 범주 제목(고를 수 없다), 섹션 단추.
    all.Value()->SetOnClicked(
        Delegate<void()>::CreateLambda([this]() noexcept { SelectSection(-1); }));
    if (ready) {
        ready = allNavigation_->TryAddChild(all.Value());
    }

    StringView category;
    for (usize s = 0; ready && s < ProjectSettingsSource::SectionCount(); ++s) {
        if (category != ProjectSettingsSource::SectionCategory(s)) {
            category = ProjectSettingsSource::SectionCategory(s);
            auto label = MakeText(context_, category, LargeFont);
            if (!label) {
                return Result<void>::Failure(label.Error());
            }

            ready = nav.Value()->TryAddSlot(label.Value(),
                                            {.before = 12, .after = 4, .crossBefore = 8});
        }

        auto button = MakeTextButton(context_, ProjectSettingsSource::SectionName(s),
                                     SimpleButtonStyleName, SimpleButtonStyle);
        auto frame = SharedPtr<Frame>::TryMake(allocator_, allocator_);
        if (const ErrorCode failed = FirstError(button, frame); failed != ErrorCode::None) {
            return Result<void>::Failure(failed);
        }

        button.Value()->SetOnClicked(Delegate<void()>::CreateLambda(
            [this, s]() noexcept { SelectSection(static_cast<int32>(s)); }));
        if (ready) {
            ready = frame.Value()->SetStyleBrush(StyleBrush::None());
        }

        if (ready) {
            ready = frame.Value()->TryAddChild(button.Value());
        }

        if (ready) {
            ready = nav.Value()->TryAddSlot(frame.Value(), {.crossBefore = 10, .crossAfter = 4});
        }

        if (ready) {
            ready = navigation_.TryPushBack(frame.Value());
        }
    }

    if (ready) {
        ready =
            left.Value()->TryAddSlot(allNavigation_, {.before = 8, .after = 4, .crossBefore = 8});
    }

    if (ready) {
        ready = navScroll.Value()->TryAddChild(nav.Value());
    }

    if (ready) {
        ready = left.Value()->TryAddSlot(navScroll.Value(), Fill(1));
    }

    if (ready) {
        ready = root.Value()->AddSlot(left.Value(),
                                      {.value = NavigationRatio, .minSize = NavigationMinWidth});
    }

    if (ready) {
        ready =
            root.Value()->AddSlot(right.Value(), {.value = DetailRatio, .minSize = DetailMinWidth});
    }

    if (ready) {
        ready = TryAddChild(root.Value());
    }

    if (!ready) {
        return ready;
    }

    root_ = root.Value();
    SelectSection(ProjectSettingsSource::InitialSection());
    return Result<void>::Success();
}

void ProjectSettingsView::SelectSection(int32 section) noexcept {
    if (section < -1 || section >= static_cast<int32>(ProjectSettingsSource::SectionCount())) {
        return;
    }

    selected_ = section;
    WarnSettings(source_->SetSection(section), "select a settings section");
    // 검색을 지우고(격자 검색·펼침 복원) 원본 구조를 다시 읽는다.
    WarnSettings(search_->SetText(""), "clear the search box");
    WarnSettings(grid_->SetSearchText(""), "clear the settings filter");
    WarnSettings(grid_->Refresh(), "show the settings section");
    if (TreeView* tree = grid_->Tree()) {
        WarnSettings(tree->SetScrollOffset(0), "scroll to the top");
    }

    StringBuilder<> title(allocator_);
    const auto titled =
        section < 0
            ? title.TryAppend(AllSettingsTitle)
            : title.TryAppendFormat("{} - {}", ProjectSettingsSource::SectionCategory(section),
                                    ProjectSettingsSource::SectionName(section));
    WarnSettings(titled, "build the section title");
    WarnSettings(context_.text.SetText(*title_, title.View(), LargeFont), "show the section title");
    WarnSettings(context_.text.SetText(*description_,
                                       section < 0
                                           ? AllSettingsDescription
                                           : ProjectSettingsSource::SectionDescription(section),
                                       SmallFont),
                 "show the section description");
    for (usize i = 0; i < navigation_.Size(); ++i) {
        WarnSettings(
            navigation_[i]->SetStyleBrush(i == static_cast<usize>(section)
                                              ? StyleBrush::Color(ThemeSlot::SelectInactive)
                                              : StyleBrush::None()),
            "highlight the selected section");
    }

    WarnSettings(allNavigation_->SetStyleBrush(section < 0
                                                   ? StyleBrush::Color(ThemeSlot::SelectInactive)
                                                   : StyleBrush::None()),
                 "highlight All Settings");
}

int32 ProjectSettingsView::SelectedSection() const noexcept {
    return selected_;
}

SearchBox* ProjectSettingsView::Search() const noexcept {
    return search_.Get();
}

PropertyGrid* ProjectSettingsView::Grid() const noexcept {
    return grid_.Get();
}

ProjectSettingsSource& ProjectSettingsView::Source() const noexcept {
    return *source_;
}

Vec2 ProjectSettingsView::ComputeDesiredSize(float scale) const noexcept {
    return root_ ? root_->ComputeDesiredSize(scale) : Vec2{};
}

Result<void> ProjectSettingsView::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return root_ ? root_->ArrangeIfNeeded(geometry) : Result<void>::Success();
}

} // namespace rocks::ui::gallery

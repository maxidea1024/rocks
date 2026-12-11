#include "ProjectsView.h"

#include "../Shell/ShellProjectSwitch.h"
#include "ProjectsRowSource.h"
#include "RecentProjects.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 단추 막대·안내 글 여백과 단추 사이 간격이다(Element Tree 위 줄과 같다).
constexpr Vec4 ProjectsBarPadding{4, 4, 4, 4};
constexpr float ProjectsButtonGap = 4.0f;

constexpr TextLiteral ProjectsOpenText = Loc("Shell.Projects.Open", "Open");
constexpr TextLiteral ProjectsOpenToolTipText =
    Loc("Shell.Projects.OpenToolTip", "Restarts Rocks Strata with the selected project");
constexpr TextLiteral ProjectsBrowseText = Loc("Shell.Projects.Browse", "Browse...");
constexpr TextLiteral ProjectsBrowseToolTipText =
    Loc("Shell.Projects.BrowseToolTip", "Chooses a .rocksproject file to open");
constexpr TextLiteral ProjectsRemoveText = Loc("Shell.Projects.Remove", "Remove from List");
constexpr TextLiteral ProjectsRemoveToolTipText = Loc(
    "Shell.Projects.RemoveToolTip", "Removes the selected project from the recent project list");
constexpr TextLiteral ProjectsEmptyText =
    Loc("Shell.Projects.Empty", "No recent projects. Choose Browse... to open a project file.");
constexpr TextLiteral ProjectsOpenMarkText = Loc("Shell.Projects.OpenMark", "{Name} (open)");
constexpr TextLiteral ProjectsMissingMarkText =
    Loc("Shell.Projects.MissingMark", "{Name} (missing)");
constexpr TextLiteral ProjectsOpenedText = Loc("Shell.Projects.Opened", "{Time} UTC");

ui::StackSlot ProjectsPaddedSlot() noexcept {
    return {.before = ProjectsBarPadding.y,
            .after = ProjectsBarPadding.w,
            .crossBefore = ProjectsBarPadding.x,
            .crossAfter = ProjectsBarPadding.z};
}

// 두 자리 0 채움 수를 붙인다.
Result<void> AppendTwoDigits(StringBuilderBase& out, int32 value) noexcept {
    if (value < 10) {
        if (auto zero = out.TryAppend("0"); !zero) {
            return zero;
        }
    }

    return out.TryAppendFormat("{}", value);
}

// "yyyy-mm-dd hh:mm"이다(UTC — 지역 시각 변환 API가 생기면 바꾼다, 30.4절 8 ST7c3).
Result<void> AppendOpenedTime(StringBuilderBase& out, DateTime time) noexcept {
    Result<void> built = out.TryAppendFormat("{}-", time.Year());
    if (built) {
        built = AppendTwoDigits(out, time.Month());
    }

    if (built) {
        built = out.TryAppend("-");
    }

    if (built) {
        built = AppendTwoDigits(out, time.Day());
    }

    if (built) {
        built = out.TryAppend(" ");
    }

    if (built) {
        built = AppendTwoDigits(out, time.Hour());
    }

    if (built) {
        built = out.TryAppend(":");
    }

    if (built) {
        built = AppendTwoDigits(out, time.Minute());
    }

    return built;
}

} // namespace

ProjectsView::ProjectsView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                           RecentProjects& recent, ShellProjectSwitch& projects) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), recent_(recent),
      projects_(projects), states_(allocator) {
}

ProjectsView::~ProjectsView() noexcept = default;

Result<void> ProjectsView::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto source = SharedPtr<ProjectsRowSource>::TryMake(allocator_, *this);
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto hint = ui::MakePlainLabel(allocator_, shaper_, ProjectsEmptyText, ui::NormalFontSize);
    if (!source || !stack || !hint) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    source_ = source.Value();
    stack_ = stack.Value();
    emptyHint_ = hint.Value();
    emptyHint_->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White25));
    emptyHint_->SetVisibility(ui::Visibility::Collapsed);
    auto list = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_, source_.ToSharedRef());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    list_ = list.Value();
    Result<void> built = list_->SetRowHeight(ProjectsRowHeight);
    if (built) {
        built = stack_->TryAddSlot(emptyHint_, ProjectsPaddedSlot());
    }

    if (built) {
        built = stack_->TryAddSlot(list_, ui::Fill(1));
    }

    if (built) {
        built = BuildButtons();
    }

    if (built) {
        built = TryAddChild(stack_);
    }

    if (!built) {
        return built;
    }

    ProjectsView* self = this;
    list_->SetSelectionMode(ui::ListSelectionMode::Single);
    // 두 번 누르기는 고른 뒤 알린다(ListView) — Open과 같다.
    list_->SetOnItemDoubleClicked(
        Delegate<void(uint64)>::CreateLambda([self](uint64) noexcept { self->OpenSelected(); }));
    initialized_ = true;
    Refresh();
    return Result<void>::Success();
}

Result<void> ProjectsView::BuildButtons() noexcept {
    auto bar = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto spacer = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!bar || !spacer) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    ProjectsView* self = this;
    struct {
        SharedPtr<ui::Button>* slot;
        TextLiteral text;
        TextLiteral toolTip;
        Delegate<void()> onClicked;
        Delegate<bool()> enabled;
    } buttons[] = {
        {&open_, ProjectsOpenText, ProjectsOpenToolTipText,
         Delegate<void()>::CreateLambda([self]() noexcept { self->OpenSelected(); }),
         Delegate<bool()>::CreateLambda([self]() noexcept { return self->CanOpenSelected(); })},
        {&browse_, ProjectsBrowseText, ProjectsBrowseToolTipText,
         Delegate<void()>::CreateLambda([self]() noexcept { self->projects_.Browse(); }),
         Delegate<bool()>::CreateLambda([self]() noexcept { return self->projects_.CanSwitch(); })},
        {&remove_, ProjectsRemoveText, ProjectsRemoveToolTipText,
         Delegate<void()>::CreateLambda([self]() noexcept { self->RemoveSelected(); }),
         Delegate<bool()>::CreateLambda([self]() noexcept { return self->CanRemoveSelected(); })},
    };

    // 여백 칸은 그리지 않는다(투명 — Frame 기본 brush를 끈다).
    Result<void> built = spacer.Value()->SetStyleBrush(ui::StyleBrush::None());
    for (auto& entry : buttons) {
        if (!built) {
            break;
        }

        auto label = ui::MakePlainLabel(allocator_, shaper_, entry.text, ui::NormalFontSize);
        auto button = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
        if (!label || !button) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        built = button.Value()->Construct(
            ui::Button::Args{.content = label.Value(), .onClicked = Move(entry.onClicked)});
        if (built) {
            built = button.Value()->BindEnabled(Move(entry.enabled));
        }

        if (built) {
            built = ui::SetTextToolTip(*button.Value(), allocator_, shaper_, entry.toolTip);
        }

        // Remove from List는 오른쪽 끝이다(앞에 여백 칸).
        if (built && entry.slot == &remove_) {
            built = bar.Value()->TryAddSlot(spacer.Value(), ui::Fill(1));
        }

        if (built) {
            ui::StackSlot slot = ui::Auto;
            slot.after = entry.slot == &remove_ ? 0.0f : ProjectsButtonGap;
            built = bar.Value()->TryAddSlot(button.Value(), slot);
        }

        if (built) {
            *entry.slot = button.Value();
        }
    }

    if (built) {
        built = stack_->TryAddSlot(bar.Value(), ProjectsPaddedSlot());
    }

    return built;
}

void ProjectsView::Refresh() noexcept {
    if (!list_) {
        return;
    }

    const usize count = recent_.Count();
    states_.Clear();
    if (auto reserved = states_.TryReserve(count); !reserved) {
        Log::Warning(LogEditorFramework, "The Projects panel could not be refreshed ({Error})",
                     ErrorCodeName(reserved.Error()));
        list_->Refresh();
        return;
    }

    for (usize index = 0; index < count; ++index) {
        const StringView path = recent_.At(index).path.View();
        bool exists = false;
        const platform::FileStatus status =
            platform::PhysicalFileSystem().FileExists(path.Data(), path.ByteCount(), exists);
        (void)states_.TryPushBack(
            {.missing = !status || !exists, .current = projects_.IsCurrent(path)});
    }

    list_->Refresh();
    emptyHint_->SetVisibility(count == 0 ? ui::Visibility::HitTestInvisible
                                         : ui::Visibility::Collapsed);
    if (count != 0 && SelectedIndex() >= count) {
        (void)Select(0);
    }
}

ProjectsRow::Content ProjectsView::RowContent(usize index) const noexcept {
    ProjectsRow::Content content;
    const RecentProject& entry = recent_.At(index);
    const Text name = Text::FromValue(RecentProjects::NameOf(entry.path.View()));
    if (IsCurrent(index)) {
        content.name = ProjectsOpenMarkText.Format({{"Name", name}});
    } else if (IsMissing(index)) {
        content.name = ProjectsMissingMarkText.Format({{"Name", name}});
    } else {
        content.name = name.Clone();
    }

    StringBuilder<> time(allocator_);
    if (AppendOpenedTime(time, entry.openedUtc)) {
        content.opened = ProjectsOpenedText.Format({{"Time", Text::FromValue(time.View())}});
    }

    content.path = Text::FromValue(entry.path.View());
    content.missing = IsMissing(index);
    return content;
}

bool ProjectsView::IsMissing(usize index) const noexcept {
    return index < states_.Size() && states_[index].missing;
}

bool ProjectsView::IsCurrent(usize index) const noexcept {
    return index < states_.Size() && states_[index].current;
}

usize ProjectsView::SelectedIndex() const noexcept {
    const Optional<uint64> key = list_ ? list_->SelectedKey() : Optional<uint64>{};
    const usize index = key ? IndexOf(key.Value()) : states_.Size();
    return index < states_.Size() ? index : states_.Size();
}

Result<void> ProjectsView::Select(usize index) noexcept {
    if (!list_ || index >= states_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return list_->SelectIndex(static_cast<uint32>(index));
}

bool ProjectsView::CanOpenSelected() const noexcept {
    const usize index = SelectedIndex();
    return index < states_.Size() && !states_[index].missing && !states_[index].current &&
           projects_.CanSwitch();
}

bool ProjectsView::CanRemoveSelected() const noexcept {
    return SelectedIndex() < states_.Size();
}

void ProjectsView::OpenSelected() noexcept {
    if (!CanOpenSelected()) {
        return;
    }

    projects_.SwitchTo(recent_.At(SelectedIndex()).path.View());
}

void ProjectsView::RemoveSelected() noexcept {
    const usize index = SelectedIndex();
    if (index >= states_.Size()) {
        return;
    }

    // 지우는 값을 빌린 채 저장소를 바꾸지 않게 복사한다.
    String path(allocator_);
    if (auto copied = path.TryAssign(recent_.At(index).path.View()); !copied) {
        Log::Warning(LogEditorFramework, "The project could not be removed from the list ({Error})",
                     ErrorCodeName(copied.Error()));
        return;
    }

    (void)recent_.Remove(path.View());
    if (auto saved = recent_.Save(); !saved && saved.Error() != ErrorCode::NotReady) {
        Log::Warning(LogEditorFramework,
                     "The recent project list could not be saved after removing {Path} ({Error})",
                     path.View(), ErrorCodeName(saved.Error()));
    }

    list_->ClearSelection();
    Refresh();
    if (index < states_.Size()) {
        (void)Select(index);
    } else if (!states_.IsEmpty()) {
        (void)Select(states_.Size() - 1);
    }
}

bool ProjectsView::IsEmptyHintShown() const noexcept {
    return emptyHint_ && emptyHint_->GetVisibility() != ui::Visibility::Collapsed;
}

Vec2 ProjectsView::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> ProjectsView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!stack_) {
        return Result<void>::Success();
    }

    return stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
}

ui::KeyReply ProjectsView::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // Enter는 Open이다(목록이 포커스를 가진 채 위로 넘긴 키 — 두 번 누르기와 같다).
    if (key.input.type == input::InputEventType::KeyDown && !key.input.repeat &&
        key.input.key == input::Key::Enter && CanOpenSelected()) {
        OpenSelected();
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

} // namespace rocks::editor

#include "SocketManagerPanel.h"

#include "../EditorMeshLog.h"
#include "MeshSocketEditing.h"
#include "SocketList.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Separator.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Layout/Switcher.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace socket_manager_panel_file {

namespace {

constexpr TextLiteral HeaderText = Loc("MeshEditor.Sockets.Header", "SOCKETS");
constexpr TextLiteral CreateToolTipText = Loc("MeshEditor.Sockets.Create", "Create Socket");
constexpr TextLiteral CountText = Loc("MeshEditor.Sockets.Count", "{SocketCount} sockets");
constexpr TextLiteral NoSelectionText = Loc("MeshEditor.Sockets.NoSelection", "Select a Socket");

// 나눈 칸의 몫과 여백이다(UE SSocketManager — 0.3 : 0.7, 검색 칸 (0, 2), 글 (12, 6)).
constexpr float ListShare = 0.3f;
constexpr float DetailsShare = 0.7f;
constexpr float SearchGap = 2.0f;
constexpr float TextInset = 12.0f;
constexpr float TextGap = 6.0f;
constexpr float LineThickness = 1.0f;
// Switcher의 자식 차례다.
constexpr usize HintPage = 0;
constexpr usize DetailsPage = 1;

} // namespace

} // namespace socket_manager_panel_file

using namespace socket_manager_panel_file;

SocketManagerPanel::SocketManagerPanel(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator) {
}

SocketManagerPanel::~SocketManagerPanel() noexcept {
    Disconnect();
}

void SocketManagerPanel::Disconnect() noexcept {
    if (editing_) {
        (void)editing_->State().OnChanged().RemoveAll(this);
    }

    onSynced_ = {};
}

Result<void> SocketManagerPanel::Initialize(Args&& args) noexcept {
    if (splitter_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.editing || !args.shaper || !args.details) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto list = SharedPtr<SocketList>::TryMake(allocator_, allocator_,
                                               SocketList::Args{.editing = args.editing,
                                                                .shaper = args.shaper,
                                                                .platform = args.platform,
                                                                .commands = Move(args.commands)});
    auto splitter = SharedPtr<ui::Splitter>::TryMake(allocator_, allocator_);
    if (!list || !splitter) {
        return Result<void>::Failure(!list ? list.Error() : splitter.Error());
    }

    shaper_ = Move(args.shaper);
    platform_ = args.platform;
    list_ = Move(list.Value());
    if (auto ready = list_->Initialize(); !ready) {
        return ready;
    }

    auto top = BuildListPart();
    auto ready = top ? BuildDetails(args.details) : Result<void>::Failure(top.Error());
    splitter.Value()->SetOrientation(ui::StackDirection::Vertical);
    if (ready) {
        ready = splitter.Value()->AddSlot(top.Value(), {.value = ListShare});
    }

    if (ready) {
        ready = splitter.Value()->AddSlot(switcher_, {.value = DetailsShare});
    }

    if (ready) {
        ready = TryAddChild(splitter.Value());
    }

    if (!ready) {
        return ready;
    }

    auto heard = args.editing->State().OnChanged().TryAddRaw(this, &SocketManagerPanel::Sync);
    if (!heard) {
        return Result<void>::Failure(heard.Error());
    }

    splitter_ = Move(splitter.Value());
    editing_ = Move(args.editing);
    onSynced_ = Move(args.onSynced);
    Sync();
    return Result<void>::Success();
}

Result<SharedPtr<ui::StackPanel>> SocketManagerPanel::BuildListPart() noexcept {
    using PanelResult = Result<SharedPtr<ui::StackPanel>>;
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto line = SharedPtr<ui::Separator>::TryMake(allocator_, allocator_);
    auto header = BuildHeader();
    auto count = ui::MakePlainLabel(allocator_, shaper_, CountText.Format({{"SocketCount", 0u}}),
                                    ui::NormalFontSize);
    if (!column || !line || !header || !count) {
        return PanelResult::Failure(!column   ? column.Error()
                                    : !line   ? line.Error()
                                    : !header ? header.Error()
                                              : count.Error());
    }

    count_ = Move(count.Value());
    ui::StackPanel& parts = *column.Value();
    auto ready = BuildSearch();
    if (ready) {
        ready = parts.TryAddSlot(search_, {.before = SearchGap, .after = SearchGap});
    }

    if (ready) {
        ready = parts.TryAddSlot(header.Value(), {});
    }

    if (ready) {
        ready = line.Value()->SetThickness(LineThickness);
    }

    if (ready) {
        ready = parts.TryAddSlot(line.Value(), {});
    }

    if (ready) {
        ready = parts.TryAddSlot(list_, {.rule = ui::StackSizeRule::Fill});
    }

    if (ready) {
        ready = parts.TryAddSlot(count_,
                                 {.before = TextGap, .after = TextGap, .crossBefore = TextInset});
    }

    return ready ? PanelResult::Success(Move(column.Value())) : PanelResult::Failure(ready.Error());
}

Result<void> SocketManagerPanel::BuildSearch() noexcept {
    auto search = SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!search) {
        return Result<void>::Failure(search.Error());
    }

    search_ = Move(search.Value());
    return search_->Initialize({.onTextChanged = Delegate<void(StringView)>::CreateLambda(
                                    [this](StringView text) noexcept { ApplyFilter(text); })});
}

Result<SharedPtr<ui::Element>> SocketManagerPanel::BuildHeader() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    auto label = ui::MakeStyledLabel(allocator_, shaper_, Text(HeaderText),
                                     {.typeface = ui::Typeface::Bold, .size = ui::NormalFontSize});
    auto button = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, shaper_);
    if (!line || !label || !button) {
        return ElementResult::Failure(!line    ? line.Error()
                                      : !label ? label.Error()
                                               : button.Error());
    }

    auto ready = button.Value()->Initialize(
        {.kind = ui::ActionButtonKind::Positive,
         .icon = ui::icons::Plus,
         .onClicked = Delegate<void()>::CreateLambda([this]() noexcept { CreateSocket(); })});
    if (ready) {
        ready = ui::SetTextToolTip(*button.Value(), allocator_, shaper_, Text(CreateToolTipText));
    }

    if (ready) {
        ready = line.Value()->TryAddSlot(label.Value(), {.rule = ui::StackSizeRule::Fill,
                                                         .before = TextInset,
                                                         .crossBefore = TextGap,
                                                         .crossAfter = TextGap,
                                                         .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = line.Value()->TryAddSlot(button.Value(), {.alignment = ui::StackAlignment::Center});
    }

    // 읽기 전용이 바뀌는 것은 상태의 알림이 아니라 프레임마다 묻는다.
    if (ready) {
        ready = button.Value()->BindVisibility(
            Delegate<ui::Visibility()>::CreateLambda([this]() noexcept {
                return editing_ && editing_->CanEdit() ? ui::Visibility::Visible
                                                       : ui::Visibility::Collapsed;
            }));
    }

    create_ = Move(button.Value());
    return ready ? ElementResult::Success(Move(line.Value()))
                 : ElementResult::Failure(ready.Error());
}

Result<void> SocketManagerPanel::BuildDetails(const SharedPtr<ui::Element>& details) noexcept {
    auto switcher = SharedPtr<ui::Switcher>::TryMake(allocator_, allocator_);
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto hint = ui::MakePlainLabel(allocator_, shaper_, Text(NoSelectionText), ui::NormalFontSize);
    if (!switcher || !frame || !hint) {
        return Result<void>::Failure(!switcher ? switcher.Error()
                                     : !frame  ? frame.Error()
                                               : hint.Error());
    }

    ui::Brush none;
    none.mode = ui::BrushMode::None;
    auto ready = frame.Value()->Construct({.content = hint.Value(),
                                           .brush = none,
                                           .horizontalAlignment = ui::StackAlignment::Center,
                                           .verticalAlignment = ui::StackAlignment::Center});
    if (ready) {
        ready = switcher.Value()->TryAddChild(frame.Value());
    }

    if (ready) {
        ready = switcher.Value()->TryAddChild(details);
    }

    switcher_ = Move(switcher.Value());
    return ready;
}

void SocketManagerPanel::ApplyFilter(StringView text) noexcept {
    if (auto set = list_->SetFilter(text); !set) {
        Log::Warning(LogEditorMesh, "The socket filter could not be applied: {Error}",
                     ErrorCodeName(set.Error()));
    }
}

void SocketManagerPanel::Sync() noexcept {
    // 새로 만들거나 이름을 바꾼 소켓이 걸러졌으면 보이게 한다. 비운 거르기는 고른 것을 바꾸지
    // 않으므로 다시 불리지 않는다.
    if (list_->HidesSelection()) {
        if (auto cleared = search_->SetText({}); !cleared) {
            Log::Warning(LogEditorMesh, "The socket filter could not be cleared: {Error}",
                         ErrorCodeName(cleared.Error()));
        }

        ApplyFilter({});
    } else {
        list_->Sync();
    }

    const SocketViewState& state = editing_->State();
    auto ready = switcher_->SetActiveIndex(state.Selected().IsEmpty() ? HintPage : DetailsPage);
    if (ready) {
        ready = ui::BindPlainLabel(
            *count_, shaper_,
            CountText.Format({{"SocketCount", static_cast<uint32>(state.Entries().Size())}}),
            ui::NormalFontSize);
    }

    if (!ready) {
        Log::Warning(LogEditorMesh, "The socket manager could not show its state: {Error}",
                     ErrorCodeName(ready.Error()));
    }

    onSynced_.ExecuteIfBound();
}

void SocketManagerPanel::CreateSocket() noexcept {
    // 실패는 편집이 알린다.
    if (!editing_->Create()) {
        return;
    }

    const Span<const uint32> created = editing_->State().Selected();
    if (!created.IsEmpty()) {
        list_->BeginRename(created[created.Size() - 1], list_->InputUser());
    }
}

Vec2 SocketManagerPanel::ComputeDesiredSize(float scale) const noexcept {
    return splitter_ ? splitter_->ComputeDesiredSize(scale) : Vec2{};
}

Result<void> SocketManagerPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return splitter_ ? splitter_->ArrangeIfNeeded(
                           geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                     : Result<void>::Success();
}

SocketList* SocketManagerPanel::List() const noexcept {
    return list_.Get();
}

ui::SearchBox* SocketManagerPanel::Search() const noexcept {
    return search_.Get();
}

ui::ActionButton* SocketManagerPanel::CreateButton() const noexcept {
    return create_.Get();
}

ui::TextLabel* SocketManagerPanel::CountLabel() const noexcept {
    return count_.Get();
}

ui::Switcher* SocketManagerPanel::DetailsSwitcher() const noexcept {
    return switcher_.Get();
}

} // namespace rocks::editor

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPoseWatchList.h"

#include "../../EditorAnimationLog.h"
#include "AnimationGraphPoseWatchEye.h"
#include "AnimationGraphPoseWatching.h"
#include "AnimationGraphPoseWatchRow.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorFramework/Commands/CommandMenuItems.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphNameOrder.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/HeaderColumnArgs.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace animation_graph_pose_watch_list {

constexpr TextLiteral VisibleColumnText =
    Loc("AnimationGraphEditor.PoseWatch.Column.Visible", "Visibility");
constexpr TextLiteral VisibleColumnToolTip =
    Loc("AnimationGraphEditor.PoseWatch.Column.VisibleToolTip",
        "Whether the pose is drawn in the viewport.");
constexpr TextLiteral ColorColumnToolTip =
    Loc("AnimationGraphEditor.PoseWatch.Column.ColorToolTip", "The color of the drawn pose.");
constexpr TextLiteral NameColumnText =
    Loc("AnimationGraphEditor.PoseWatch.Column.Name", "Pose Watch");
constexpr TextLiteral GraphColumnText = Loc("AnimationGraphEditor.PoseWatch.Column.Graph", "Graph");
constexpr TextLiteral EmptyText =
    Loc("AnimationGraphEditor.PoseWatch.Empty",
        "Right-click a pose node in the graph and choose Toggle Pose Watch",
        {.note = "Shown in the empty Pose Watch tab. Toggle Pose Watch is the name of a menu "
                 "command."});
constexpr TextLiteral NoMatchText =
    Loc("AnimationGraphEditor.PoseWatch.NoMatch", "No matching pose watches");
constexpr TextLiteral GoToNodeText = Loc("AnimationGraphEditor.PoseWatch.GoToNode", "Go to Node");
constexpr TextLiteral GoToNodeToolTip =
    Loc("AnimationGraphEditor.PoseWatch.GoToNodeToolTip", "Opens the graph and shows the node.");
constexpr TextLiteral ShowText = Loc("AnimationGraphEditor.PoseWatch.Show", "Show");
constexpr TextLiteral ShowToolTip =
    Loc("AnimationGraphEditor.PoseWatch.ShowToolTip", "Draws the selected poses in the viewport.");
constexpr TextLiteral HideText = Loc("AnimationGraphEditor.PoseWatch.Hide", "Hide");
constexpr TextLiteral HideToolTip =
    Loc("AnimationGraphEditor.PoseWatch.HideToolTip",
        "Stops drawing the selected poses. The nodes stay in the list.");
constexpr TextLiteral DeleteText =
    Loc("AnimationGraphEditor.PoseWatch.Delete", "Delete Pose Watch");
constexpr TextLiteral DeleteToolTip =
    Loc("AnimationGraphEditor.PoseWatch.DeleteToolTip",
        "Stops watching the selected poses. The nodes are not changed.");

constexpr float VisibleColumnWidth = 28.0f;
constexpr float ColorColumnWidth = 40.0f;
// 빈 글의 좌우 여백이다.
constexpr float EmptyInset = 8.0f;

void WarnList(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogEditorAnimation, "The pose watch list could not {Action} ({Error})", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace animation_graph_pose_watch_list

AnimationGraphPoseWatchList::AnimationGraphPoseWatchList(Allocator& allocator) noexcept
    : ui::Element(allocator), allocator_(allocator), searchWords_(allocator), shown_(allocator) {
}

AnimationGraphPoseWatchList::~AnimationGraphPoseWatchList() noexcept {
    if (header_) {
        header_->SetOnColumnsChanged({});
    }

    if (contextMenu_) {
        contextMenu_->DisconnectMenu();
    }
}

// --- 짓기 ---

Result<void> AnimationGraphPoseWatchList::Initialize(Args&& args) noexcept {
    if (list_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.watching || !args.shaper || args.generic == nullptr || args.bindings == nullptr ||
        !args.reveal.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    auto list = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_,
                                                 static_cast<ui::TableRowSource&>(*this));
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    Result<void> ready = BuildHeader();
    ready = ready ? list.Value()->SetRowHeight(AnimationGraphPoseWatchRowHeight) : Move(ready);
    ready = ready ? TryAddChild(list.Value()) : Move(ready);
    ready = ready ? BuildEmptyLabel() : Move(ready);
    ready = ready ? BuildContextMenu() : Move(ready);
    ready = ready ? BuildCommands() : Move(ready);
    if (ready) {
        list_ = Move(list.Value());
        // 탭을 열기 전에 켠 것은 새것이 아니다.
        newest_ = NewestOrder();
        // 스크롤 막대의 칸만큼 머리글 줄의 오른쪽을 비운다.
        list_->SetHeaderRow(header_);
        list_->SetSelectionMode(ui::ListSelectionMode::Multi);
        list_->SetOnItemDoubleClicked(
            Delegate<void(uint64)>::CreateRaw(this, &AnimationGraphPoseWatchList::GoTo));
    }

    return ready;
}

Result<void> AnimationGraphPoseWatchList::BuildHeader() noexcept {
    using namespace animation_graph_pose_watch_list;
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, args_.shaper);
    auto eye = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!header || !eye) {
        return Result<void>::Failure(!header ? header.Error() : eye.Error());
    }

    eye.Value()->SetDesiredSize(ui::icons::Icon16);
    Result<void> ready = eye.Value()->SetStyleBrush(
        ui::StyleBrush::SvgForeground(AnimationGraphPoseWatchEyeImage(true), ui::icons::Icon16));
    // AnimationGraphPoseWatch…Column의 차례다.
    const ui::HeaderColumnArgs columns[] = {
        {.id = "Visible",
         .label = Text(VisibleColumnText),
         .toolTip = Text(VisibleColumnToolTip),
         .sizing = ui::HeaderColumnSizing::Fixed,
         .width = VisibleColumnWidth,
         .sortable = false,
         .hideable = false,
         .content = SharedPtr<ui::Element>(eye.Value())},
        {.id = "Color",
         .toolTip = Text(ColorColumnToolTip),
         .sizing = ui::HeaderColumnSizing::Fixed,
         .width = ColorColumnWidth,
         .sortable = false,
         .hideable = false},
        {.id = "Name", .label = Text(NameColumnText), .sortable = false, .hideable = false},
        {.id = "Graph", .label = Text(GraphColumnText), .sortable = false, .hideable = false},
    };
    ready = ready ? header.Value()->Initialize(ui::NormalFontSize) : Move(ready);
    for (const ui::HeaderColumnArgs& column : columns) {
        if (ready) {
            const auto added = header.Value()->AddColumn(column);
            ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        }
    }

    ready = ready ? TryAddChild(header.Value()) : Move(ready);
    if (ready) {
        header_ = Move(header.Value());
        header_->SetOnColumnsChanged(Delegate<void()>::CreateLambda([this]() noexcept {
            ForEachRow(
                [](AnimationGraphPoseWatchRow& row) noexcept { row.InvalidateArrangement(); });
        }));
    }

    return ready;
}

Result<void> AnimationGraphPoseWatchList::BuildEmptyLabel() noexcept {
    auto label =
        ui::MakePlainLabel(allocator_, args_.shaper,
                           Text(animation_graph_pose_watch_list::EmptyText), ui::NormalFontSize);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    // 좁은 탭에서도 다 읽히게 줄을 바꾼다.
    Result<void> ready = label.Value()->SetLayoutOptions(0, text::TextAlignment::Center, true);
    ready = ready ? TryAddChild(label.Value()) : Move(ready);
    if (ready) {
        empty_ = Move(label.Value());
        empty_->SetVisibility(ui::Visibility::HitTestInvisible);
    }

    return ready;
}

Result<void> AnimationGraphPoseWatchList::BuildContextMenu() noexcept {
    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!menu) {
        return Result<void>::Failure(menu.Error());
    }

    menu.Value()->SetMenuFactory(ui::MenuAnchor::MenuFactory::CreateRaw(
        this, &AnimationGraphPoseWatchList::MakeContextMenu));
    Result<void> added = TryAddChild(menu.Value());
    if (added) {
        contextMenu_ = Move(menu.Value());
    }

    return added;
}

Result<void> AnimationGraphPoseWatchList::BuildCommands() noexcept {
    auto commands = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *args_.generic,
                                                        *args_.bindings);
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    Result<void> mapped = commands.Value()->Map(
        GenericDeleteCommand,
        {.execute = Delegate<void()>::CreateRaw(this, &AnimationGraphPoseWatchList::DeleteSelected),
         .canExecute =
             Delegate<bool()>::CreateRaw(this, &AnimationGraphPoseWatchList::HasSelection)});
    if (mapped) {
        commands_ = Move(commands.Value());
    }

    return mapped;
}

void AnimationGraphPoseWatchList::Release() noexcept {
    isReleased_ = true;
    if (contextMenu_) {
        contextMenu_->Close();
    }

    // 명령 셋은 셸의 것이다.
    commands_.Reset();
    args_.generic = nullptr;
    args_.bindings = nullptr;
    args_.reveal = {};
    Sync();
}

// --- 보일 줄 ---

bool AnimationGraphPoseWatchList::Matches(StringView name) const noexcept {
    return searchWords_.IsEmpty() || name.Contains(searchWords_[0].View());
}

Result<void> AnimationGraphPoseWatchList::CollectShown(Array<Shown>& out) const noexcept {
    const AnimationGraphPoseWatching& watching = Watching();
    if (isReleased_) {
        return Result<void>::Success();
    }

    for (const AnimationGraphPoseWatch& watch : watching.Watches().Items()) {
        const AnimationGraphPoseWatchName* const name = watching.Names().Find(watch.node);
        if (watch.isTemporary || name == nullptr ||
            (!Matches(name->name.View()) && !Matches(name->graphName.View()))) {
            continue;
        }

        if (auto added = out.TryPushBack({.key = watch.order, .node = watch.node}); !added) {
            return added;
        }
    }

    algo::Sort(out.View(), [&watching](const Shown& left, const Shown& right) noexcept {
        const int32 order =
            nodegraph::CompareNameText(watching.Names().Find(left.node)->name.View(),
                                       watching.Names().Find(right.node)->name.View());
        return order != 0 ? order < 0 : left.key < right.key;
    });
    return Result<void>::Success();
}

void AnimationGraphPoseWatchList::Sync() noexcept {
    using namespace animation_graph_pose_watch_list;
    if (!list_) {
        return;
    }

    Array<Shown> next(allocator_);
    if (auto collected = CollectShown(next); !collected) {
        WarnList(collected, "read the pose watches");
        return;
    }

    bool isSame = next.Size() == shown_.Size();
    for (usize index = 0; isSame && index < next.Size(); ++index) {
        isSame = next[index].key == shown_[index].key;
    }

    shown_ = Move(next);
    if (!isSame) {
        // 같은 것의 행은 남는다. 열어 둔 색 고르기가 이어진다.
        list_->RefreshItems();
        empty_->SetVisibility(shown_.IsEmpty() ? ui::Visibility::HitTestInvisible
                                               : ui::Visibility::Collapsed);
        InvalidateLayout();
    }

    if (shown_.IsEmpty()) {
        bool hasLasting = false;
        for (const AnimationGraphPoseWatch& watch : Watching().Watches().Items()) {
            hasLasting = hasLasting || (!watch.isTemporary && watch.isPresent);
        }

        WarnList(ShowEmptyText(hasLasting ? NoMatchText : EmptyText), "show its hint");
    }

    WarnList(SelectNew(), "select the new pose watch");
    ForEachRow([this](AnimationGraphPoseWatchRow& row) noexcept {
        row.CloseStaleColor();
        // 사라진 것의 행은 목록이 다음 배치에 거둔다.
        if (WatchOf(row.Item().key) != nullptr) {
            WarnList(row.Bind(row.Item()), "show a pose watch");
        }
    });
}

Result<void> AnimationGraphPoseWatchList::ShowEmptyText(const TextLiteral& text) noexcept {
    // 글이 그대로면 레이블이 다시 셰이핑하지 않는다.
    return ui::BindPlainLabel(*empty_, args_.shaper, Text(text), ui::NormalFontSize);
}

uint64 AnimationGraphPoseWatchList::NewestOrder() const noexcept {
    uint64 newest = 0;
    if (isReleased_) {
        return newest;
    }

    const AnimationGraphPoseWatching& watching = Watching();
    for (const AnimationGraphPoseWatch& watch : watching.Watches().Items()) {
        if (!watch.isTemporary && watching.Names().Find(watch.node) != nullptr) {
            newest = math::Max(newest, watch.order);
        }
    }

    return newest;
}

Result<void> AnimationGraphPoseWatchList::SelectNew() noexcept {
    // 찾는 글에 걸러진 것도 본 것이다. 글을 지울 때 사용자가 고른 줄을 풀지 않는다.
    const uint64 seen = newest_;
    newest_ = math::Max(seen, NewestOrder());
    Optional<uint32> first;
    for (uint32 index = 0; index < shown_.Size(); ++index) {
        const uint64 key = shown_[index].key;
        if (key <= seen) {
            continue;
        }

        if (!first) {
            first = index;
            list_->ClearSelection();
        }

        if (auto selected = list_->SetItemSelection(key, true); !selected) {
            return selected;
        }
    }

    return first ? list_->ScrollIndexIntoView(*first) : Result<void>::Success();
}

Result<void> AnimationGraphPoseWatchList::SetSearchText(StringView text) noexcept {
    Array<String> next(allocator_);
    if (const StringView trimmed = text.TrimAscii(); !trimmed.IsEmpty()) {
        String word(allocator_);
        Result<void> copied = word.TryAssign(trimmed);
        copied = copied ? next.TryPushBack(Move(word)) : Move(copied);
        if (!copied) {
            return copied;
        }
    }

    searchWords_ = Move(next);
    Sync();
    return Result<void>::Success();
}

const AnimationGraphPoseWatch* AnimationGraphPoseWatchList::WatchOf(uint64 key) const noexcept {
    const Optional<uint32> index = FindRootIndex(key);
    return index ? Watching().Watches().Find(shown_[*index].node) : nullptr;
}

template <class Fn>
void AnimationGraphPoseWatchList::ForEachRow(Fn&& fn) const noexcept {
    for (usize index = 0; list_ && index < list_->RowCount(); ++index) {
        if (auto* const row = ui::ElementCast<AnimationGraphPoseWatchRow>(list_->ChildAt(index))) {
            fn(*row);
        }
    }
}

AnimationGraphPoseWatchRow* AnimationGraphPoseWatchList::FindRow(Guid node) const noexcept {
    AnimationGraphPoseWatchRow* found = nullptr;
    ForEachRow([&](AnimationGraphPoseWatchRow& row) noexcept {
        if (row.Node() == node && WatchOf(row.Item().key) != nullptr) {
            found = &row;
        }
    });
    return found;
}

// --- 고른 줄에 하는 것 ---

Result<void> AnimationGraphPoseWatchList::CollectSelected(Array<Guid>& out) const noexcept {
    for (const Shown& shown : shown_) {
        if (!list_->IsSelected(shown.key)) {
            continue;
        }

        if (auto added = out.TryPushBack(Guid(shown.node)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool AnimationGraphPoseWatchList::HasSelection() const noexcept {
    for (const Shown& shown : shown_) {
        if (list_->IsSelected(shown.key)) {
            return true;
        }
    }

    return false;
}

bool AnimationGraphPoseWatchList::IsEverySelectedVisible() const noexcept {
    for (const Shown& shown : shown_) {
        const AnimationGraphPoseWatch* const watch = Watching().Watches().Find(shown.node);
        if (list_->IsSelected(shown.key) && watch != nullptr && !watch->isVisible) {
            return false;
        }
    }

    return true;
}

void AnimationGraphPoseWatchList::GoTo(uint64 key) noexcept {
    const Optional<uint32> index = FindRootIndex(key);
    const AnimationGraphPoseWatchName* const name =
        index ? Watching().Names().Find(shown_[*index].node) : nullptr;
    if (name != nullptr && args_.reveal.IsBound()) {
        // 옮기는 동안 이름을 다시 읽을 수 있어 옮겨 적는다.
        const Guid graph = name->graph;
        const Guid node = name->node;
        args_.reveal.Execute(graph, node);
    }
}

void AnimationGraphPoseWatchList::GoToSelected() noexcept {
    // 여럿이면 맨 위의 것이다.
    for (const Shown& shown : shown_) {
        if (list_->IsSelected(shown.key)) {
            GoTo(shown.key);
            return;
        }
    }
}

void AnimationGraphPoseWatchList::ToggleSelectedVisible() noexcept {
    const bool isVisible = !IsEverySelectedVisible();
    for (const Shown& shown : shown_) {
        if (list_->IsSelected(shown.key)) {
            Watching().SetVisible(shown.node, isVisible);
        }
    }
}

void AnimationGraphPoseWatchList::DeleteSelected() noexcept {
    Array<Guid> selected(allocator_);
    if (auto collected = CollectSelected(selected); !collected) {
        animation_graph_pose_watch_list::WarnList(collected, "delete the pose watches");
        return;
    }

    const Array<Guid>& nodes = selected;
    Watching().Remove(nodes.View());
}

// --- 메뉴와 키 ---

Result<SharedPtr<ui::Element>> AnimationGraphPoseWatchList::MakeContextMenu() noexcept {
    using namespace animation_graph_pose_watch_list;
    using Made = Result<SharedPtr<ui::Element>>;
    using List = AnimationGraphPoseWatchList;
    auto context = ui::MenuContext::ForElement(allocator_, *this, args_.shaper, *contextMenu_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    const bool hides = IsEverySelectedVisible();
    ui::MenuBuilder menu(context.Value(), contextMenu_.Get());
    menu.AddEntry(Text(GoToNodeText),
                  {.execute = Delegate<void()>::CreateRaw(this, &List::GoToSelected),
                   .toolTip = Text(GoToNodeToolTip)});
    menu.AddEntry(Text(hides ? HideText : ShowText),
                  {.execute = Delegate<void()>::CreateRaw(this, &List::ToggleSelectedVisible),
                   .toolTip = Text(hides ? HideToolTip : ShowToolTip)});
    menu.AddSeparator();
    menu.AddEntry(Text(DeleteText),
                  {.execute = Delegate<void()>::CreateRaw(this, &List::DeleteSelected),
                   .toolTip = Text(DeleteToolTip)},
                  commands_ ? CommandShortcut(*commands_, GenericDeleteCommand) : ui::KeyChord{});
    auto panel = menu.MakePanel();
    return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                 : Made::Failure(panel.Error());
}

ui::KeyReply AnimationGraphPoseWatchList::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    if (!commands_ || key.input.type != input::InputEventType::KeyDown || !HasSelection()) {
        return Element::OnKeyEvent(key);
    }

    const bool isPlain =
        !key.chord.control && !key.chord.shift && !key.chord.alt && !key.input.repeat;
    if (key.chord.key == input::Key::Enter && isPlain) {
        GoToSelected();
        return ui::KeyReply::Handled();
    }

    if (key.chord.key == input::Key::Space && isPlain) {
        ToggleSelectedVisible();
        return ui::KeyReply::Handled();
    }

    return commands_->Process(key.chord, key.input.repeat) ? ui::KeyReply::Handled()
                                                           : Element::OnKeyEvent(key);
}

ui::PointerReply
AnimationGraphPoseWatchList::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    using namespace animation_graph_pose_watch_list;
    if (!commands_ || event.source != ui::PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != ui::PointerEventType::Down && event.type != ui::PointerEventType::Up)) {
        return Element::OnPointerEvent(event);
    }

    if (event.type == ui::PointerEventType::Down) {
        return {.handled = true};
    }

    // 고르지 않은 행이면 그것만 고른다. 고른 행이면 여럿을 그대로 둔다. 빈 자리에는 메뉴가 없다.
    uint64 hit = 0;
    ForEachRow([&](const AnimationGraphPoseWatchRow& row) noexcept {
        if (row.GetGeometry().Contains(event.position)) {
            hit = row.Item().key;
        }
    });
    if (WatchOf(hit) == nullptr) {
        return {.handled = true};
    }

    if (!list_->IsSelected(hit)) {
        list_->ClearSelection();
        WarnList(list_->SetItemSelection(hit, true), "select the row under the pointer");
    }

    ui::AffineTransform2D inverse;
    if (GetGeometry().render.TryInverse(inverse)) {
        WarnList(contextMenu_->OpenAt(inverse.Apply(event.position), event.userId,
                                      ui::FocusCause::Pointer),
                 "open its menu");
    }

    return {.handled = true};
}

// --- 배치 ---

Vec2 AnimationGraphPoseWatchList::ComputeDesiredSize(float) const noexcept {
    // 남는 자리를 채우고 안에서 스크롤한다.
    return {};
}

Result<void> AnimationGraphPoseWatchList::Arrange(const ui::Geometry& geometry) noexcept {
    using namespace animation_graph_pose_watch_list;
    SetGeometry(geometry);
    if (!list_) {
        return Result<void>::Success();
    }

    // 메뉴의 자리는 열 때 준 점이다(크기 없는 anchor).
    Result<void> placed =
        contextMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}));
    // 열의 자리는 머리글 줄을 놓은 뒤에 정해지므로 행보다 먼저 놓는다.
    const float top = math::Min(header_->GetDesiredSize().y, geometry.size.y);
    const Vec2 rest{geometry.size.x, geometry.size.y - top};
    if (placed) {
        placed = header_->ArrangeIfNeeded(
            geometry.MakeChild({geometry.size.x, top}, {1, 0, 0, 1, 0, 0}, {}, {}));
    }

    if (placed) {
        placed = list_->ArrangeIfNeeded(geometry.MakeChild(rest, {1, 0, 0, 1, 0, top}, {}, {}));
    }

    if (!placed || empty_->GetVisibility() == ui::Visibility::Collapsed) {
        return placed;
    }

    const float width = math::Max(0.0f, rest.x - EmptyInset * 2.0f);
    const Vec2 size{width, math::Min(empty_->MeasureText(width).y, rest.y)};
    return empty_->ArrangeIfNeeded(
        geometry.MakeChild(size, {1, 0, 0, 1, EmptyInset, top + (rest.y - size.y) * 0.5f}, {}, {}));
}

// --- 행 소스 ---

uint32 AnimationGraphPoseWatchList::RootCount() const noexcept {
    return static_cast<uint32>(shown_.Size());
}

uint64 AnimationGraphPoseWatchList::RootKey(uint32 index) const noexcept {
    return shown_[index].key;
}

Optional<uint32> AnimationGraphPoseWatchList::FindRootIndex(uint64 key) const noexcept {
    for (uint32 index = 0; index < shown_.Size(); ++index) {
        if (shown_[index].key == key) {
            return index;
        }
    }

    return {};
}

Result<SharedPtr<ui::Element>>
AnimationGraphPoseWatchList::CreateRow(Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto row = SharedPtr<AnimationGraphPoseWatchRow>::TryMake(allocator, allocator, *this);
    if (!row) {
        return Made::Failure(row.Error());
    }

    const Result<void> ready = row.Value()->Initialize();
    return ready ? Made::Success(Move(row.Value())) : Made::Failure(ready.Error());
}

Result<void> AnimationGraphPoseWatchList::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return static_cast<AnimationGraphPoseWatchRow&>(row).Bind(item);
}

ui::HeaderRow* AnimationGraphPoseWatchList::Header() const noexcept {
    return header_.Get();
}

ui::ListView* AnimationGraphPoseWatchList::List() const noexcept {
    return list_.Get();
}

ui::MenuAnchor* AnimationGraphPoseWatchList::ContextMenu() const noexcept {
    return contextMenu_.Get();
}

ui::TextLabel* AnimationGraphPoseWatchList::EmptyLabel() const noexcept {
    return empty_.Get();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

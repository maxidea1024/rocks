#include "OutlinerPage.h"
#include "GalleryMenu.h"

#include <UiFramework/Docking/DockManager.h>

#include "../DemoTextShaper.h"

#include <Core/Text/StringBuilder.h>
#include <PlatformWindow/Clipboard.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::ui::gallery {

namespace {

constexpr float RowHeight = 23;
constexpr float Indent = 14;
constexpr StackSlot EyeColumn{
    .minSize = 30, .maxSize = 30, .mainAlignment = StackAlignment::Center};
constexpr auto VisibleIcon = VectorImageKey::FromPath("Outliner/Visible");
constexpr auto HiddenIcon = VectorImageKey::FromPath("Outliner/Hidden");
constexpr auto ExpandedIcon = VectorImageKey::FromPath("Outliner/Expanded");
constexpr auto CollapsedIcon = VectorImageKey::FromPath("Outliner/Collapsed");
constexpr Vec2 EyeSize{16, 16};
constexpr Vec2 ArrowSize{14, 14};
constexpr auto OpenFolder = VectorImageKey::FromPath("Common/FolderOpen");

struct ItemClass {
    StringView name;
    VectorImageKey icon;
    ThemeSlot tint;
};

constexpr ItemClass World{"World", VectorImageKey::FromPath("Outliner/World"),
                          ThemeSlot::AccentBlue};
constexpr ItemClass Folder{"Folder", VectorImageKey::FromPath("Common/Folder"),
                           ThemeSlot::AccentFolder};
constexpr ItemClass Mesh{"StaticMeshActor", VectorImageKey::FromPath("Outliner/Mesh"),
                         ThemeSlot::AccentBlue};
constexpr ItemClass Sun{"DirectionalLight", VectorImageKey::FromPath("Outliner/Light"),
                        ThemeSlot::AccentYellow};
constexpr ItemClass Lamp{"PointLight", Sun.icon, ThemeSlot::AccentYellow};
constexpr ItemClass Spawn{"PlayerStart", VectorImageKey::FromPath("Outliner/PlayerStart"),
                          ThemeSlot::AccentGreen};
constexpr ItemClass Camera{"CameraActor", VectorImageKey::FromPath("Outliner/Camera"),
                           ThemeSlot::AccentPurple};

struct SceneItem {
    uint32 depth;
    StringView label;
    const ItemClass& type;
};

constexpr ItemClass StateNode{"State", VectorImageKey::FromPath("Outliner/Node"),
                              ThemeSlot::Foreground};
constexpr SceneItem Scene[] = {
    {0, "Main", World},
    {1, "Player", Spawn},
    {2, "Mannequin", Mesh},
    {2, "CollisionShape3D", Mesh},
    {2, "StateMachine", StateNode},
    {3, "Move", StateNode},
    {4, "Idle", StateNode},
    {4, "Air", StateNode},
    {4, "Run", StateNode},
    {2, "CameraRig", StateNode},
    {3, "Camera3D", Camera},
    {1, "Enemy", Spawn},
    {2, "CollisionShape3D", Mesh},
    {1, "Environment", Folder},
    {2, "Lighthouse", Mesh},
    {3, "Beacon Light", Lamp},
    {1, "CanvasLayer", Folder},
    {2, "UI", StateNode},
};
constexpr uint32 SeedCount = sizeof(Scene) / sizeof(Scene[0]);
constexpr uint32 NoParent = NumericLimits<uint32>::Max();

ElementChild Icon(VectorImageKey key, float size, ThemeSlot tint) noexcept {
    const Vec2 extent{size, size};
    return Make<Frame>({.brush = Brush::Vector(key, extent, DefaultThemeColors().Get(tint)),
                        .desiredSize = extent});
}

ElementChild IconButton(ElementChild icon) noexcept {
    auto style = SimpleButtonStyle();
    style.normalPadding = {};
    style.pressedPadding = {};
    return Make<Button>({.content = Move(icon),
                         .style = style,
                         .horizontalAlignment = StackAlignment::Center,
                         .verticalAlignment = StackAlignment::Center,
                         .focusable = false});
}

// Build a row's controls once and update them when the virtualized view reuses the row.
class OutlinerRow final : public Frame {
public:
    explicit OutlinerRow(Allocator& allocator) noexcept : Frame(allocator) {
    }

    Result<void> Initialize(GalleryContext& context) noexcept {
        ElementBuildScope scope(context.allocator);
        auto name = MakeText(context, {});
        auto eye = Build<Frame>({.desiredSize = EyeSize});
        auto caret = Build<Frame>({.desiredSize = ArrowSize});
        auto script = Build<Frame>({.desiredSize = Vec2{14, 14}});
        auto linked = Build<Frame>({.desiredSize = Vec2{14, 14}});
        auto symbol = Build<Frame>({.desiredSize = Vec2{16, 16}});
        if (auto error = FirstError(name, eye, caret, symbol, script, linked);
            error != ErrorCode::None) {
            return Result<void>::Failure(error);
        }

        name_ = name.Value();
        eye_ = eye.Value().AsSharedPtr();
        caret_ = caret.Value().AsSharedPtr();
        symbol_ = symbol.Value().AsSharedPtr();
        script_ = script.Value().AsSharedPtr();
        linked_ = linked.Value().AsSharedPtr();
        auto eyeButton = IconButton(eye_);
        auto arrowButton = IconButton(caret_);
        const StackPanel::SlotArgs slots[] = {
            {.align = StackAlignment::Center, .content = arrowButton},
            {.size = {.after = 5}, .align = StackAlignment::Center, .content = symbol_},
            {.size = Fill(1), .align = StackAlignment::Center, .content = name_},
            {.size = {.after = 4}, .align = StackAlignment::Center, .content = linked_},
            {.size = {.after = 4}, .align = StackAlignment::Center, .content = script_},
            {.size = EyeColumn, .align = StackAlignment::Center, .content = eyeButton},
        };
        auto strip = Build<HorizontalStack>({.slots = slots, .common = {.clipToBounds = true}});
        if (!strip) {
            return Result<void>::Failure(strip.Error());
        }

        strip_ = strip.Value().AsSharedPtr();
        eyeButton_ = static_cast<Button*>(eyeButton.element.Get());
        arrowButton_ = static_cast<Button*>(arrowButton.element.Get());
        return TryAddChild(strip_);
    }

    const Geometry& LabelGeometry() const noexcept {
        return name_->GetGeometry();
    }

    Result<void> BindItem(GalleryContext& context, TableItem item, const SceneItem& node,
                          bool branch, bool expanded, bool hidden, Delegate<void()>&& toggleEye,
                          Delegate<void()>&& toggleArrow) noexcept {
        eyeButton_->SetOnClicked(Move(toggleEye));
        arrowButton_->SetOnClicked(Move(toggleArrow));
        arrowButton_->SetVisibility(branch ? Visibility::Visible : Visibility::Hidden);
        const auto icon = (&node.type == &Folder && expanded) ? OpenFolder : node.type.icon;
        script_->SetVisibility((&node.type == &Spawn || &node.type == &StateNode)
                                   ? Visibility::HitTestInvisible
                                   : Visibility::Collapsed);
        linked_->SetVisibility((node.label == "Mannequin" || node.label == "CameraRig")
                                   ? Visibility::HitTestInvisible
                                   : Visibility::Collapsed);
        const auto error = FirstError(
            script_->SetStyleBrush(StyleBrush::Svg(VectorImageKey::FromPath("Common/File"),
                                                   {14, 14}, ThemeSlot::Foreground)),
            linked_->SetStyleBrush(StyleBrush::Svg(VectorImageKey::FromPath("Outliner/Link"),
                                                   {14, 14}, ThemeSlot::Foreground)),
            strip_->SetSlotLayout(*arrowButton_, {.minSize = 18,
                                                  .maxSize = 18,
                                                  .before = Indent * item.depth,
                                                  .alignment = StackAlignment::Center}),
            eye_->SetStyleBrush(
                StyleBrush::Svg(hidden ? HiddenIcon : VisibleIcon, EyeSize, ThemeSlot::Foreground)),
            caret_->SetStyleBrush(StyleBrush::Svg(expanded ? ExpandedIcon : CollapsedIcon,
                                                  ArrowSize, ThemeSlot::Foreground)),
            symbol_->SetStyleBrush(StyleBrush::Svg(icon, {16, 16}, node.type.tint)),
            name_->SetRenderOpacity(hidden ? 0.48f : 1.0f),
            context.text.SetText(*name_, node.label,
                                 &node.type == &World ? NormalBoldFont : NormalFont));
        return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
    }

private:
    SharedPtr<HorizontalStack> strip_;
    SharedPtr<TextLabel> name_;
    SharedPtr<Frame> eye_;
    SharedPtr<Frame> caret_;
    SharedPtr<Frame> symbol_;
    SharedPtr<Frame> script_;
    SharedPtr<Frame> linked_;
    Button* eyeButton_ = nullptr;
    Button* arrowButton_ = nullptr;
};

class SceneSource final : public TableRowSource {
public:
    SceneSource(GalleryContext& context, const SharedPtr<TextLabel>& status,
                const SharedPtr<TextLabel>& details) noexcept
        : context_(context), status_(status), details_(details), extra_(context.allocator),
          states_(context.allocator), seedNames_(context.allocator), query_(context.allocator) {
    }

    struct ExtraNode {
        uint32 depth, parent;
        const ItemClass* type;
        String label;
    };

    Result<void> Initialize() noexcept {
        for (uint32 i = 0; i < SeedCount; ++i) {
            if (auto r = seedNames_.TryEmplaceBack(context_.allocator); !r) {
                return Result<void>::Failure(r.Error());
            }
        }

        return states_.TryResize(SeedCount);
    }

    uint32 Count() const noexcept {
        return static_cast<uint32>(states_.Size());
    }

    SceneItem Node(uint32 key) const noexcept {
        if (key < SeedCount) {
            auto node = Scene[key];
            if (!seedNames_[key].IsEmpty()) {
                node.label = seedNames_[key].View();
            }

            return node;
        }

        const auto& node = extra_[key - SeedCount];
        return {node.depth, node.label.View(), *node.type};
    }

    Result<void> Rename(uint32 key, StringView name) noexcept {
        if (name.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const auto parent = ParentOf(key);
        for (uint32 i = 0; i < Count(); ++i) {
            if (i != key && ParentOf(i) == parent && Node(i).label == name) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        auto& destination = key < SeedCount ? seedNames_[key] : extra_[key - SeedCount].label;
        if (auto r = destination.TryAssign(name); !r) {
            return r;
        }
        StringBuilder<> info(context_.allocator);
        if (info.TryAppendFormat("{}   /   {}", Node(key).label, Node(key).type.name)) {
            (void)context_.text.SetText(*details_, info.View(), NormalFont);
        }

        return SetFilter(query_.View());
    }

    uint32 ParentOf(uint32 key) const noexcept {
        if (key >= SeedCount) {
            return extra_[key - SeedCount].parent;
        }

        for (uint32 i = key; i > 0; --i) {
            if (Scene[i - 1].depth < Scene[key].depth) {
                return i - 1;
            }
        }

        return NoParent;
    }

    bool IsActor(uint32 key) const noexcept {
        return &Node(key).type != &World && &Node(key).type != &Folder;
    }

    bool IsDescendant(uint32 key, uint32 ancestor) const noexcept {
        for (uint32 p = ParentOf(key); p != NoParent; p = ParentOf(p)) {
            if (p == ancestor) {
                return true;
            }
        }

        return false;
    }

    void ExpandBranches(bool expand) noexcept {
        if (auto tree = view_.Lock()) {
            for (uint32 i = 0; i < Count(); ++i) {
                if (ChildCount(i)) {
                    (void)SetExpanded(*tree, i, expand);
                }
            }
        }
    }

    void Add(const ItemClass& type, StringView stem) noexcept {
        auto tree = view_.Lock();
        if (!tree) {
            return;
        }

        const auto selection = tree->SelectedKey();
        const uint32 parent = selection ? static_cast<uint32>(*selection) : 0;
        StringBuilder<> label(context_.allocator);
        if (!label.TryAppendFormat("{} {}", stem, extra_.Size() + 1)) {
            return;
        }
        ExtraNode entry{Node(parent).depth + 1, parent, &type, String(context_.allocator)};
        if (!entry.label.TryAssign(label.View()) || !states_.TryReserve(Count() + 1) ||
            !extra_.TryPushBack(Move(entry))) {
            return;
        }

        (void)states_.TryEmplaceBack();
        states_[parent].expanded = true;
        (void)SetFilter(query_.View());
        (void)tree->SetItemSelection(Count() - 1, true);
    }

    uint32 RootCount() const noexcept override {
        return states_[0].included ? 1 : 0;
    }

    uint64 RootKey(uint32) const noexcept override {
        return 0;
    }

    uint32 ChildCount(uint64 parent) const noexcept override {
        uint32 count = 0;
        for (uint32 i = static_cast<uint32>(parent) + 1; i < Count(); ++i) {
            if (ParentOf(i) == parent && states_[i].included) {
                ++count;
            }
        }

        return count;
    }

    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override {
        for (uint32 i = static_cast<uint32>(parent) + 1; i < Count(); ++i) {
            if (ParentOf(i) == parent && states_[i].included && index-- == 0) {
                return i;
            }
        }

        return NoParent;
    }

    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override {
        auto row = SharedPtr<OutlinerRow>::TryMake(allocator, allocator);
        if (!row) {
            return Result<SharedPtr<Element>>::Failure(row.Error());
        }

        auto ready = row.Value()->Initialize(context_);
        return ready ? Result<SharedPtr<Element>>::Success(row.Value())
                     : Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    Result<void> BindRow(Element& row, TableItem item) noexcept override {
        const auto tree = view_.Lock();
        if (!tree) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        const auto key = static_cast<uint32>(item.key);
        return static_cast<OutlinerRow&>(row).BindItem(
            context_, item, Node(key), ChildCount(key) > 0, tree->IsExpanded(key), Hidden(key),
            Delegate<void()>::CreateLambda([this, view = view_, key]() noexcept {
                if (auto live = view.Lock()) {
                    ToggleVisibility(*live, key);
                }
            }),
            Delegate<void()>::CreateLambda([this, view = view_, key]() noexcept {
                if (auto live = view.Lock()) {
                    (void)SetExpanded(*live, key, !live->IsExpanded(key));
                }
            }));
    }

    void SetRowSelected(Element& row, TableItem item, bool selected) noexcept override {
        (void)item;
        const ThemeSlot background = ThemeSlot::Panel;
        (void)static_cast<Frame&>(row).SetStyleBrush(
            StyleBrush::Color(selected ? ThemeSlot::Select : background));
    }

    Result<void> SetFilter(StringView query) noexcept {
        if (query.Data() != query_.View().Data() && !query_.TryAssign(query)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        filtering_ = !query.IsEmpty();
        uint32 actors = 0;
        for (uint32 i = 0; i < Count(); ++i) {
            states_[i].included =
                !filtering_ || Node(i).label.Contains(query) || Node(i).type.name.Contains(query);
            const auto parent = ParentOf(i);
            if (parent != NoParent && states_[parent].included) {
                states_[i].included = true;
            }

            if (states_[i].included && IsActor(i)) {
                ++actors;
            }
        }

        // Keep the path to every match, including matches under collapsed folders.
        for (uint32 i = Count() - 1; i > 0; --i) {
            if (states_[i].included) {
                states_[ParentOf(i)].included = true;
            }
        }

        if (auto tree = view_.Lock()) {
            tree->Refresh();
            if (auto applied = ApplyExpansion(*tree); !applied) {
                return applied;
            }

            (void)tree->SetScrollOffset(0);
        }

        if (RootCount() == 0) {
            return context_.text.SetText(*status_, "No matching actors", SmallFont);
        }

        StringBuilder<> text(context_.allocator);
        auto formatted = text.TryAppendFormat("{} {}", actors, actors == 1 ? "actor" : "actors");
        return formatted ? context_.text.SetText(*status_, text.View(), SmallFont)
                         : Move(formatted);
    }

    Result<void> Attach(const SharedPtr<TreeView>& tree) noexcept {
        view_ = WeakPtr<TreeView>(tree);
        tree->SetOnSelectionChanged(Delegate<void()>::CreateLambda([this]() noexcept {
            auto view = view_.Lock();
            if (!view || !view->SelectedKey()) {
                return;
            }

            const auto key = static_cast<uint32>(*view->SelectedKey());
            StringBuilder<> description(context_.allocator);
            if (description.TryAppendFormat("{}   /   {}", Node(key).label, Node(key).type.name)) {
                (void)context_.text.SetText(*details_, description.View(), NormalFont);
            }
        }));
        return ApplyExpansion(*tree);
    }

    Result<SharedPtr<Element>> MakeMenu(uint32 key, MenuAnchor& anchor, Application& app) noexcept {
        auto context = SharedPtr<MenuContext>::TryMake(
            context_.allocator, context_.allocator, app,
            MenuLabelFactory::CreateLambda(
                [gallery = &context_](StringView label, const FontStyle& font) noexcept {
                    return MakeText(*gallery, label, font);
                }));
        auto tree = view_.Lock();
        if (!context || !tree) {
            return Result<SharedPtr<Element>>::Failure(context ? ErrorCode::NotReady
                                                               : context.Error());
        }

        context.Value()->SetRoot(&anchor);
        MenuBuilder menu(context.Value(), &anchor);
        const auto copy = [](StringView value) noexcept {
            return Delegate<void()>::CreateLambda(
                [value]() noexcept { (void)platform::WriteClipboardText(value); });
        };
        const bool hidden = Hidden(key);
        auto visibility = Delegate<void()>::CreateLambda(
            [this, tree, key]() noexcept { ToggleVisibility(*tree, key); });

        if (&Node(key).type == &World) {
            menu.BeginSection("World");
            const auto all = [this, tree](bool expand) noexcept {
                for (uint32 i = 0; i < Count(); ++i) {
                    if (ChildCount(i) > 0) {
                        (void)SetExpanded(*tree, i, expand);
                    }
                }
            };
            menu.AddEntry("Expand All", {.execute = Delegate<void()>::CreateLambda(
                                             [all]() noexcept { all(true); })});
            menu.AddEntry("Collapse All", {.execute = Delegate<void()>::CreateLambda(
                                               [all]() noexcept { all(false); })});
            menu.AddEntry(hidden ? "Show All Actors" : "Hide All Actors",
                          {.execute = Move(visibility)});
        } else if (&Node(key).type == &Folder) {
            menu.BeginSection("Folder");
            const bool expand = !tree->IsExpanded(key);
            menu.AddEntry(
                expand ? "Expand Folder" : "Collapse Folder",
                {.execute = Delegate<void()>::CreateLambda([this, tree, key, expand]() noexcept {
                     (void)SetExpanded(*tree, key, expand);
                 })});
            menu.AddEntry(hidden ? "Show Actors in Folder" : "Hide Actors in Folder",
                          {.execute = Move(visibility)});
            menu.AddEntry("Copy Folder Name", {.execute = copy(Node(key).label)});
        } else {
            menu.BeginSection("Actor");
            menu.AddEntry(hidden ? "Show Actor" : "Hide Actor", {.execute = Move(visibility)});
            menu.AddEntry("Copy Actor Label", {.execute = copy(Node(key).label)});
            menu.AddEntry("Copy Actor Type", {.execute = copy(Node(key).type.name)});
        }

        auto panel = menu.MakePanel();
        return panel ? Result<SharedPtr<Element>>::Success(panel.Value())
                     : Result<SharedPtr<Element>>::Failure(panel.Error());
    }

    bool NavigateBranch(uint32 user, input::Key arrow) noexcept {
        auto tree = view_.Lock();
        if (!tree || !tree->SelectedKey()) {
            return false;
        }

        const auto key = static_cast<uint32>(*tree->SelectedKey());
        const bool right = arrow == input::Key::Right;
        if (ChildCount(key) && tree->IsExpanded(key) != right) {
            return static_cast<bool>(SetExpanded(*tree, key, right));
        }

        const auto target = right ? (ChildCount(key) ? ChildKey(key, 0) : NoParent) : ParentOf(key);
        if (target == NoParent) {
            return true;
        }

        auto index = tree->FindIndex(target);
        return index && tree->NavigateToIndex(index.Value(), user);
    }

private:
    void ToggleVisibility(TreeView& tree, uint32 key) noexcept {
        const bool hide = !Hidden(key);
        states_[key].hidden = hide;
        if (!IsActor(key)) {
            for (uint32 i = key + 1; i < Count(); ++i) {
                if (IsDescendant(i, key)) {
                    states_[i].hidden = hide;
                }
            }
        }

        tree.Refresh();
    }

    Result<void> SetExpanded(TreeView& tree, uint32 key, bool expand) noexcept {
        auto result = tree.SetExpanded(key, expand);
        if (result && !filtering_) {
            states_[key].expanded = expand;
        }

        return result;
    }

    bool Hidden(uint32 key) const noexcept {
        if (IsActor(key)) {
            return states_[key].hidden;
        }

        for (uint32 i = key + 1; i < Count(); ++i) {
            if (IsDescendant(i, key) && IsActor(i) && !states_[i].hidden) {
                return false;
            }
        }

        return true;
    }

    Result<void> ApplyExpansion(TreeView& tree) const noexcept {
        for (uint32 i = 0; i < Count(); ++i) {
            if (ChildCount(i) > 0) {
                if (auto set = tree.SetExpanded(i, filtering_ || states_[i].expanded); !set) {
                    return set;
                }
            }
        }

        return Result<void>::Success();
    }

    struct State {
        bool included = true;
        bool expanded = true;
        bool hidden = false;
    };

    GalleryContext& context_;
    SharedPtr<TextLabel> status_;
    SharedPtr<TextLabel> details_;
    WeakPtr<TreeView> view_;
    Array<ExtraNode> extra_;
    Array<State> states_;
    Array<String> seedNames_;
    String query_;
    bool filtering_ = false;
};

// Floating a dock tab moves it to another Application. Bind the view to the window that
// actually arranges it, including the offscreen gallery capture host.
class OutlinerBody final : public Element {
public:
    OutlinerBody(Allocator& allocator, const SharedRef<SceneSource>& source,
                 const SharedPtr<EditableTextBox>& editor) noexcept
        : Element(allocator), allocator_(allocator), source_(source), editor_(editor) {
    }

    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override {
        if (!tree_ || event.source != PointerSource::Mouse ||
            event.button != input::MouseButton::Right) {
            return {};
        }

        Optional<uint32> hit;
        for (usize i = 0; i < tree_->ChildCount(); ++i) {
            if (tree_->ChildAt(i)->GetGeometry().Contains(event.position)) {
                hit = static_cast<uint32>(tree_->ItemAtRow(i).key);
                break;
            }
        }

        if (event.type == PointerEventType::Down && hit) {
            pressed_ = hit;
            (void)tree_->SetItemSelection(*hit, true);
            return {.handled = true, .capture = true};
        }

        if (event.type == PointerEventType::Up && pressed_) {
            if (hit && *hit == *pressed_) {
                (void)OpenMenu(*hit, event.position, event.userId);
            }

            pressed_.Reset();
            return {.handled = true, .releaseCapture = true};
        }

        return {};
    }

    void OnPointerCaptureLost(PointerSource, uint32, uint32) noexcept override {
        pressed_.Reset();
    }

    bool OnPreviewKeyDown(uint32 user, const input::InputEvent& event) noexcept override {
        if (editing_) {
            if (event.key == input::Key::Escape || event.key == input::Key::Enter) {
                EndEdit(event.key == input::Key::Enter, true, user);
                return true;
            }

            return false;
        }

        if (event.key == input::Key::F2 && !event.repeat && tree_ && tree_->SelectedKey()) {
            const auto key = static_cast<uint32>(*tree_->SelectedKey());
            if (!editor_->Editor().SetText(source_->Node(key).label) || !TryAddChild(editor_)) {
                return false;
            }

            editing_ = key;
            editor_->Editor().SetOnTextCommitted(
                Delegate<void(StringView, TextCommitReason)>::CreateLambda(
                    [this, user](StringView, TextCommitReason why) noexcept {
                        if (why == TextCommitReason::FocusLost) {
                            EndEdit(false, false, user);
                        }
                    }));
            (void)owner_->SetFocus(user, editor_->Editor());
            editor_->Editor().SelectAllText();
            return true;
        }

        if (event.key == input::Key::Left || event.key == input::Key::Right) {
            return source_->NavigateBranch(user, event.key);
        }

        return Element::OnPreviewKeyDown(user, event);
    }

    Result<void> Arrange(const Geometry& geometry) noexcept override {
        auto* app = Application::Find(*this);
        if (app && app != owner_) {
            auto tree = SharedPtr<TreeView>::TryMake(allocator_, allocator_, *app, source_);
            if (!tree) {
                return Result<void>::Failure(tree.Error());
            }

            Optional<uint64> selection;
            double offset = 0;
            if (tree_) {
                if (anchor_) {
                    anchor_->DisconnectMenu();
                }

                selection = tree_->SelectedKey();
                offset = tree_->ScrollOffset();
                RemoveChild(*tree_);
            }

            const auto error =
                FirstError(tree.Value()->SetRowHeight(RowHeight), source_->Attach(tree.Value()));
            if (error != ErrorCode::None) {
                return Result<void>::Failure(error);
            }

            if (auto added = TryAddChild(tree.Value()); !added) {
                return added;
            }

            if (selection) {
                (void)tree.Value()->SetItemSelection(*selection, true);
            }

            (void)tree.Value()->SetScrollOffset(offset);
            tree_ = tree.Value();
            owner_ = app;
        }

        SetGeometry(geometry);
        if (tree_) {
            if (auto placed =
                    tree_->ArrangeInSlot(GetGeometry().MakeChild(geometry.size, {}, {}, {}));
                !placed) {
                return placed;
            }
        }

        if (editing_ && tree_) {
            bool visible = false;
            AffineTransform2D inv;
            if (GetGeometry().render.TryInverse(inv)) {
                for (usize i = 0; i < tree_->ChildCount(); ++i) {
                    if (tree_->ItemAtRow(i).key != *editing_) {
                        continue;
                    }

                    const auto& row = static_cast<OutlinerRow&>(*tree_->ChildAt(i));
                    const auto location = inv.Apply(row.LabelGeometry().render.Apply({}));
                    const auto rowTop = inv.Apply(row.GetGeometry().render.Apply({}));
                    if (auto r = editor_->ArrangeInSlot(GetGeometry().MakeChild(
                            {math::Max(32.f, geometry.size.x - location.x - 32.f), RowHeight},
                            {1, 0, 0, 1, location.x, rowTop.y}, {}, {}));
                        !r) {
                        return r;
                    }

                    visible = true;
                    break;
                }
            }

            if (!visible) {
                EndEdit(false, false, 0);
            }
        }

        return anchor_ ? ArrangeAnchor() : Result<void>::Success();
    }

private:
    void EndEdit(bool apply, bool focus, uint32 user) noexcept {
        if (!editing_) {
            return;
        }

        if (apply && !source_->Rename(*editing_, editor_->Editor().GetText())) {
            auto error = Text::Invariant(allocator_, "Enter a unique name");
            if (error) {
                (void)editor_->SetError(error.Value());
            }

            return;
        }

        editing_.Reset();
        RemoveChild(*editor_);
        auto clear = Text::Invariant(allocator_, {});
        if (clear) {
            (void)editor_->SetError(clear.Value());
        }

        if (focus && owner_ && tree_) {
            (void)owner_->SetFocus(user, *tree_);
        }
    }

    Result<void> ArrangeAnchor() noexcept {
        return anchor_->ArrangeIfNeeded(
            GetGeometry().MakeChild({}, {1, 0, 0, 1, menuPoint_.x, menuPoint_.y}, {}, {}));
    }

    Result<void> OpenMenu(uint32 key, Vec2 position, uint32 user) noexcept {
        AffineTransform2D inverse;
        if (!owner_ || !GetGeometry().render.TryInverse(inverse)) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        if (!anchor_) {
            auto made = SharedPtr<MenuAnchor>::TryMake(allocator_, allocator_);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            made.Value()->SetFocusable(false);
            made.Value()->SetVisibility(Visibility::HitTestInvisible);
            if (auto styled = made.Value()->SetStyle(ButtonStyle{}); !styled) {
                return styled;
            }

            if (auto added = TryAddChild(made.Value()); !added) {
                return added;
            }

            anchor_ = Move(made.Value());
        }

        anchor_->Close();
        menuPoint_ = inverse.Apply(position);
        if (auto placed = ArrangeAnchor(); !placed) {
            return placed;
        }

        anchor_->SetMenuFactory(MenuAnchor::MenuFactory::CreateLambda(
            [key, model = source_,
             weak = WeakPtr<MenuAnchor>(anchor_)]() noexcept -> Result<SharedPtr<Element>> {
                auto anchor = weak.Lock();
                auto* app = anchor ? Application::Find(*anchor) : nullptr;
                return app ? model->MakeMenu(key, *anchor, *app)
                           : Result<SharedPtr<Element>>::Failure(ErrorCode::NotReady);
            }));
        return anchor_->OpenFocused(*owner_, user, FocusCause::Pointer);
    }

    Allocator& allocator_;
    SharedRef<SceneSource> source_;
    SharedPtr<EditableTextBox> editor_;
    Optional<uint32> editing_;
    SharedPtr<TreeView> tree_;
    SharedPtr<MenuAnchor> anchor_;
    Vec2 menuPoint_{};
    Optional<uint32> pressed_;
    Application* owner_ = nullptr;
};

ElementChild Band(ElementChild content, ThemeSlot color, Vec4 padding) noexcept {
    return Make<Frame>({.content = Move(content),
                        .brush = Brush::RoundedBox(DefaultThemeColors().Get(color), 0),
                        .padding = padding,
                        .verticalAlignment = StackAlignment::Center});
}

} // namespace

Result<SharedPtr<Element>> BuildOutlinerPage(GalleryContext& context) noexcept {
    auto& allocator = context.allocator;
    ElementBuildScope scope(allocator);
    auto status = MakeText(context, {}, SmallFont, ColorRef::Specified(LabelColor));
    auto details = MakeText(context, "Main   /   World");
    auto shaper = SharedPtr<DemoTextShaper>::TryMake(allocator, allocator, context.text);
    if (auto error = FirstError(status, shaper, details); error != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(error);
    }

    auto source =
        SharedRef<SceneSource>::TryMake(allocator, context, status.Value(), details.Value());
    const Platform platform{.readClipboardText = &platform::ReadClipboardText,
                            .writeClipboardText = &platform::WriteClipboardText};
    auto search =
        SharedPtr<EditableTextBox>::TryMake(allocator, allocator, shaper.Value(), platform, false);
    auto hint = Text::Invariant(allocator, "Filter Nodes");
    if (auto error = FirstError(source, search, hint); error != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(error);
    }

    if (auto ready = search.Value()->Initialize({}, NormalFontSize); !ready) {
        return Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    if (auto seeded = source.Value()->Initialize(); !seeded) {
        return Result<SharedPtr<Element>>::Failure(seeded.Error());
    }

    auto editor =
        SharedPtr<EditableTextBox>::TryMake(allocator, allocator, shaper.Value(), platform, false);
    if (!editor) {
        return Result<SharedPtr<Element>>::Failure(editor.Error());
    }

    if (auto r = editor.Value()->Initialize({}, NormalFontSize); !r) {
        return Result<SharedPtr<Element>>::Failure(r.Error());
    }

    auto body =
        SharedPtr<OutlinerBody>::TryMake(allocator, allocator, source.Value(), editor.Value());
    const auto error = FirstError(body, search.Value()->Editor().SetHintText(hint.Value()),
                                  source.Value()->SetFilter({}));
    if (error != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(error);
    }

    search.Value()->Editor().SetOnTextChanged(Delegate<void(StringView)>::CreateLambda(
        [model = source.Value()](StringView query) noexcept { (void)model->SetFilter(query); }));

    auto field = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto clear = Build<Button>(
        {.content = Icon(VectorImageKey::FromPath("Common/Close"), 16, ThemeSlot::Foreground),
         .style = SimpleButtonStyle(),
         .horizontalAlignment = StackAlignment::Center,
         .verticalAlignment = StackAlignment::Center,
         .onClicked = Delegate<void()>::CreateLambda(
             [box = search.Value(), model = source.Value()]() noexcept {
                 if (box->Editor().SetText({})) {
                     (void)model->SetFilter({});
                     if (auto* app = Application::Find(*box)) {
                         (void)app->SetFocus(0, box->Editor());
                     }
                 }
             })});
    if (auto failed = FirstError(field, clear); failed != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(failed);
    }

    auto trailing = Build<Frame>({.content = clear,
                                  .brush = {.mode = BrushMode::None},
                                  .padding = {0, 0, 2, 0},
                                  .horizontalAlignment = StackAlignment::End,
                                  .verticalAlignment = StackAlignment::Center,
                                  .common = {.visibility = Visibility::SelfHitTestInvisible}});
    if (!trailing) {
        return Result<SharedPtr<Element>>::Failure(trailing.Error());
    }

    auto fieldStyle = search.Value()->GetStyle();
    fieldStyle.padding.z += 24;
    auto prepared =
        FirstError(search.Value()->SetStyle(fieldStyle),
                   clear.Value()->SetAccessibility("Clear search", {}, AccessibleBehavior::Custom,
                                                   AccessibleBehavior::Auto, false),
                   field.Value()->TryAddSlot(search.Value(), 0),
                   field.Value()->TryAddSlot(trailing.Value().AsSharedPtr(), 1));
    if (prepared != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(prepared);
    }

    auto tabs = SharedPtr<DockManager>::TryMake(allocator, allocator);
    if (!tabs) {
        return Result<SharedPtr<Element>>::Failure(tabs.Error());
    }

    auto add = GalleryMenu(
        context, GalleryIcon(icons::Plus, 16), "Add child",
        MenuFill::CreateLambda([model = source.Value()](MenuBuilder& menu) noexcept {
            menu.AddEntry("Add Actor", {.execute = Delegate<void()>::CreateLambda(
                                            [model]() noexcept { model->Add(Mesh, "Actor"); })});
            menu.AddEntry("Add Folder",
                          {.execute = Delegate<void()>::CreateLambda(
                               [model]() noexcept { model->Add(Folder, "Folder"); })});
            return Result<void>::Success();
        }));
    auto link =
        Build<Button>({.content = GalleryIcon(VectorImageKey::FromPath("Outliner/Link"), 16),
                       .style = SimpleButtonStyle(),
                       .onClicked = Delegate<void()>::CreateLambda(
                           [weak = WeakPtr<DockManager>(tabs.Value())]() noexcept {
                               if (auto dock = weak.Lock()) {
                                   (void)dock->ActivateTab("Import");
                               }
                           })});
    auto more = GalleryMenu(
        context, GalleryIcon(VectorImageKey::FromPath("Outliner/More"), 16), "Scene options",
        MenuFill::CreateLambda([model = source.Value()](MenuBuilder& menu) noexcept {
            menu.AddEntry("Expand All", {.execute = Delegate<void()>::CreateLambda(
                                             [model]() noexcept { model->ExpandBranches(true); })});
            menu.AddEntry("Collapse All",
                          {.execute = Delegate<void()>::CreateLambda(
                               [model]() noexcept { model->ExpandBranches(false); })});
            return Result<void>::Success();
        }));
    const StackPanel::SlotArgs searchSlots[] = {
        {.size = {.after = 4}, .align = StackAlignment::Center, .content = add},
        {.size = {.after = 4}, .align = StackAlignment::Center, .content = link},
        {.size = Fill(1), .content = field},
        {.size = {.before = 4}, .align = StackAlignment::Center, .content = more}};
    const StackPanel::SlotArgs pageSlots[] = {
        {.content =
             Band(Make<HorizontalStack>({.slots = searchSlots}), ThemeSlot::Panel, {4, 4, 4, 4})},
        {.size = Fill(1),
         .content = Make<Frame>(
             {.content = body,
              .brush = Brush::RoundedBox(DefaultThemeColors().Get(ThemeSlot::Panel), 0)})},
        {.content = Band(status.Value(), ThemeSlot::Panel, {8, 3, 8, 3})}};
    auto page = Build<VerticalStack>({.slots = pageSlots});
    auto imports = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    auto sceneLabel = MakeText(context, "Scene");
    auto importLabel = MakeText(context, "Import");
    if (auto e = FirstError(page, imports, sceneLabel, importLabel, add, link, more);
        e != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(e);
    }
    constexpr StringView assets[] = {"Player", "Enemy", "Camera Rig"};
    for (StringView asset : assets) {
        auto btn = MakeTextButton(context, asset, SimpleButtonStyle());
        if (!btn) {
            return Result<SharedPtr<Element>>::Failure(btn.Error());
        }

        btn.Value()->SetOnClicked(Delegate<void()>::CreateLambda(
            [model = source.Value(), weak = WeakPtr<DockManager>(tabs.Value()), asset]() noexcept {
                if (auto dock = weak.Lock()) {
                    (void)dock->ActivateTab("Scene");
                    model->Add(asset == "Camera Rig" ? Camera : Spawn, asset);
                }
            }));
        if (auto added = imports.Value()->TryAddChild(btn.Value()); !added) {
            return Result<SharedPtr<Element>>::Failure(added.Error());
        }
    }

    auto& dock = *tabs.Value();
    auto ready = dock.RegisterTab(
        {"Scene", sceneLabel.Value(), page.Value().AsSharedPtr(), DockRole::Panel, false});
    if (ready) {
        ready = dock.RegisterTab(
            {"Import", importLabel.Value(), imports.Value(), DockRole::Panel, false});
    }

    if (ready) {
        ready = dock.OpenTab("Scene");
    }

    if (ready) {
        ready = dock.OpenTab("Import");
    }

    auto detailsTitle = MakeText(context, "Details");
    auto inspector = Build<Frame>(
        {.content = details,
         .brush = Brush::RoundedBox(DefaultThemeColors().Get(ThemeSlot::Background), 0),
         .padding = {12, 10, 12, 10},
         .horizontalAlignment = StackAlignment::Start,
         .verticalAlignment = StackAlignment::Start});
    if (!inspector || !detailsTitle) {
        return Result<SharedPtr<Element>>::Failure(inspector ? detailsTitle.Error()
                                                             : inspector.Error());
    }

    if (ready) {
        ready = dock.RegisterTab({"Details", detailsTitle.Value(), inspector.Value().AsSharedPtr(),
                                  DockRole::Panel, false});
    }

    if (ready) {
        ready = dock.Dock("Details", "Scene", DockSide::Right, 0.72f);
    }

    if (ready) {
        ready = dock.ActivateTab("Scene");
    }

    if (!ready) {
        return Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<Element>>::Success(tabs.Value());
}

} // namespace rocks::ui::gallery

#include "ContentBrowserPage.h"

#include "../DemoTextShaper.h"
#include "ContentBrowser/AssetTile.h"
#include "ContentBrowser/AssetViewSurface.h"
#include "ContentBrowser/BrowserColumns.h"
#include "ContentBrowser/BrowserSplitter.h"
#include "GalleryMenu.h"

#include <Core/Algorithms.h>
#include <Core/Text/StringBuilder.h>
#include <PlatformWindow/Clipboard.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Switcher.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Layout/WrapStack.h>
#include <UiFramework/Scrolling/ScrollView.h>

namespace rocks::ui::gallery {

namespace {

using content_browser::AssetTile;
using content_browser::AssetViewSurface;
using content_browser::BrowserColumns;
using content_browser::BrowserSplitter;

using ContextClick = Delegate<void(Vec2, uint32)>;

constexpr int None = -1;
constexpr float TileWidth = 144;
constexpr float TileInfoHeight = 76;
constexpr float IconGutter = 24;
constexpr float TypeWidth = 116;
constexpr float FolderWidth = 138;

enum class SortColumn {
    Name,
    Type,
    Folder
};

StackSlot Fixed(float width) noexcept {
    return {.minSize = width, .maxSize = width};
}

enum class Kind {
    Folder,
    Level,
    BuildData,
    Material,
    Mesh,
    Blueprint,
    Texture
};

struct Type {
    StringView name;
    VectorImageKey icon;
    ThemeSlot color;
};

constexpr Type Types[] = {
    {"Folder", VectorImageKey::FromPath("Browser/Folder"), ThemeSlot::White},
    {"Level", VectorImageKey::FromPath("Browser/Level"), ThemeSlot::AccentOrange},
    {"Map Build Data", VectorImageKey::FromPath("Outliner/Mesh"), ThemeSlot::AccentGray},
    {"Material", VectorImageKey::FromPath("Browser/Material"), ThemeSlot::AccentGreen},
    {"Static Mesh", VectorImageKey::FromPath("Outliner/Mesh"), ThemeSlot::AccentBlue},
    {"Blueprint", VectorImageKey::FromPath("Outliner/Node"), ThemeSlot::AccentPurple},
    {"Texture", VectorImageKey::FromPath("Common/File"), ThemeSlot::AccentPink}};
constexpr int TypeCount = sizeof(Types) / sizeof(Types[0]);

struct Asset {
    String name;
    int parent;
    Kind kind;
    bool expanded = false;
    bool favorite = false;
    bool dirty = false;
};

struct Collection {
    String name;
    Array<int> members;
};

struct Location {
    int folder = 1;
    int collection = None;

    bool operator==(const Location&) const noexcept = default;
};

struct Seed {
    int parent;
    StringView name;
    Kind kind = Kind::Folder;
};

constexpr Seed Samples[] = {{None, "All"},
                            {0, "Content"},
                            {1, "StarterContent"},
                            {2, "Architecture"},
                            {2, "Audio"},
                            {2, "Blueprints"},
                            {2, "HDRI"},
                            {2, "Maps"},
                            {2, "Materials"},
                            {2, "Particles"},
                            {2, "Props"},
                            {2, "Shapes"},
                            {1, "Characters"},
                            {1, "Textures"},
                            {7, "Advanced_Lighting", Kind::Level},
                            {7, "Advanced_Lighting_BuiltData", Kind::BuildData},
                            {7, "Minimal_Default", Kind::Level},
                            {7, "Minimal_Default_BuiltData", Kind::BuildData},
                            {7, "StarterMap", Kind::Level},
                            {7, "StarterMap_BuiltData", Kind::BuildData},
                            {8, "M_Brick_Clay", Kind::Material},
                            {8, "M_Metal_Brushed", Kind::Material},
                            {10, "SM_Chair", Kind::Mesh},
                            {11, "SM_Cube", Kind::Mesh},
                            {5, "BP_Door", Kind::Blueprint},
                            {13, "T_Brick_D", Kind::Texture},
                            {12, "BP_Player", Kind::Blueprint}};

enum class View {
    Tiles,
    List,
    Columns
};

enum class Edit {
    Create,
    Import,
    Collection
};

// 선택·호버·누름 상태를 칠할 때 행의 내용 위치는 그대로 유지한다.
ButtonStyle ItemStyle(bool selected, bool card = false) noexcept {
    ButtonStyle style = SimpleButtonStyle();
    style.normalPadding = {};
    style.pressedPadding = {};
    if (selected) {
        style.normal = style.hovered = style.pressed = StyleBrush::Color(ThemeSlot::Primary);
        style.normalForeground = style.hoveredForeground = style.pressedForeground =
            ColorRef::FromTheme(ThemeSlot::White);
    } else {
        style.normal = card ? StyleBrush::Color(ThemeSlot::Header) : StyleBrush::None();
        style.hovered = style.pressed = StyleBrush::Color(ThemeSlot::Hover);
    }

    return style;
}

void Empty(Element& element) noexcept {
    while (element.ChildCount()) {
        element.RemoveChild(*element.ChildAt(element.ChildCount() - 1));
    }
}

ElementChild Panel(ElementChild child, ThemeSlot color, Vec4 padding = {}) noexcept {
    return Make<Frame>({.content = Move(child),
                        .brush = Brush::RoundedBox(DefaultThemeColors().Get(color), 0),
                        .padding = padding,
                        .common = {.clipToBounds = true}});
}

class ContentBrowser final : public Frame {
public:
    ContentBrowser(GalleryContext& context) noexcept
        : Frame(context.allocator), context_(context), allocator_(context.allocator),
          assets(allocator_), collections(allocator_), history(allocator_),
          searchHistory(allocator_), shown(allocator_) {
    }

    Result<void> Initialize() noexcept;
    bool OnPreviewKeyDown(uint32 user, const input::InputEvent& event) noexcept override;

private:
    GalleryContext& context_;
    Allocator& allocator_;
    Array<Asset> assets;
    Array<Collection> collections;
    Array<Location> history;
    Array<String> searchHistory;
    Array<int> shown;
    Array<SharedPtr<Switcher>> assetNames{allocator_};
    SharedPtr<Switcher> sourceName;
    SharedPtr<Switcher> editingName;
    SharedPtr<Button> sourceButton;
    SharedPtr<EditableTextBox> renameBox;
    int renameKey = None;
    bool renamingSource = false;
    usize cursor = 0;
    Location here{7, None};
    int selected = None;
    int filters = 0;
    bool folders = true;
    bool sidebar = true;
    bool filterColumn = true;
    bool favoritesOpen = true;
    bool sourcesOpen = true;
    bool collectionsOpen = true;
    View view = View::Tiles;
    SortColumn sortBy = SortColumn::Name;
    bool ascending = true;
    SharedPtr<HorizontalStack> columnHeaders;
    SharedPtr<Frame> headingBand;
    Edit editing = Edit::Create;
    Kind editKind = Kind::Folder;
    SharedPtr<AnchorCanvas> rootCanvas;
    SharedPtr<MenuAnchor> pointerAnchor;
    SharedPtr<HorizontalStack> crumbs;
    SharedPtr<HorizontalStack> form;
    SharedPtr<VerticalStack> sources;
    SharedPtr<VerticalStack> collectionList;
    SharedPtr<VerticalStack> filterList;
    SharedPtr<Frame> sourceFrame;
    SharedPtr<Frame> filterFrame;
    SharedPtr<BrowserSplitter> sourceSplit;
    SharedPtr<BrowserSplitter> filterSplit;
    SharedPtr<WrapStack> tiles;
    SharedPtr<ScrollView> resultsScroll;
    SharedPtr<EditableTextBox> query;
    SharedPtr<EditableTextBox> nameField;
    SharedPtr<EditableTextBox> sourceQuery;
    SharedPtr<TextLabel> status;
    SharedPtr<TextLabel> formTitle;
    SharedPtr<Button> back;
    SharedPtr<Button> forward;
    SharedPtr<Button> save;

    Result<SharedRef<HorizontalStack>> MakeToolbar() noexcept;
    Result<SharedRef<HorizontalStack>> MakeSearchBar() noexcept;

    Result<void> AddAsset(int parent, StringView name, Kind type, bool dirty) noexcept;
    Result<void> AddCollection(StringView name) noexcept;
    ElementChild ButtonText(StringView name, Delegate<void()>&& callback,
                            bool active = false) noexcept;

    Result<SharedRef<MenuAnchor>> Menu(ElementChild label, StringView name,
                                       MenuFill&& fill) noexcept {
        return GalleryMenu(context_, Move(label), name, Move(fill));
    }

    Result<SharedPtr<EditableTextBox>> Field(StringView hint) noexcept;
    void Refresh() noexcept;
    void BuildSources() noexcept;
    void SourceRow(int key, int depth, bool searching) noexcept;
    void BuildFilters() noexcept;
    void BuildCrumbs() noexcept;
    void BuildHeader() noexcept;
    void BuildAssets() noexcept;
    void Select(int key) noexcept;
    void Open(int key) noexcept;
    void Go(Location target, bool record = true) noexcept;
    void Step(int by) noexcept;
    void EditName(Edit mode, Kind kind, StringView initial) noexcept;
    void Commit() noexcept;
    void StartRename(int key, bool source, uint32 user) noexcept;
    void FinishRename(bool apply, bool restoreFocus, uint32 user) noexcept;

    void ToggleFilter(int index) noexcept {
        filters ^= 1 << index;
        BuildFilters();
        BuildAssets();
    }

    void SaveAll() noexcept {
        for (auto& item : assets) {
            item.dirty = false;
        }

        Refresh();
    }

    void RememberSearch() noexcept;
    void Status() noexcept;

    bool Has(const Array<int>& set, int key) const noexcept {
        for (int item : set) {
            if (key == item) {
                return true;
            }
        }

        return false;
    }

    void ShowContext(int key, Vec2 point, uint32 user) noexcept;
    void FolderMenu(MenuBuilder& menu) noexcept;
    Result<SharedPtr<Element>> ContextMenu(MenuAnchor& owner, int key) noexcept;
};

Result<void> ContentBrowser::AddAsset(int parent, StringView name, Kind type, bool dirty) noexcept {
    Asset asset{String(allocator_), parent, type, false, false, dirty};
    auto ready = asset.name.TryAssign(name);
    return ready ? assets.TryPushBack(Move(asset)) : Move(ready);
}

Result<void> ContentBrowser::AddCollection(StringView name) noexcept {
    Collection c{String(allocator_), Array<int>(allocator_)};
    auto ready = c.name.TryAssign(name);
    return ready ? collections.TryPushBack(Move(c)) : Move(ready);
}

ElementChild ContentBrowser::ButtonText(StringView name, Delegate<void()>&& callback,
                                        bool active) noexcept {
    auto b = MakeTextButton(context_, name, ItemStyle(active));
    if (b) {
        b.Value()->SetOnClicked(Move(callback));
    }

    return b;
}

Result<SharedPtr<EditableTextBox>> ContentBrowser::Field(StringView hint) noexcept {
    auto shaper = SharedPtr<DemoTextShaper>::TryMake(allocator_, allocator_, context_.text);
    const Platform platform{.readClipboardText = &platform::ReadClipboardText,
                            .writeClipboardText = &platform::WriteClipboardText};
    if (!shaper) {
        return Result<SharedPtr<EditableTextBox>>::Failure(shaper.Error());
    }

    auto box = SharedPtr<EditableTextBox>::TryMake(allocator_, allocator_, shaper.Value(), platform,
                                                   false);
    auto text = Text::Invariant(allocator_, hint);
    if (!box || !text) {
        return Result<SharedPtr<EditableTextBox>>::Failure(box ? text.Error() : box.Error());
    }

    auto ok = box.Value()->Initialize({}, NormalFontSize);
    if (ok) {
        ok = box.Value()->Editor().SetHintText(text.Value());
    }

    return ok ? Move(box) : Result<SharedPtr<EditableTextBox>>::Failure(ok.Error());
}

void ContentBrowser::FolderMenu(MenuBuilder& menu) noexcept {
    menu.BeginSection("Add to current folder");
    for (int i = 0; i < TypeCount; ++i) {
        if (i == static_cast<int>(Kind::BuildData)) {
            continue;
        }

        menu.AddEntry(Types[i].name,
                      {.execute = Delegate<void()>::CreateLambda([this, i]() noexcept {
                           EditName(Edit::Create, static_cast<Kind>(i), Types[i].name);
                       }),
                       .icon = Types[i].icon});
    }
}

Result<SharedRef<HorizontalStack>> ContentBrowser::MakeToolbar() noexcept {
    const auto toolLabel = [this](StringView label, VectorImageKey icon,
                                  ThemeSlot tint = ThemeSlot::Foreground) noexcept {
        const StackPanel::SlotArgs parts[] = {
            {.align = StackAlignment::Center, .content = GalleryIcon(icon, 15, tint)},
            {.size = {.before = 5},
             .align = StackAlignment::Center,
             .content = MakeText(context_, label)}};
        return Make<HorizontalStack>({.slots = parts});
    };

    auto last = MakeTextButton(context_, "‹", SimpleButtonStyle());
    auto next = MakeTextButton(context_, "›", SimpleButtonStyle());
    auto saveAll =
        Build<Button>({.content = toolLabel("Save All", VectorImageKey::FromPath("Common/Save")),
                       .style = SimpleButtonStyle()});
    if (auto err = FirstError(last, next, saveAll); err != ErrorCode::None) {
        return Result<SharedRef<HorizontalStack>>::Failure(err);
    }

    back = last.Value();
    forward = next.Value();
    save = saveAll.Value().AsSharedPtr();
    back->SetOnClicked(Delegate<void()>::CreateLambda([this]() noexcept { Step(-1); }));
    forward->SetOnClicked(Delegate<void()>::CreateLambda([this]() noexcept { Step(1); }));
    save->SetOnClicked(Delegate<void()>::CreateLambda([this]() noexcept { SaveAll(); }));
    auto add = Menu(toolLabel("Add", icons::Plus, ThemeSlot::AccentGreen), "Add",
                    MenuFill::CreateLambda([this](MenuBuilder& m) noexcept {
                        FolderMenu(m);
                        return Result<void>::Success();
                    }));
    auto import = Menu(
        toolLabel("Import", VectorImageKey::FromPath("Browser/Import")), "Import sample files",
        MenuFill::CreateLambda([this](MenuBuilder& m) noexcept {
            m.BeginSection("Choose a sample file");
            m.AddEntry("Chair.fbx", {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                                         EditName(Edit::Import, Kind::Mesh, "SM_Chair");
                                     })});
            m.AddEntry("Marble.png", {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                                          EditName(Edit::Import, Kind::Texture, "T_Marble");
                                      })});
            return Result<void>::Success();
        }));
    auto settings = Menu(
        toolLabel("Settings", VectorImageKey::FromPath("Common/Settings")), "Settings",
        MenuFill::CreateLambda([this](MenuBuilder& m) noexcept {
            m.BeginSection("View style");
            constexpr StringView styles[] = {"Tiles", "List", "Columns"};
            for (int i = 0; i < 3; ++i) {
                m.AddEntry(styles[i],
                           {.execute = Delegate<void()>::CreateLambda([this, i]() noexcept {
                                view = static_cast<View>(i);
                                Refresh();
                            }),
                            .isChecked = Delegate<bool()>::CreateLambda(
                                [this, i]() noexcept { return view == static_cast<View>(i); }),
                            .check = MenuCheckKind::Radio});
            }

            m.BeginSection("Panels");
            m.AddEntry("Sources", {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                                       sidebar = !sidebar;
                                       Refresh();
                                   }),
                                   .isChecked = Delegate<bool()>::CreateLambda(
                                       [this]() noexcept { return sidebar; }),
                                   .check = MenuCheckKind::Check});
            m.AddEntry("Filter column",
                       {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                            filterColumn = !filterColumn;
                            Refresh();
                        }),
                        .isChecked = Delegate<bool()>::CreateLambda(
                            [this]() noexcept { return filterColumn; }),
                        .check = MenuCheckKind::Check});
            m.AddEntry(
                "Show folders",
                {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                     folders = !folders;
                     Refresh();
                 }),
                 .isChecked = Delegate<bool()>::CreateLambda([this]() noexcept { return folders; }),
                 .check = MenuCheckKind::Check});
            return Result<void>::Success();
        }));
    if (auto err = FirstError(add, import, settings); err != ErrorCode::None) {
        return Result<SharedRef<HorizontalStack>>::Failure(err);
    }

    (void)add.Value()->SetStyle(DefaultButtonStyle());
    (void)add.Value()->SetContentPadding({8, 3, 8, 3});
    Button* tools[] = {&import.Value().Get(), save.Get(), back.Get(), forward.Get(),
                       &settings.Value().Get()};
    for (Button* tool : tools) {
        (void)tool->SetContentPadding({6, 3, 6, 3});
    }

    const StackPanel::SlotArgs top[] = {{.size = {.after = 8}, .content = add},
                                        {.size = {.after = 6}, .content = import},
                                        {.size = {.after = 12}, .content = save},
                                        {.size = {.after = 3}, .content = back},
                                        {.size = {.after = 8}, .content = forward},
                                        {.size = Fill(1), .content = crumbs},
                                        {.content = settings}};
    return Build<HorizontalStack>({.slots = top});
}

Result<SharedRef<HorizontalStack>> ContentBrowser::MakeSearchBar() noexcept {
    auto types =
        Menu(GalleryIcon(VectorImageKey::FromPath("Common/Filter"), 16), "Asset filters",
             MenuFill::CreateLambda([this](MenuBuilder& m) noexcept {
                 for (int i = 1; i < TypeCount; ++i) {
                     m.AddEntry(Types[i].name,
                                {.execute = Delegate<void()>::CreateLambda(
                                     [this, i]() noexcept { ToggleFilter(i); }),
                                 .isChecked = Delegate<bool()>::CreateLambda(
                                     [this, i]() noexcept { return (filters & (1 << i)) != 0; }),
                                 .check = MenuCheckKind::Check});
                 }

                 return Result<void>::Success();
             }));
    auto recall =
        Menu(GalleryIcon(icons::CaretDown, 14), "Previous searches",
             MenuFill::CreateLambda([this](MenuBuilder& m) noexcept {
                 m.AddEntry("Clear search",
                            {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                                 (void)query->Editor().SetText({});
                                 BuildAssets();
                             })});
                 for (usize i = searchHistory.Size(); i > 0; --i) {
                     m.AddEntry(searchHistory[i - 1].View(),
                                {.execute = Delegate<void()>::CreateLambda([this, i]() noexcept {
                                     (void)query->Editor().SetText(searchHistory[i - 1].View());
                                     BuildAssets();
                                 })});
                 }

                 return Result<void>::Success();
             }));
    auto saveSearch = Build<Button>(
        {.content = GalleryIcon(VectorImageKey::FromPath("Common/Save"), 16),
         .style = SimpleButtonStyle(),
         .onClicked = Delegate<void()>::CreateLambda([this]() noexcept {
             RememberSearch();
             EditName(Edit::Collection, Kind::Folder,
                      query->Editor().GetText().IsEmpty() ? "New Collection"
                                                          : query->Editor().GetText());
         })});

    if (auto error = FirstError(types, saveSearch, recall); error != ErrorCode::None) {
        return Result<SharedRef<HorizontalStack>>::Failure(error);
    }

    Button* iconButtons[] = {&types.Value().Get(), &saveSearch.Value().Get(),
                             &recall.Value().Get()};
    for (Button* button : iconButtons) {
        button->SetContentAlignment(StackAlignment::Center, StackAlignment::Center);
    }

    const StackSlot iconButtonSlot = Fixed(28);
    const StackPanel::SlotArgs searchBar[] = {{.size = iconButtonSlot, .content = types},
                                              {.size = {.before = 8, .after = 8},
                                               .align = StackAlignment::Center,
                                               .content = GalleryIcon(icons::Search, 14)},
                                              {.size = Fill(1), .content = query},
                                              {.size = iconButtonSlot, .content = saveSearch},
                                              {.size = iconButtonSlot, .content = recall}};
    return Build<HorizontalStack>({.slots = searchBar});
}

Result<void> ContentBrowser::Initialize() noexcept {
    ElementBuildScope scope(allocator_);
    for (const auto& seed : Samples) {
        if (auto ok = AddAsset(seed.parent, seed.name, seed.kind, false); !ok) {
            return ok;
        }
    }

    for (int i = 0; i < 3; ++i) {
        assets[i].expanded = true;
    }

    assets[7].favorite = true;
    if (!AddCollection("Blueprints") || !AddCollection("FinalizedAssets") ||
        !collections[0].members.TryPushBack(24) || !collections[0].members.TryPushBack(26) ||
        !collections[1].members.TryPushBack(18) || !history.TryPushBack(here)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto search = Field("Search assets");
    auto name = Field("Name");
    auto sourceSearch = Field("Search sources");
    auto path = Build<HorizontalStack>({});
    auto entry = Build<HorizontalStack>({});
    auto collectionBox = Build<VerticalStack>({});
    auto left = Build<VerticalStack>({});
    auto filtersBox = Build<VerticalStack>({});
    auto wrap = SharedPtr<WrapStack>::TryMake(allocator_, allocator_);
    auto foot = MakeText(context_, {}, SmallFont);
    auto caption = MakeText(context_, {});
    if (auto err = FirstError(search, name, sourceSearch, path, entry, left, collectionBox,
                              filtersBox, wrap, foot, caption);
        err != ErrorCode::None) {
        return Result<void>::Failure(err);
    }

    query = search.Value();
    nameField = name.Value();
    sourceQuery = sourceSearch.Value();
    crumbs = path.Value().AsSharedPtr();
    form = entry.Value().AsSharedPtr();
    sources = left.Value().AsSharedPtr();
    collectionList = collectionBox.Value().AsSharedPtr();
    filterList = filtersBox.Value().AsSharedPtr();
    tiles = wrap.Value();
    status = foot.Value();
    formTitle = caption.Value();
    tiles->SetUseAllottedSize(true);

    query->Editor().SetOnTextChanged(
        Delegate<void(StringView)>::CreateLambda([this](StringView) noexcept { BuildAssets(); }));
    query->Editor().SetOnTextCommitted(Delegate<void(StringView, TextCommitReason)>::CreateLambda(
        [this](StringView, TextCommitReason reason) noexcept {
            if (reason == TextCommitReason::Enter) {
                RememberSearch();
            }
        }));
    sourceQuery->Editor().SetOnTextChanged(
        Delegate<void(StringView)>::CreateLambda([this](StringView) noexcept { BuildSources(); }));
    nameField->Editor().SetOnTextCommitted(
        Delegate<void(StringView, TextCommitReason)>::CreateLambda(
            [this](StringView, TextCommitReason reason) noexcept {
                if (reason == TextCommitReason::Enter) {
                    Commit();
                }
            }));

    auto apply = Make<Button>(
        {.content = MakeText(context_, "Apply"),
         .style = PrimaryButtonStyle(),
         .horizontalAlignment = StackAlignment::Center,
         .verticalAlignment = StackAlignment::Center,
         .onClicked = Delegate<void()>::CreateLambda([this]() noexcept { Commit(); })});
    auto cancel = Make<Button>({.content = MakeText(context_, "Cancel"),
                                .style = DefaultButtonStyle(),
                                .horizontalAlignment = StackAlignment::Center,
                                .verticalAlignment = StackAlignment::Center,
                                .onClicked = Delegate<void()>::CreateLambda([this]() noexcept {
                                    form->SetVisibility(Visibility::Collapsed);
                                })});

    constexpr float formSpacing = 8;
    constexpr float actionWidth = 64;
    const StackPanel::SlotArgs editSlots[] = {
        {.size = {.before = formSpacing}, .align = StackAlignment::Center, .content = formTitle},
        {.size = {.rule = StackSizeRule::Fill, .crossBefore = 4, .crossAfter = 4},
         .content = nameField},
        {.size = {.minSize = actionWidth, .crossBefore = 4, .crossAfter = 4}, .content = apply},
        {.size = {.minSize = actionWidth, .after = formSpacing, .crossBefore = 4, .crossAfter = 4},
         .content = cancel}};
    auto formReady = form->Construct({.slots = editSlots});
    if (formReady) {
        formReady = form->SetSpacing(formSpacing);
    }

    (void)crumbs->SetSpacing(5);
    form->SetVisibility(Visibility::Collapsed);
    sourceQuery->SetVisibility(Visibility::Collapsed);
    const StackPanel::SlotArgs side[] = {
        {.content = sourceQuery},
        {.size = Fill(2), .content = Make<ScrollView>({.content = sources})},
        {.size = Fill(1), .content = Make<ScrollView>({.content = collectionList})}};
    auto sideFrame =
        Build<Frame>({.content = Make<VerticalStack>({.slots = side}),
                      .brush = Brush::RoundedBox(DefaultThemeColors().Get(ThemeSlot::Panel), 0),
                      .padding = {4, 3, 4, 3},
                      .common = {.clipToBounds = true}});
    auto filterPanel =
        Build<Frame>({.content = Make<ScrollView>({.content = filterList}),
                      .brush = Brush::RoundedBox(DefaultThemeColors().Get(ThemeSlot::Panel), 0),
                      .padding = {4, 3, 4, 3},
                      .common = {.clipToBounds = true}});
    auto scroll = Build<ScrollView>({.content = tiles});
    if (auto err = FirstError(formReady, sideFrame, filterPanel, scroll); err != ErrorCode::None) {
        return Result<void>::Failure(err);
    }

    sourceFrame = sideFrame.Value().AsSharedPtr();
    filterFrame = filterPanel.Value().AsSharedPtr();
    resultsScroll = scroll.Value().AsSharedPtr();
    auto surface = SharedPtr<AssetViewSurface>::TryMake(allocator_, allocator_);
    if (!surface) {
        return Result<void>::Failure(surface.Error());
    }

    auto& background = *surface.Value();
    if (auto painted = background.SetStyleBrush(StyleBrush::Color(ThemeSlot::Panel)); !painted) {
        return painted;
    }

    auto surfaceReady = background.TryAddChild(resultsScroll);
    if (!surfaceReady) {
        return surfaceReady;
    }

    resultsScroll->SetRightDragScrolling(false);
    background.contextClick = ContextClick::CreateLambda(
        [this](Vec2 point, uint32 user) noexcept { ShowContext(None, point, user); });
    auto headerRow = Build<HorizontalStack>({});
    if (!headerRow) {
        return Result<void>::Failure(headerRow.Error());
    }

    columnHeaders = headerRow.Value().AsSharedPtr();
    auto header =
        Build<Frame>({.content = columnHeaders,
                      .brush = Brush::RoundedBox(DefaultThemeColors().Get(ThemeSlot::Header), 0),
                      .padding = {12, 4, 12, 4}});
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    headingBand = header.Value().AsSharedPtr();
    resultsScroll->SetScrollBarPlacement(ScrollBarPlacement::Overlay);
    const StackPanel::SlotArgs results[] = {
        {.content = Panel(MakeSearchBar(), ThemeSlot::Panel, {4, 3, 4, 3})},
        {.content = headingBand},
        {.size = Fill(1), .content = Panel(surface, ThemeSlot::Panel, {8, 5, 8, 0})},
        {.content = Panel(status, ThemeSlot::Panel, {8, 4, 8, 4})}};
    auto columns = SharedPtr<BrowserColumns>::TryMake(allocator_, allocator_);
    auto leftHandle = SharedPtr<BrowserSplitter>::TryMake(allocator_, allocator_, true);
    auto middleHandle = SharedPtr<BrowserSplitter>::TryMake(allocator_, allocator_, false);
    if (auto err = FirstError(columns, leftHandle, middleHandle); err != ErrorCode::None) {
        return Result<void>::Failure(err);
    }

    sourceSplit = leftHandle.Value();
    filterSplit = middleHandle.Value();
    const StackPanel::SlotArgs body[] = {
        {.size = Fixed(184), .content = sourceFrame},
        {.size = Fixed(BrowserColumns::HandleWidth), .content = sourceSplit},
        {.size = Fixed(132), .content = filterFrame},
        {.size = Fixed(BrowserColumns::HandleWidth), .content = filterSplit},
        {.size = Fill(1), .content = Make<VerticalStack>({.slots = results})}};
    if (auto ready = columns.Value()->Construct({.slots = body, .common = {.clipToBounds = true}});
        !ready) {
        return ready;
    }

    const StackPanel::SlotArgs page[] = {
        {.content = Panel(MakeToolbar(), ThemeSlot::Panel, {4, 4, 4, 4})},
        {.content = form},
        {.size = Fill(1), .content = columns}};
    auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator_, allocator_);
    auto anchor = SharedPtr<MenuAnchor>::TryMake(allocator_, allocator_);
    const auto bodyContent = Build<VerticalStack>({.slots = page});
    if (auto err = FirstError(canvas, anchor, bodyContent); err != ErrorCode::None) {
        return Result<void>::Failure(err);
    }

    rootCanvas = canvas.Value();
    pointerAnchor = anchor.Value();
    pointerAnchor->SetFocusable(false);
    pointerAnchor->SetVisibility(Visibility::HitTestInvisible);
    auto built = pointerAnchor->SetStyle(ButtonStyle{});
    if (built) {
        built = rootCanvas->TryAddSlot(bodyContent.Value().AsSharedPtr(),
                                       {.anchorMax = {1, 1}, .offset = {}, .alignment = {}});
    }

    if (built) {
        built = rootCanvas->TryAddSlot(pointerAnchor, {.offset = {}, .alignment = {}});
    }

    if (built) {
        built = Construct(
            {.content = rootCanvas,
             .brush = Brush::RoundedBox(DefaultThemeColors().Get(ThemeSlot::Recessed), 0)});
    }

    if (built) {
        Refresh();
    }

    return built;
}

void ContentBrowser::Go(Location target, bool record) noexcept {
    if (record && !(target == here)) {
        if (!history.TryReserve(cursor + 2)) {
            return;
        }
        while (history.Size() > cursor + 1) {
            (void)history.TryPopBack();
        }

        if (!history.TryPushBack(target)) {
            return;
        }

        ++cursor;
    }

    here = target;
    selected = None;
    for (int i = assets[here.folder].parent; i != None; i = assets[i].parent) {
        assets[i].expanded = true;
    }

    form->SetVisibility(Visibility::Collapsed);
    (void)query->Editor().SetText({});
    (void)resultsScroll->SetScrollOffset(0);
    Refresh();
}

void ContentBrowser::Step(int by) noexcept {
    const auto pos = static_cast<int>(cursor) + by;
    if (pos >= 0 && static_cast<usize>(pos) < history.Size()) {
        cursor = static_cast<usize>(pos);
        Go(history[cursor], false);
    }
}

void ContentBrowser::Refresh() noexcept {
    ElementBuildScope scope(allocator_);
    StringBuilder<> hint(allocator_);
    const auto locationName = here.collection == None ? assets[here.folder].name.View()
                                                      : collections[here.collection].name.View();
    if (hint.TryAppendFormat("Search {}", locationName)) {
        auto localized = Text::Invariant(allocator_, hint.View());
        if (localized) {
            (void)query->Editor().SetHintText(localized.Value());
        }
    }

    back->SetEnabled(cursor > 0);
    forward->SetEnabled(cursor + 1 < history.Size());
    bool dirty = false;
    for (const auto& item : assets) {
        dirty |= item.dirty;
    }

    save->SetEnabled(dirty);
    sourceFrame->SetVisibility(sidebar ? Visibility::Visible : Visibility::Collapsed);
    filterFrame->SetVisibility(filterColumn ? Visibility::Visible : Visibility::Collapsed);
    sourceSplit->SetVisibility(sourceFrame->GetVisibility());
    filterSplit->SetVisibility(filterFrame->GetVisibility());
    BuildCrumbs();
    BuildHeader();
    BuildSources();
    BuildFilters();
    BuildAssets();
}

void ContentBrowser::BuildCrumbs() noexcept {
    Empty(*crumbs);
    Array<int> path(allocator_);
    for (int id = here.folder; id != None; id = assets[id].parent) {
        if (!path.TryPushBack(id)) {
            return;
        }
    }

    for (usize i = path.Size(); i > 0; --i) {
        if (i < path.Size()) {
            auto separator = GalleryIcon(icons::ChevronRight, 12);
            if (separator.element) {
                (void)crumbs->TryAddSlot(separator.element, {.alignment = StackAlignment::Center});
            }
        }

        const int id = path[i - 1];
        auto button = Make<Button>({.content = MakeText(context_, assets[id].name.View()),
                                    .style = ItemStyle(false),
                                    .verticalAlignment = StackAlignment::Center,
                                    .onClicked = Delegate<void()>::CreateLambda(
                                        [this, id]() noexcept { Go({id, None}); })});
        if (button.element) {
            (void)crumbs->TryAddChild(button.element);
        }
    }

    if (here.collection != None) {
        auto label = MakeText(context_, collections[here.collection].name.View());
        if (label) {
            (void)crumbs->TryAddSlot(label.Value(), {.alignment = StackAlignment::Center});
        }
    }
}

void ContentBrowser::SourceRow(int id, int depth, bool searching) noexcept {
    auto text = sourceQuery->Editor().GetText();
    bool display = true;
    if (searching) {
        const bool exclude = text.StartsWith("-");
        if (exclude) {
            text = text.SliceBytes(1, text.ByteCount() - 1);
        }

        display = assets[id].name.Contains(text) != exclude;
    }

    bool children = false;
    for (const auto& item : assets) {
        if (item.parent == id && item.kind == Kind::Folder) {
            children = true;
            break;
        }
    }

    if (display) {
        auto nameSlot = SharedPtr<Switcher>::TryMake(allocator_, allocator_);
        auto label = MakeText(context_, assets[id].name.View());
        if (!nameSlot || !label || !nameSlot.Value()->TryAddChild(label.Value())) {
            return;
        }

        ElementChild caret = Make<Frame>({.brush = {.mode = BrushMode::None}});
        if (children) {
            caret =
                Make<Button>({.content = GalleryIcon(
                                  assets[id].expanded ? icons::CaretDown : icons::CaretRight, 12),
                              .style = SimpleButtonStyle(),
                              .horizontalAlignment = StackAlignment::Center,
                              .verticalAlignment = StackAlignment::Center,
                              .onClicked = Delegate<void()>::CreateLambda([this, id]() noexcept {
                                  assets[id].expanded = !assets[id].expanded;
                                  BuildSources();
                              }),
                              .focusable = false});
        }

        const auto& folderType = Types[static_cast<int>(Kind::Folder)];
        const StackPanel::SlotArgs row[] = {
            {.size = {.minSize = 17, .maxSize = 17, .before = searching ? 0.f : depth * 10.f},
             .content = caret},
            {.align = StackAlignment::Center,
             .content = GalleryIcon(folderType.icon, 18, folderType.color)},
            {.size = {.rule = StackSizeRule::Fill, .before = 6},
             .align = StackAlignment::Center,
             .content = nameSlot}};

        const bool selectedFolder = here.collection == None && here.folder == id;
        auto style = ItemStyle(selectedFolder);
        if (selectedFolder) {
            style.normal = StyleBrush::RoundedBox(ThemeSlot::Primary, 3);
        }

        style.hovered =
            StyleBrush::RoundedBox(selectedFolder ? ThemeSlot::Primary : ThemeSlot::Hover, 3);
        style.pressed = style.hovered;
        auto folder =
            Build<Button>({.content = Make<HorizontalStack>({.slots = row}),
                           .style = style,
                           .contentPadding = {5, 2, 6, 2},
                           .horizontalAlignment = StackAlignment::Fill,
                           .onClicked = Delegate<void()>::CreateLambda([this, id]() noexcept {
                               Go({id, None});
                               if (auto* app = Application::Find(*this); app && sourceButton) {
                                   (void)app->SetFocus(0, *sourceButton, FocusCause::Pointer);
                               }
                           })});
        if (!folder) {
            return;
        }

        if (selectedFolder) {
            sourceName = nameSlot.Value();
            sourceButton = folder.Value().AsSharedPtr();
        }

        (void)sources->TryAddSlot(folder.Value().AsSharedPtr(), {.minSize = 22,
                                                                 .maxSize = 22,
                                                                 .before = 1,
                                                                 .after = 1,
                                                                 .crossBefore = 3,
                                                                 .crossAfter = 3});
    }

    if (children && (searching || assets[id].expanded)) {
        for (usize i = id + 1; i < assets.Size(); ++i) {
            if (assets[i].parent == id && assets[i].kind == Kind::Folder) {
                SourceRow(static_cast<int>(i), depth + 1, searching);
            }
        }
    }
}

void ContentBrowser::BuildSources() noexcept {
    if (renamingSource) {
        FinishRename(false, false, 0);
    }

    sourceButton.Reset();
    sourceName.Reset();
    ElementBuildScope scope(allocator_);
    Empty(*sources);
    Empty(*collectionList);
    auto heading = [this](StringView title, bool& expanded, bool collection) noexcept {
        const StackPanel::SlotArgs cap[] = {
            {.align = StackAlignment::Center,
             .content = GalleryIcon(expanded ? icons::CaretDown : icons::CaretRight, 12)},
            {.size = {.before = 4}, .content = MakeText(context_, title, NormalBoldFont)}};
        auto toggle = Make<Button>(
            {.content = Make<HorizontalStack>({.slots = cap}),
             .style = SimpleButtonStyle(),
             .horizontalAlignment = StackAlignment::Start,
             .onClicked = Delegate<void()>::CreateLambda([this, flag = &expanded]() noexcept {
                 *flag = !*flag;
                 BuildSources();
             })});
        auto tool = Make<Button>(
            {.content = GalleryIcon(collection ? icons::Plus : icons::Search, 13),
             .style = SimpleButtonStyle(),
             .onClicked = Delegate<void()>::CreateLambda([this, collection]() noexcept {
                 if (collection) {
                     EditName(Edit::Collection, Kind::Folder, "New Collection");
                     return;
                 }

                 const bool open = sourceQuery->GetVisibility() == Visibility::Collapsed;
                 sourceQuery->SetVisibility(open ? Visibility::Visible : Visibility::Collapsed);
                 if (open) {
                     if (auto* app = Application::Find(*this)) {
                         (void)app->SetFocus(0, sourceQuery->Editor());
                     }
                 } else {
                     (void)sourceQuery->Editor().SetText({});
                     BuildSources();
                 }
             })});
        const StackPanel::SlotArgs cells[] = {{.size = Fill(1), .content = toggle},
                                              {.content = tool}};
        auto line = Panel(Make<HorizontalStack>({.slots = cells}), ThemeSlot::Header, {2, 2, 2, 2});
        if (line.element) {
            (void)(collection ? collectionList : sources)->TryAddChild(line.element);
        }
    };
    const auto text = sourceQuery->Editor().GetText();
    heading("Favorites", favoritesOpen, false);
    if (favoritesOpen) {
        for (usize i = 0; i < assets.Size(); ++i) {
            if (assets[i].favorite && assets[i].name.Contains(text)) {
                auto b = ButtonText(assets[i].name.View(),
                                    Delegate<void()>::CreateLambda(
                                        [this, i]() noexcept { Open(static_cast<int>(i)); }));
                if (b.element) {
                    (void)sources->TryAddChild(b.element);
                }
            }
        }
    }

    heading("Rocks", sourcesOpen, false);
    if (sourcesOpen) {
        SourceRow(0, 0, !text.IsEmpty());
    }

    heading("Collections", collectionsOpen, true);
    if (collectionsOpen) {
        for (usize i = 0; i < collections.Size(); ++i) {
            if (!collections[i].name.Contains(text)) {
                continue;
            }

            StringBuilder<> title(allocator_);
            if (!title.TryAppendFormat("{}   {}", collections[i].name.View(),
                                       collections[i].members.Size())) {
                continue;
            }

            auto b = ButtonText(title.View(), Delegate<void()>::CreateLambda([this, i]() noexcept {
                                    Go({here.folder, static_cast<int>(i)});
                                }),
                                here.collection == static_cast<int>(i));
            if (b.element) {
                (void)collectionList->TryAddChild(b.element);
            }
        }
    }
}

void ContentBrowser::BuildFilters() noexcept {
    if (filterList->ChildCount() == 0) {
        auto title = MakeText(context_, "Filters", NormalBoldFont);
        if (title) {
            (void)filterList->TryAddSlot(title.Value(), Fixed(24));
        }

        for (int i = 1; i < TypeCount; ++i) {
            auto box = SharedPtr<CheckBox>::TryMake(allocator_, allocator_);
            auto label = MakeText(context_, Types[i].name);
            if (!box || !label || !box.Value()->TryAddChild(label.Value())) {
                return;
            }

            auto style = DefaultCheckBoxStyle();
            style.padding = {6, 2, 2, 2};
            (void)box.Value()->SetCheckBoxStyle(style);
            box.Value()->SetOnChanged(Delegate<void(CheckState)>::CreateLambda(
                [this, i](CheckState) noexcept { ToggleFilter(i); }));
            if (!filterList->TryAddSlot(box.Value(), Fixed(25))) {
                return;
            }
        }
    }

    for (int i = 1; i < TypeCount; ++i) {
        if (auto* box = ElementCast<CheckBox>(filterList->ChildAt(i))) {
            (void)box->SetState((filters & (1 << i)) ? CheckState::Checked : CheckState::Unchecked);
        }
    }
}

void ContentBrowser::RememberSearch() noexcept {
    const auto value = query->Editor().GetText();
    if (value.IsEmpty()) {
        return;
    }

    for (const auto& old : searchHistory) {
        if (old.View() == value) {
            return;
        }
    }

    String copy(allocator_);
    if (copy.TryAssign(value)) {
        (void)searchHistory.TryPushBack(Move(copy));
    }
}

bool ContentBrowser::OnPreviewKeyDown(uint32 user, const input::InputEvent& event) noexcept {
    auto* app = Application::Find(*this);
    if (!app) {
        return false;
    }

    auto focus = app->GetFocus(user);
    if (renameKey != None && focus.Get() == &renameBox->Editor()) {
        if (event.key == input::Key::Escape || event.key == input::Key::Enter) {
            FinishRename(event.key == input::Key::Enter, true, user);
            return true;
        }

        return false;
    }

    if (event.key != input::Key::F2 || event.repeat) {
        return false;
    }

    if (sourceButton && focus.Get() == sourceButton.Get() && here.folder != 0) {
        StartRename(here.folder, true, user);
        return true;
    }

    for (usize i = 0; i < shown.Size(); ++i) {
        if (tiles->ChildAt(i) == focus.Get() && shown[i] == selected) {
            StartRename(selected, false, user);
            return true;
        }
    }

    return false;
}

void ContentBrowser::StartRename(int key, bool source, uint32 user) noexcept {
    if (key <= 0) {
        return;
    }

    auto* app = Application::Find(*this);
    if (!app) {
        return;
    }

    FinishRename(false, false, user);
    SharedPtr<Switcher> slot;
    if (source) {
        slot = sourceName;
    } else {
        for (usize i = 0; i < shown.Size(); ++i) {
            if (shown[i] == key) {
                slot = assetNames[i];
                break;
            }
        }
    }

    if (!slot) {
        return;
    }

    auto field = Field("Name");
    if (!field || !field.Value()->Editor().SetText(assets[key].name.View()) ||
        !slot->TryAddChild(field.Value())) {
        return;
    }

    editingName = slot;
    renameBox = field.Value();
    renameKey = key;
    renamingSource = source;
    renameBox->Editor().SetOnTextCommitted(
        Delegate<void(StringView, TextCommitReason)>::CreateLambda(
            [this, user](StringView, TextCommitReason reason) noexcept {
                if (reason == TextCommitReason::FocusLost) {
                    FinishRename(false, false, user);
                }
            }));
    (void)slot->SetActiveIndex(1);
    (void)app->SetFocus(user, renameBox->Editor());
    renameBox->Editor().SelectAllText();
}

void ContentBrowser::FinishRename(bool apply, bool restoreFocus, uint32 user) noexcept {
    if (renameKey == None) {
        return;
    }

    const int key = renameKey;
    const bool source = renamingSource;
    if (apply) {
        const auto value = renameBox->Editor().GetText();
        bool duplicate = false;
        for (usize i = 0; i < assets.Size(); ++i) {
            if (static_cast<int>(i) != key && assets[i].parent == assets[key].parent &&
                assets[i].name.View() == value) {
                duplicate = true;
                break;
            }
        }

        if (duplicate || value.IsEmpty()) {
            auto error =
                Text::Invariant(allocator_, duplicate ? "Name already in use" : "Enter a name");
            if (error) {
                (void)renameBox->SetError(error.Value());
            }

            return;
        }

        if (value != assets[key].name.View()) {
            if (!assets[key].name.TryAssign(value)) {
                return;
            }

            assets[key].dirty = true;
        }
    }

    renameKey = None;
    renamingSource = false;
    auto slot = Move(editingName);
    auto box = Move(renameBox);
    (void)slot->SetActiveIndex(0);
    slot->RemoveChild(*box);
    if (apply) {
        Refresh();
    }

    if (!restoreFocus) {
        return;
    }

    auto* app = Application::Find(*this);
    if (!app) {
        return;
    }

    if (source && sourceButton) {
        (void)app->SetFocus(user, *sourceButton);
    } else {
        for (usize i = 0; i < shown.Size(); ++i) {
            if (shown[i] == key) {
                (void)app->SetFocus(user, *tiles->ChildAt(i));
                break;
            }
        }
    }
}

void ContentBrowser::EditName(Edit mode, Kind kind, StringView initial) noexcept {
    editing = mode;
    editKind = kind;
    const StringView heading = mode == Edit::Create   ? "Create"
                               : mode == Edit::Import ? "Import as"
                                                      : "Collection name";
    (void)context_.text.SetText(*formTitle, heading, NormalFont);
    (void)nameField->Editor().SetText(initial);
    form->SetVisibility(Visibility::Visible);
    if (auto* app = Application::Find(*this)) {
        (void)app->SetFocus(0, nameField->Editor());
    }
}

void ContentBrowser::Commit() noexcept {
    const auto value = nameField->Editor().GetText();
    if (value.IsEmpty()) {
        return;
    }

    if (editing == Edit::Collection) {
        for (const auto& c : collections) {
            if (c.name.View() == value) {
                (void)context_.text.SetText(*formTitle, "Collection already exists", NormalFont);
                return;
            }
        }

        if (!AddCollection(value)) {
            return;
        }

        auto& members = collections[collections.Size() - 1].members;
        if (!query->Editor().GetText().IsEmpty() || filters) {
            for (int id : shown) {
                if (assets[id].kind != Kind::Folder) {
                    (void)members.TryPushBack(id);
                }
            }
        }

        Go({here.folder, static_cast<int>(collections.Size() - 1)});
        return;
    }

    const int parent = here.folder;
    for (usize i = 0; i < assets.Size(); ++i) {
        if (assets[i].parent == parent && assets[i].name.View() == value) {
            (void)context_.text.SetText(*formTitle, "Name already in use", NormalFont);
            return;
        }
    }

    {
        if (!AddAsset(parent, value, editKind, true)) {
            return;
        }

        selected = static_cast<int>(assets.Size() - 1);
        if (here.collection != None && editKind != Kind::Folder) {
            (void)collections[here.collection].members.TryPushBack(selected);
        }

        filters = 0;
        folders = true;
        (void)query->Editor().SetText({});
    }

    form->SetVisibility(Visibility::Collapsed);
    Refresh();
}

void ContentBrowser::Open(int key) noexcept {
    if (assets[key].kind == Kind::Folder) {
        Go({key, None});
        return;
    }

    if (assets[key].parent != here.folder && here.collection == None) {
        Go({assets[key].parent, None});
    }

    Select(key);
    StringBuilder<> details(allocator_);
    if (details.TryAppendFormat("{}   |   {}   |   /{}", assets[key].name.View(),
                                Types[static_cast<int>(assets[key].kind)].name,
                                assets[assets[key].parent].name.View())) {
        (void)context_.text.SetText(*status, details.View(), NormalFont);
    }
}

void ContentBrowser::ShowContext(int key, Vec2 point, uint32 user) noexcept {
    auto* app = Application::Find(*this);
    AffineTransform2D inverse;
    if (!app || !rootCanvas->GetGeometry().render.TryInverse(inverse)) {
        return;
    }

    pointerAnchor->Close();
    if (key != selected) {
        Select(key);
    }

    const auto local = inverse.Apply(point);
    if (!rootCanvas->SetSlot(*pointerAnchor,
                             {.offset = {local.x, local.y, 0, 0}, .alignment = {}}) ||
        !rootCanvas->ArrangeIfNeeded(rootCanvas->GetGeometry())) {
        return;
    }

    pointerAnchor->SetMenuFactory(MenuAnchor::MenuFactory::CreateLambda(
        [this, key]() noexcept { return ContextMenu(*pointerAnchor, key); }));
    (void)pointerAnchor->OpenFocused(user, FocusCause::Pointer);
}

Result<SharedPtr<Element>> ContentBrowser::ContextMenu(MenuAnchor& owner, int key) noexcept {
    auto* app = Application::Find(owner);
    if (!app) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotReady);
    }

    auto context = SharedPtr<MenuContext>::TryMake(
        allocator_, allocator_, *app,
        MenuLabelFactory::CreateLambda([this](StringView v, const FontStyle& f) noexcept {
            return MakeText(context_, v, f);
        }));
    if (!context) {
        return Result<SharedPtr<Element>>::Failure(context.Error());
    }

    context.Value()->SetRoot(&owner);
    MenuBuilder menu(context.Value(), &owner);
    if (key != None) {
        menu.BeginSection(assets[key].name.View());
        menu.AddEntry("Open", {.execute = Delegate<void()>::CreateLambda(
                                   [this, key]() noexcept { Open(key); })});
        menu.AddEntry("Rename", {.execute = Delegate<void()>::CreateLambda(
                                     [this, key]() noexcept { StartRename(key, false, 0); })});
        menu.AddEntry(assets[key].favorite ? "Remove from Favorites" : "Add to Favorites",
                      {.execute = Delegate<void()>::CreateLambda([this, key]() noexcept {
                           assets[key].favorite = !assets[key].favorite;
                           BuildSources();
                       })});
        if (assets[key].kind != Kind::Folder) {
            menu.AddSubMenu(
                "Collections", MenuFill::CreateLambda([this, key](MenuBuilder& group) noexcept {
                    for (usize i = 0; i < collections.Size(); ++i) {
                        group.AddEntry(
                            collections[i].name.View(),
                            {.execute = Delegate<void()>::CreateLambda([this, i, key]() noexcept {
                                 auto& members = collections[i].members;
                                 for (usize j = 0; j < members.Size(); ++j) {
                                     if (members[j] == key) {
                                         (void)members.TryRemoveAt(j);
                                         Refresh();
                                         return;
                                     }
                                 }

                                 (void)members.TryPushBack(key);
                                 Refresh();
                             }),
                             .isChecked = Delegate<bool()>::CreateLambda([this, i, key]() noexcept {
                                 return Has(collections[i].members, key);
                             }),
                             .check = MenuCheckKind::Check});
                    }

                    return Result<void>::Success();
                }));
        }
    }

    FolderMenu(menu);
    menu.AddEntry("Import sample mesh",
                  {.execute = Delegate<void()>::CreateLambda(
                       [this]() noexcept { EditName(Edit::Import, Kind::Mesh, "SM_Chair"); })});
    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<Element>>::Success(panel.Value())
                 : Result<SharedPtr<Element>>::Failure(panel.Error());
}

void ContentBrowser::BuildHeader() noexcept {
    ElementBuildScope scope(allocator_);
    headingBand->SetVisibility(view == View::Tiles ? Visibility::Collapsed : Visibility::Visible);
    Empty(*columnHeaders);
    if (view == View::Tiles) {
        return;
    }

    auto spacer = Build<Frame>({.brush = {.mode = BrushMode::None}});
    if (spacer) {
        (void)columnHeaders->TryAddSlot(spacer.Value().AsSharedPtr(), Fixed(IconGutter));
    }

    const auto add = [this](StringView label, SortColumn column, StackSlot width) noexcept {
        const bool active = sortBy == column;
        const StackPanel::SlotArgs face[] = {
            {.align = StackAlignment::Center, .content = MakeText(context_, label, NormalBoldFont)},
            {.size = {.before = 5},
             .align = StackAlignment::Center,
             .content = active ? GalleryIcon(ascending ? icons::SortUp : icons::SortDown, 11)
                               : ElementChild{}}};
        auto btn =
            Build<Button>({.content = Make<HorizontalStack>(
                               {.slots = Span<const StackPanel::SlotArgs>(face, active ? 2 : 1)}),
                           .style = ItemStyle(false),
                           .horizontalAlignment = StackAlignment::Start,
                           .verticalAlignment = StackAlignment::Center,
                           .onClicked = Delegate<void()>::CreateLambda([this, column]() noexcept {
                               ascending = sortBy != column || !ascending;
                               sortBy = column;
                               BuildHeader();
                               BuildAssets();
                           })});
        if (btn) {
            (void)columnHeaders->TryAddSlot(btn.Value().AsSharedPtr(), width);
        }
    };
    add("Name", SortColumn::Name, Fill(1));
    add("Type", SortColumn::Type, Fixed(TypeWidth));
    if (view == View::Columns) {
        add("Folder", SortColumn::Folder, Fixed(FolderWidth));
    }
}

void ContentBrowser::BuildAssets() noexcept {
    ElementBuildScope scope(allocator_);
    if (!renamingSource) {
        FinishRename(false, false, 0);
    }

    assetNames.Clear();
    Empty(*tiles);
    shown.Clear();
    Array<int> matches(allocator_);
    (void)tiles->SetSpacing(view == View::Tiles ? Vec2{8, 8} : Vec2{0, 1});
    const auto text = query->Editor().GetText();
    for (usize i = 0; i < assets.Size(); ++i) {
        const int key = static_cast<int>(i);
        const auto& item = assets[i];
        const auto& type = Types[static_cast<int>(item.kind)];
        if (here.collection != None) {
            if (!Has(collections[here.collection].members, key)) {
                continue;
            }
        } else if (item.parent != here.folder) {
            if (text.IsEmpty() || item.parent == None) {
                continue;
            }

            int parent = item.parent;
            while (parent != None && parent != here.folder) {
                parent = assets[parent].parent;
            }

            if (parent == None) {
                continue;
            }
        }

        if ((item.kind == Kind::Folder && (!folders || filters)) ||
            (filters && !(filters & (1 << static_cast<int>(item.kind)))) ||
            (!item.name.Contains(text) && !type.name.Contains(text))) {
            continue;
        }

        if (!matches.TryPushBack(key)) {
            return;
        }
    }

    algo::Sort(matches.View(), [this](int left, int right) noexcept {
        const auto& x = assets[left];
        const auto& y = assets[right];
        if ((x.kind == Kind::Folder) != (y.kind == Kind::Folder)) {
            return x.kind == Kind::Folder;
        }

        int order = 0;
        if (sortBy == SortColumn::Type) {
            order = StringView::CompareBytes(Types[static_cast<int>(x.kind)].name,
                                             Types[static_cast<int>(y.kind)].name);
        }

        if (sortBy == SortColumn::Folder) {
            order = StringView::CompareBytes(assets[x.parent].name.View(),
                                             assets[y.parent].name.View());
        }

        if (!order) {
            order = StringView::CompareBytes(x.name.View(), y.name.View());
        }

        return ascending ? order < 0 : order > 0;
    });
    for (int key : matches) {
        const auto& item = assets[key];
        const auto& type = Types[static_cast<int>(item.kind)];
        auto tile = SharedPtr<AssetTile>::TryMake(allocator_, allocator_);
        if (!tile) {
            continue;
        }

        auto& button = *tile.Value();
        const bool grid = view == View::Tiles;
        const auto glyph =
            GalleryIcon(type.icon, grid ? (item.kind == Kind::Folder ? 122.f : 52.f) : 18.f,
                        item.kind == Kind::Folder ? ThemeSlot::White : ThemeSlot::Foreground);
        StringBuilder<> title(allocator_);
        if (!title.TryAppend(item.name.View()) || (item.dirty && !title.TryAppend(" *"))) {
            continue;
        }

        auto name = MakeText(context_, title.View());
        auto kind =
            MakeText(context_, type.name, SmallFont, ColorRef::FromTheme(ThemeSlot::Foreground));
        if (!name || !kind) {
            continue;
        }

        auto nameSlot = SharedPtr<Switcher>::TryMake(allocator_, allocator_);
        if (!nameSlot || !nameSlot.Value()->TryAddChild(name.Value())) {
            continue;
        }

        name.Value()->SetOverflow(TextOverflow::End);
        ElementChild content;
        if (grid && item.kind == Kind::Folder) {
            (void)name.Value()->SetLayoutOptions(TileWidth - 8, text::TextAlignment::Center, true);
            (void)name.Value()->SetFullTextToolTip(true);
            const StackPanel::SlotArgs folderCard[] = {
                {.size = Fixed(TileWidth),
                 .content = Make<Frame>({.content = glyph,
                                         .brush = {.mode = BrushMode::None},
                                         .horizontalAlignment = StackAlignment::Center,
                                         .verticalAlignment = StackAlignment::Center})},
                {.size = Fill(1),
                 .content = Make<Frame>({.content = nameSlot,
                                         .brush = {.mode = BrushMode::None},
                                         .padding = {4, 7, 4, 4},
                                         .horizontalAlignment = StackAlignment::Center,
                                         .verticalAlignment = StackAlignment::Start})}};
            content = Sized(context_, Make<VerticalStack>({.slots = folderCard}).element,
                            {TileWidth, TileWidth + TileInfoHeight});
        } else if (grid) {
            (void)name.Value()->SetLayoutOptions(TileWidth - 10, text::TextAlignment::Left, true);
            (void)name.Value()->SetFullTextToolTip(true);
            const StackPanel::SlotArgs card[] = {
                {.size = Fixed(TileWidth),
                 .content = Make<Frame>(
                     {.content = glyph,
                      .brush = Brush::RoundedBox(DefaultThemeColors().Get(ThemeSlot::Panel), 0),
                      .horizontalAlignment = StackAlignment::Center,
                      .verticalAlignment = StackAlignment::Center})},
                {.size = Fixed(2), .content = Panel({}, type.color)},
                {.size = Fill(1),
                 .content = Make<Frame>({.content = nameSlot,
                                         .brush = {.mode = BrushMode::None},
                                         .padding = {5, 6, 5, 0},
                                         .verticalAlignment = StackAlignment::Start,
                                         .common = {.clipToBounds = true}})},
                {.content = Make<Frame>({.content = kind,
                                         .brush = {.mode = BrushMode::None},
                                         .padding = {5, 0, 5, 5}})}};
            auto face = Build<VerticalStack>({.slots = card, .common = {.clipToBounds = true}});
            if (!face) {
                continue;
            }

            content = Sized(context_, face.Value().AsSharedPtr(),
                            {TileWidth, TileWidth + TileInfoHeight});
        } else {
            const StackPanel::SlotArgs row[] = {
                {.size = Fixed(IconGutter), .align = StackAlignment::Center, .content = glyph},
                {.size = Fill(1), .align = StackAlignment::Center, .content = nameSlot},
                {.size = Fixed(TypeWidth), .align = StackAlignment::Center, .content = kind},
                {.size = Fixed(FolderWidth),
                 .align = StackAlignment::Center,
                 .content = MakeText(context_, assets[item.parent].name.View(), SmallFont)}};
            content = Make<HorizontalStack>(
                {.slots = Span<const StackPanel::SlotArgs>(row, view == View::Columns ? 4 : 3),
                 .common = {.clipToBounds = true}});
        }

        if (!content.element || !button.TryAddChild(content.element)) {
            continue;
        }

        (void)button.SetContentPadding(grid ? Vec4{2, 2, 2, 2} : Vec4{4, 3, 4, 3});
        button.SetContentAlignment(StackAlignment::Fill, StackAlignment::Fill);
        button.select = Delegate<void()>::CreateLambda([this, key]() noexcept { Select(key); });
        button.open = Delegate<void()>::CreateLambda([this, key]() noexcept { Open(key); });
        button.contextClick = ContextClick::CreateLambda(
            [this, key](Vec2 point, uint32 user) noexcept { ShowContext(key, point, user); });
        if (!assetNames.TryReserve(shown.Size() + 1) || !shown.TryReserve(shown.Size() + 1) ||
            !tiles->TryAddSlot(tile.Value(), {.forceNewLine = !grid, .fillEmptySpace = !grid})) {
            continue;
        }

        (void)shown.TryPushBack(key);
        (void)assetNames.TryPushBack(nameSlot.Value());
    }

    if (!Has(shown, selected)) {
        selected = None;
    }

    Select(selected);
}

void ContentBrowser::Select(int key) noexcept {
    selected = key;
    for (usize i = 0; i < shown.Size(); ++i) {
        auto& tile = static_cast<AssetTile&>(*tiles->ChildAt(i));
        (void)tile.SetStyle(ItemStyle(shown[i] == key, view == View::Tiles &&
                                                           assets[shown[i]].kind != Kind::Folder));
    }

    Status();
}

void ContentBrowser::Status() noexcept {
    StringBuilder<> line(allocator_);
    if (!line.TryAppendFormat("{} {}", shown.Size(), shown.Size() == 1 ? "item" : "items")) {
        return;
    }

    if (selected != None) {
        (void)line.TryAppend("  (1 selected)");
    }

    (void)context_.text.SetText(*status, line.View(), SmallFont);
}

} // namespace

Result<SharedPtr<Element>> BuildContentBrowserPage(GalleryContext& context) noexcept {
    auto browser = SharedPtr<ContentBrowser>::TryMake(context.allocator, context);
    if (!browser) {
        return Result<SharedPtr<Element>>::Failure(browser.Error());
    }

    auto ready = browser.Value()->Initialize();
    return ready ? Result<SharedPtr<Element>>::Success(browser.Value())
                 : Result<SharedPtr<Element>>::Failure(ready.Error());
}

} // namespace rocks::ui::gallery

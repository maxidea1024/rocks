#include "../../GraphView/Tests/GraphViewTestShaper.h"
#include "../Private/MaterialNodeFavorites.h"
#include "../Private/MaterialNodeKeys.h"
#include "../Private/MaterialPalette.h"
#include "../Private/MaterialPaletteFeed.h"
#include "MaterialFunctionLibraryTestBench.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorFramework/Shell/ShellAssetEvents.h>
#include <GraphView/GraphActionMenu.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphMutatorModel.h>
#include <GraphView/GraphPalette.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Text/TextLabel.h>

// Palette와 노드 메뉴에 항목을 대는 쪽의 시험이다(Docs/Design/MaterialEditor 9.2절 MEN1–MEN2c):
// 노드·함수·주석 항목, 색인이 바뀌면 다시 모으고 열린 메뉴를 닫기, 핀에서 연 메뉴 거르기, 멈추면
// 알림과 항목을 놓기.
#if ROCKS_WITH_EDITOR_DATA

namespace material_palette_feed_tests_file {

using namespace rocks;
using namespace rocks::editor::test;
using editor::GraphActionMenu;
using editor::GraphCanvas;
using editor::GraphMutatorModel;
using editor::GraphPalette;
using editor::GraphPinRef;
using editor::MaterialPaletteFeed;
using editor::ShellAssetEvents;

namespace {

constexpr uint64 FeedBlendId = 4410;
constexpr uint64 FeedSampleId = 4411;
constexpr uint64 FeedLaterId = 4412;
constexpr Guid FeedGraph{0x4d50, 1};
constexpr Guid FeedConstant{0x4d50, 2};
constexpr Guid FeedSeed{0x4d50, 3};
constexpr Vec2 FeedViewport{800, 600};
constexpr Vec2 FeedMenuPoint{300, 300};
// 키로 만드는 노드의 수다(9.2절 MEN4의 표).
constexpr usize FeedKeyCount = 21;

struct FeedBench {
    explicit FeedBench(StringView domain = "Material") noexcept
        : events(library.env.allocator), document(library.env.allocator),
          layout(library.env.allocator), ids(FeedSeed.high, FeedSeed), app(library.env.allocator),
          bindings(library.env.allocator), favorites(library.env.allocator),
          feed(library.env.allocator), paletteApp(library.env.allocator) {
        auto commands =
            SharedPtr<ui::CommandSet>::TryMake(library.env.allocator, library.env.allocator);
        ok = library.ok && commands && MakeCanvas(domain);
        if (ok) {
            nodeCommands = commands.Value();
        }
    }

    // Constant 노드 하나인 그래프를 캔버스로 연다.
    bool MakeCanvas(StringView domain) noexcept {
        Allocator& allocator = library.env.allocator;
        document.domain = library.Intern(domain);
        document.mainGraph = FeedGraph;
        Graph main(allocator);
        main.id = FeedGraph;
        GraphNode node(allocator);
        node.id = FeedConstant;
        node.type = library.Intern("Material.Constant");
        node.typeSchemaVersion = 1;
        const material::MaterialNodeDefinition* definition =
            library.catalog.Catalog().Find(node.type);
        if (definition == nullptr) {
            return false;
        }

        auto bytes = NodePropertyWriter(allocator, definition->propertiesSchema()).Finish();
        GraphLayout place(allocator);
        place.graph = FeedGraph;
        NodeLayout spot(allocator);
        spot.node = FeedConstant;
        if (!bytes || !node.properties.bytes.TryAppend(bytes.Value().View()) ||
            !main.nodes.TryPushBack(Move(node)) || !place.nodes.TryPushBack(Move(spot)) ||
            !document.graphs.TryPushBack(Move(main)) || !layout.graphs.TryPushBack(Move(place))) {
            return false;
        }

        auto model = GraphMutatorModel::TryMake(allocator, document, layout,
                                                library.catalog.MutableRegistry(), ids);
        auto madeShaper = SharedPtr<GraphViewTestShaper>::TryMake(allocator, allocator);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!model || !madeShaper || !overlay) {
            return false;
        }

        shaper = SharedPtr<ui::TextShaper>(madeShaper.Value());
        auto element = SharedPtr<GraphCanvas>::TryMake(allocator, allocator, shaper);
        if (!element || !overlay.Value()->TryAddChild(element.Value()) ||
            !element.Value()->SetModel(model.Value())) {
            return false;
        }

        canvas = element.Value();
        root = overlay.Value();
        app.SetRoot(root);
        return Paint();
    }

    bool Paint() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(ui::Geometry::Root(FeedViewport, {}), 1));
    }

    Result<void> Start() noexcept {
        return feed.Start({.registry = library.catalog.Registry(),
                           .nodes = library.catalog.Catalog(),
                           .index = library.project.index,
                           .events = &events,
                           .nodeCommands = nodeCommands,
                           .bindings = &bindings,
                           .favorites = &favorites},
                          *canvas, shaper);
    }

    bool PaletteLists(StringView name) const noexcept {
        const GraphPalette& actions = *feed.Palette()->Actions();
        for (usize index = 0; index < actions.EntryCount(); ++index) {
            if (actions.EntryAt(index).displayName == name) {
                return true;
            }
        }

        return false;
    }

    // 열린 노드 메뉴에 이름이 name인 항목이 있는지다.
    bool MenuLists(StringView name) const noexcept {
        const GraphActionMenu* menu = canvas->OpenedActionMenu();
        for (usize index = 0; menu != nullptr && index < menu->EntryCount(); ++index) {
            if (menu->EntryAt(index).displayName == name) {
                return true;
            }
        }

        return false;
    }

    // Palette의 name 행에 보이는 키 글자다(없으면 빈 글). 검색해서 행을 보이게 한다.
    StringView KeyTextOf(StringView name) noexcept {
        if (!paletteRoot) {
            auto overlay =
                SharedPtr<ui::Overlay>::TryMake(library.env.allocator, library.env.allocator);
            if (!overlay || !overlay.Value()->TryAddChild(feed.Palette())) {
                return "?";
            }

            paletteRoot = overlay.Value();
            paletteApp.SetRoot(paletteRoot);
        }

        GraphPalette& actions = *feed.Palette()->Actions();
        if (!actions.SetSearch(name) ||
            !paletteApp.UpdatePaintCache(ui::Geometry::Root(FeedViewport, {}), 1)) {
            return "?";
        }

        ui::TreeView& tree = *actions.Tree();
        for (usize row = 0; row < tree.RowCount(); ++row) {
            const uint64 key = tree.ItemAtRow(row).key;
            if (actions.IsCategoryKey(key) || actions.KeyLabel(key) != name) {
                continue;
            }

            ui::Element* element = tree.ChildAt(row);
            ui::Element* last = element->ChildAt(element->ChildCount() - 1);
            return last->GetVisibility() == ui::Visibility::Collapsed
                       ? StringView()
                       : ui::StaticElementCast<ui::TextLabel>(*last).GetText();
        }

        return "?";
    }

    // 캔버스에 초점을 주고 key를 누른 채 at을 클릭한다.
    bool KeyClick(input::Key key, Vec2 at) noexcept {
        ui::PointerEvent down{ui::PointerEventType::Down, at};
        ui::PointerEvent up{ui::PointerEventType::Up, at};
        return app.SetFocus(0, canvas) && app.RouteKey(0, input::InputEvent::KeyDown(key)) &&
               app.RoutePointer(down) && app.RoutePointer(up) &&
               app.RouteKey(0, input::InputEvent::KeyUp(key)) && Paint();
    }

    usize NodeCount() noexcept {
        auto read = canvas->Model()->Read();
        return read ? read.Value().View().FindGraph(FeedGraph)->nodes.Size() : usize{0};
    }

    LibraryBench library;
    ShellAssetEvents events;
    GraphDocument document;
    GraphDocumentLayout layout;
    SeededGraphIdSource ids;
    SharedPtr<ui::TextShaper> shaper;
    SharedPtr<GraphCanvas> canvas;
    SharedPtr<ui::Overlay> root;
    ui::Application app;
    SharedPtr<ui::CommandSet> nodeCommands;
    ui::BindingManager bindings;
    editor::MaterialNodeFavorites favorites;
    MaterialPaletteFeed feed;
    // Palette만 그리는 앱이다(항목의 글은 feed가 쥐므로 먼저 부서진다).
    SharedPtr<ui::Overlay> paletteRoot;
    ui::Application paletteApp;
    bool ok = false;
};

bool AddFeedFunction(FeedBench& bench, StringView path, uint64 id, FunctionInputType input,
                     bool withOutput) noexcept {
    return bench.library.Add(path, id, input, withOutput, [](MaterialFunction&) noexcept {});
}

} // namespace

// 노드·함수·주석이 든다. 결과 노드는 빠진다. 색인이 바뀌면 다시 모으고 열린 메뉴를 닫는다.
TEST(MaterialPaletteFeed_FollowsTheIndex) {
    FeedBench bench;
    REQUIRE(bench.ok);
    REQUIRE(
        AddFeedFunction(bench, "/Game/MF_Blend", FeedBlendId, FunctionInputType::Vector3, true));
    CHECK(!bench.feed.Palette());
    REQUIRE(bench.Start());
    CHECK(bench.Start().Error() == ErrorCode::AlreadyExists);
    CHECK(bench.PaletteLists("Multiply") && bench.PaletteLists("MF_Blend"));
    CHECK(bench.PaletteLists("New Comment") && !bench.PaletteLists("MF_Later"));
    for (usize index = 0; index < bench.feed.Palette()->Actions()->EntryCount(); ++index) {
        const Name type = bench.feed.Palette()->Actions()->EntryAt(index).nodeType;
        const material::MaterialNodeDefinition* definition =
            bench.library.catalog.Catalog().Find(type);
        CHECK(definition == nullptr ||
              !material::HasNodeFlag(definition->flags,
                                     material::MaterialNodeFlags::HiddenFromPalette));
    }

    // 목록이 그대로면 열린 메뉴를 두고, 달라지면 닫는다.
    REQUIRE(bench.canvas->OpenActionMenu(FeedMenuPoint, {}));
    CHECK(bench.MenuLists("MF_Blend") && !bench.MenuLists("MF_Later"));
    bench.events.Publish(1);
    CHECK(bench.canvas->ActionMenuOpen());
    REQUIRE(AddFeedFunction(bench, "/Game/MF_Later", FeedLaterId, FunctionInputType::Scalar, true));
    bench.events.Publish(2);
    CHECK(!bench.canvas->ActionMenuOpen());
    CHECK(bench.PaletteLists("MF_Later"));
    REQUIRE(bench.canvas->OpenActionMenu(FeedMenuPoint, {}));
    CHECK(bench.MenuLists("MF_Later"));
}

// 함수의 입출력 노드는 함수 그래프의 Palette에만 나온다. 즐겨 찾는 것도 그렇다.
TEST(MaterialPaletteFeed_ListsNodesOfTheGraph) {
    struct Case {
        StringView domain;
        bool isFunction;
    };

    for (const Case& each : {Case{"Material", false}, Case{"MaterialFunction", true}}) {
        FeedBench bench(each.domain);
        REQUIRE(bench.ok);
        REQUIRE(bench.favorites.Set("Material.FunctionInput", true));
        REQUIRE(bench.Start());
        CHECK(bench.PaletteLists("Function Input") == each.isFunction);
        CHECK(bench.PaletteLists("Function Output") == each.isFunction);
        CHECK(bench.PaletteLists("Multiply"));
        const GraphPalette& actions = *bench.feed.Palette()->Actions();
        usize favorites = 0;
        for (usize index = 0; index < actions.EntryCount(); ++index) {
            favorites += actions.EntryAt(index).category == "Favorites" ? 1 : 0;
        }

        CHECK(favorites == (each.isFunction ? 1u : 0u));
    }
}

// 함수 그래프에서는 어느 핀에서 끌어도 Function Input을 만들 수 있고, 그 핀의 종류가 된다.
TEST(MaterialPaletteFeed_FunctionInputTakesThePin) {
    constexpr Guid Break{0x4d50, 10};
    FeedBench bench("MaterialFunction");
    REQUIRE(bench.ok);
    REQUIRE(bench.Start());
    Allocator& allocator = bench.library.env.allocator;
    const Name type = bench.library.Intern("Material.BreakAttributes");
    const material::MaterialNodeDefinition* definition = bench.library.catalog.Catalog().Find(type);
    REQUIRE(definition != nullptr);
    GraphNode node(allocator);
    node.id = Break;
    node.type = type;
    node.typeSchemaVersion = 1;
    if (definition->propertiesSchema != nullptr) {
        auto bytes = NodePropertyWriter(allocator, definition->propertiesSchema()).Finish();
        REQUIRE(bytes);
        node.properties.bytes = Move(bytes.Value());
    }

    NodeLayout place(allocator);
    place.node = Break;
    GraphCommandList list(allocator);
    REQUIRE(list.InsertNode(FeedGraph, node, place));
    REQUIRE(bench.canvas->Model()->Execute(list, Text(Invariant("Add"))).IsSuccess());

    Name attributes;
    {
        auto read = bench.canvas->Model()->Read();
        REQUIRE(read);
        const GraphReadView view = read.Value().View();
        const Graph* graph = view.FindGraph(FeedGraph);
        PinList pins(allocator);
        REQUIRE(view.CollectPins(*graph, *view.FindNode(*graph, Break), pins));
        for (const PinDescriptor& pin : pins.View()) {
            if (pin.direction == PinDirection::Input) {
                attributes = pin.key;
            }
        }
    }

    REQUIRE(!attributes.IsNone());
    const GraphPinRef from[] = {{Break, attributes, PinDirection::Input}};
    REQUIRE(bench.canvas->OpenActionMenu(FeedMenuPoint, from));
    CHECK(bench.MenuLists("Function Input"));
    CHECK(!bench.MenuLists("Multiply"));
}

// 핀에서 연 메뉴에는 그 핀과 이을 수 있는 함수만 나온다.
TEST(MaterialPaletteFeed_MenuFiltersByPin) {
    FeedBench bench;
    REQUIRE(bench.ok);
    REQUIRE(
        AddFeedFunction(bench, "/Game/MF_Blend", FeedBlendId, FunctionInputType::Vector3, true));
    REQUIRE(AddFeedFunction(bench, "/Game/MF_Sample", FeedSampleId, FunctionInputType::Texture2D,
                            true));
    REQUIRE(bench.Start());
    const GraphPinRef pins[] = {
        {FeedConstant, bench.library.Intern("Result"), PinDirection::Output}};
    REQUIRE(bench.canvas->OpenActionMenu(FeedMenuPoint, pins));
    CHECK(bench.MenuLists("MF_Blend") && !bench.MenuLists("MF_Sample"));
}

// 핀을 채운 Convert는 Palette와 메뉴에 저마다 한 번 나온다. 끈 핀과 이을 수 있는 것만 남는다.
TEST(MaterialPaletteFeed_ListsConvertPresets) {
    constexpr StringView Names[] = {"Make Vector2", "Make Vector3", "Make Vector4",
                                    "Break Float2", "Break Float3", "Break Float4"};
    FeedBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.favorites.Set("Material.Convert", true));
    REQUIRE(bench.Start());
    const GraphPalette& actions = *bench.feed.Palette()->Actions();
    StringView category;
    usize favorites = 0;
    for (usize index = 0; index < actions.EntryCount(); ++index) {
        const nodegraph::GraphActionEntry& entry = actions.EntryAt(index);
        favorites += entry.category == "Favorites" ? 1 : 0;
        if (entry.displayName == "Convert" && !(entry.category == "Favorites")) {
            category = entry.category;
        }
    }

    CHECK(favorites == 1u);
    for (const StringView name : Names) {
        usize listed = 0;
        for (usize index = 0; index < actions.EntryCount(); ++index) {
            const nodegraph::GraphActionEntry& entry = actions.EntryAt(index);
            listed += entry.displayName == name && entry.category == category ? 1 : 0;
        }

        CHECK(listed == 1u);
    }

    const GraphPinRef pins[] = {
        {FeedConstant, bench.library.Intern("Result"), PinDirection::Output}};
    REQUIRE(bench.canvas->OpenActionMenu(FeedMenuPoint, {}));
    CHECK(bench.MenuLists("Make Vector2") && bench.MenuLists("Break Float4"));
    REQUIRE(bench.canvas->OpenActionMenu(FeedMenuPoint, pins));
    CHECK(bench.MenuLists("Make Vector3"));
}

// 문서의 재경유 선언은 노드 메뉴 맨 위의 "Named Reroutes"에 나온다. 사용 노드에는 입력이 없으므로
// 출력 핀에서 연 메뉴에는 없다.
TEST(MaterialPaletteFeed_ListsNamedReroutes) {
    constexpr Guid Declaration{0x4d50, 9};
    FeedBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Start());
    REQUIRE(bench.canvas->OpenActionMenu(FeedMenuPoint, {}));
    CHECK(!bench.MenuLists("Glow"));
    bench.canvas->CloseActionMenu();

    const Name type = bench.library.Intern("Material.NamedRerouteDeclaration");
    Allocator& allocator = bench.library.env.allocator;
    NodePropertyWriter writer(allocator,
                              bench.library.catalog.Catalog().Find(type)->propertiesSchema());
    REQUIRE(writer.WriteText("name", "Glow"));
    auto bytes = writer.Finish();
    REQUIRE(bytes);
    GraphNode node(allocator);
    node.id = Declaration;
    node.type = type;
    node.typeSchemaVersion = 1;
    node.properties.bytes = Move(bytes.Value());
    NodeLayout place(allocator);
    place.node = Declaration;
    GraphCommandList list(allocator);
    REQUIRE(list.InsertNode(FeedGraph, node, place));
    REQUIRE(bench.canvas->Model()->Execute(list, Text(Invariant("Add"))).IsSuccess());

    REQUIRE(bench.canvas->OpenActionMenu(FeedMenuPoint, {}));
    const GraphActionMenu* menu = bench.canvas->OpenedActionMenu();
    REQUIRE(menu != nullptr);
    CHECK(menu->EntryAt(0).displayName == "Glow" && menu->EntryAt(0).hostItem == Declaration);
    CHECK(menu->EntryAt(0).category == "Named Reroutes");
    const GraphPinRef output[] = {
        {FeedConstant, bench.library.Intern("Result"), PinDirection::Output}};
    REQUIRE(bench.canvas->OpenActionMenu(FeedMenuPoint, output));
    CHECK(!bench.MenuLists("Glow"));
    const GraphPinRef input[] = {{Declaration, bench.library.Intern("Input"), PinDirection::Input}};
    REQUIRE(bench.canvas->OpenActionMenu(FeedMenuPoint, input));
    CHECK(bench.MenuLists("Glow"));
}

// 즐겨 찾는 노드는 제 분류와 Favorites에 함께 나온다. 핀에서 연 메뉴에서는 이을 수 있는 것만이다.
// 없는 종류는 목록에만 남는다.
TEST(MaterialPaletteFeed_ListsFavorites) {
    FeedBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.favorites.Set("Material.Multiply", true) &&
            bench.favorites.Set("Material.NoSuchNode", true));
    REQUIRE(bench.Start());
    const auto countFavorites = [&bench]() noexcept {
        const GraphPalette& actions = *bench.feed.Palette()->Actions();
        usize count = 0;
        for (usize index = 0; index < actions.EntryCount(); ++index) {
            count += actions.EntryAt(index).category == "Favorites" ? 1 : 0;
        }

        return count;
    };
    const usize entries = bench.feed.Palette()->Actions()->EntryCount();
    CHECK(countFavorites() == 1);
    REQUIRE(bench.favorites.Set("Material.TextureObject", true));
    CHECK(countFavorites() == 1);
    bench.feed.Update();
    CHECK(countFavorites() == 2);
    CHECK(bench.feed.Palette()->Actions()->EntryCount() == entries + 1);

    const auto countInMenu = [&bench](Span<const GraphPinRef> pins) noexcept {
        usize count = 0;
        if (bench.canvas->OpenActionMenu(FeedMenuPoint, pins)) {
            const GraphActionMenu* menu = bench.canvas->OpenedActionMenu();
            for (usize index = 0; menu != nullptr && index < menu->EntryCount(); ++index) {
                count += menu->EntryAt(index).category == "Favorites" ? 1 : 0;
            }

            bench.canvas->CloseActionMenu();
        }

        return count;
    };
    CHECK(countInMenu({}) == 2);
    const GraphPinRef pins[] = {
        {FeedConstant, bench.library.Intern("Result"), PinDirection::Output}};
    CHECK(countInMenu(pins) == 1);

    REQUIRE(bench.favorites.Set("Material.Multiply", false) &&
            bench.favorites.Set("Material.TextureObject", false));
    bench.feed.Update();
    CHECK(countFavorites() == 0 && bench.favorites.Types().Size() == 1);
}

// 멈추면 메뉴에 함수가 더 나오지 않고, Palette가 비며, 알림을 받지 않는다. 두 번 멈춰도 된다.
TEST(MaterialPaletteFeed_StopLetsGo) {
    FeedBench bench;
    REQUIRE(bench.ok);
    REQUIRE(
        AddFeedFunction(bench, "/Game/MF_Blend", FeedBlendId, FunctionInputType::Vector3, true));
    REQUIRE(bench.Start());
    REQUIRE(bench.canvas->OpenActionMenu(FeedMenuPoint, {}));
    bench.feed.Stop();
    bench.feed.Stop();
    CHECK(!bench.canvas->ActionMenuOpen());
    CHECK(bench.feed.Palette()->Actions()->EntryCount() == 0);
    REQUIRE(AddFeedFunction(bench, "/Game/MF_Later", FeedLaterId, FunctionInputType::Scalar, true));
    bench.events.Publish(1);
    CHECK(bench.feed.Palette()->Actions()->EntryCount() == 0);
    REQUIRE(bench.canvas->OpenActionMenu(FeedMenuPoint, {}));
    CHECK(bench.MenuLists("Multiply") && !bench.MenuLists("MF_Blend"));
}

// 키는 노드 메뉴에 있는 종류를 만들고, 명령 이름은 그 종류의 메뉴 이름이다. 겹치는 키가 없다.
TEST(MaterialPaletteFeed_NodeKeyTable) {
    FeedBench bench;
    REQUIRE(bench.ok);
    REQUIRE(editor::DefineMaterialNodeCommands(*bench.nodeCommands));
    CHECK(bench.nodeCommands->Commands().Size() == FeedKeyCount);
    editor::MaterialNodeKeys keys(bench.library.env.allocator);
    REQUIRE(keys.Start(bench.library.catalog.Registry(), bench.nodeCommands, bench.bindings,
                       editor::MaterialNodeKeys::ChangedHandler::CreateLambda([]() noexcept {})));
    for (const ui::CommandInfo& info : bench.nodeCommands->Commands()) {
        const ui::KeyChord chord = bench.bindings.Chords(info).primary;
        const Optional<GraphActionEntry> entry = keys.EntryOf(chord);
        REQUIRE(entry);
        const RegisteredNodeType* type =
            bench.library.catalog.Registry().FindNodeType(bench.document.domain, entry->nodeType);
        REQUIRE(type != nullptr);
        CHECK(type->descriptor.menu.displayName == entry->displayName);
        CHECK(info.label.SourcePattern() == entry->displayName);
        CHECK(!keys.TextOf(*entry).IsEmpty());
    }

    CHECK(!keys.EntryOf({.key = input::Key::A, .control = true}));
    CHECK(!keys.EntryOf({.key = input::Key::R, .shift = true, .alt = true}));
    keys.Stop();
    CHECK(!keys.EntryOf({.key = input::Key::A}));
}

// 단축키를 바꾸면 만드는 키와 Palette 글자가 함께 바뀐다. 멈추면 모두 놓는다.
TEST(MaterialPaletteFeed_KeysFollowBindings) {
    FeedBench bench;
    REQUIRE(bench.ok);
    REQUIRE(editor::DefineMaterialNodeCommands(*bench.nodeCommands));
    REQUIRE(bench.bindings.Register(*bench.nodeCommands));
    REQUIRE(bench.Start());
    CHECK(bench.KeyTextOf("Multiply") == "M" && bench.KeyTextOf("Constant3") == "3");
    CHECK(bench.KeyTextOf("New Comment").IsEmpty() && bench.KeyTextOf("Sine").IsEmpty());

    const Vec2 spot{480, 320};
    const usize before = bench.NodeCount();
    CHECK(bench.KeyClick(input::Key::M, spot) && bench.NodeCount() == before + 1);
    const ui::CommandInfo* multiply = nullptr;
    for (const ui::CommandInfo& info : bench.nodeCommands->Commands()) {
        if (info.label.SourcePattern() == "Multiply") {
            multiply = &info;
        }
    }

    REQUIRE(multiply != nullptr);
    REQUIRE(bench.bindings.SetChord(*multiply, ui::CommandPrimarySlot, {.key = input::Key::K}));
    CHECK(bench.KeyTextOf("Multiply") == "K");
    const Vec2 next = spot + Vec2{0, 160};
    CHECK(bench.KeyClick(input::Key::M, next) && bench.NodeCount() == before + 1);
    CHECK(bench.KeyClick(input::Key::K, next) && bench.NodeCount() == before + 2);

    bench.feed.Stop();
    CHECK(bench.KeyClick(input::Key::K, {640, 80}) && bench.NodeCount() == before + 2);
    REQUIRE(bench.bindings.SetChord(*multiply, ui::CommandPrimarySlot, {.key = input::Key::J}));
    bench.bindings.Unregister(*bench.nodeCommands);
}

} // namespace material_palette_feed_tests_file

#endif // ROCKS_WITH_EDITOR_DATA

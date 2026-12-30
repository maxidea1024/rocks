#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshDetailsTestSupport.h"

#include <EditorFramework/Shell/AssetBrowsingProvider.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>

#include <MaterialSchema/Nodes/Texture/TextureSampleProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleProperties.h>
#include <NodeGraph/GraphDocument.h>
#include <ObjectSerialization/StructRecord.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

// 슬롯 줄의 텍스처 메뉴 시험이다(Docs/Design/MeshEditor 8.7.1절 6): 세 상태의 켜짐과 툴팁, 항목
// 이름과 순서, 고르면 찾아가기, 실행 취소 기록 보존, 머티리얼 바꾸기(다음 프레임)·머티리얼 편집
// 뒤 맞추기, 에셋 문맥이 없을 때.
namespace mesh_details_texture_tests_file {

using namespace mesh_details_test;

namespace {

constexpr uint64 BrickId = 7311;
constexpr uint64 AshId = 7312;
constexpr StringView BrowserPanel = "test.browser";
constexpr Guid MainGraphId{0x10, 1};
constexpr Guid OutputNodeId{0x11, 1};
constexpr Guid UnlitNodeId{0x11, 2};
constexpr Guid SumNodeId{0x11, 3};
constexpr Guid BrickNodeId{0x11, 4};
constexpr Guid AshNodeId{0x11, 5};

constexpr StringView NoMaterialTip = "Find the material's textures in the Asset Browser";
constexpr StringView NoTextureTip =
    "Find the material's textures in the Asset Browser (no texture)";
constexpr StringView RedTip = "Find M_Red's textures in the Asset Browser";

class TestBrowser final : public editor::AssetBrowsingProvider {
public:
    Result<void> SelectedAssets(Array<AssetId>&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> ShowAssets(Span<const AssetId> assets) noexcept override {
        ++shows;
        shown = assets[0];
        return Result<void>::Success();
    }

    Result<void> ImportInto(StringView) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> BeginCreate(editor::AssetInlineCreateArgs&&) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    uint32 shows = 0;
    AssetId shown{};
};

// M_Red 그래프 짓기다(노드 둘의 텍스처를 더해 Unlit Emissive로 낸다).
struct GraphWriter {
    bool Node(Guid id, StringView type, Array<uint8>* bytes = nullptr) noexcept {
        nodegraph::GraphNode node(scene.Registry().ObjectAllocator());
        auto name = scene.Registry().Names()->TryIntern(type);
        if (!name) {
            return false;
        }

        node.id = id;
        node.type = name.Value();
        node.typeSchemaVersion = 1;
        return (bytes == nullptr || node.properties.bytes.TryAppend(bytes->View())) &&
               graph.nodes.TryPushBack(Move(node));
    }

    bool Sample(Guid id, uint64 texture) noexcept {
        ObjectRegistry& registry = scene.Registry();
        material::TextureSampleProperties properties(registry.ObjectAllocator());
        properties.texture.assetId = FixedId(texture);
        auto type = scene.env.types.AcquireValueType(
            GeneratedType<material::TextureSampleProperties>::Id(), TypeKind::Struct);
        if (!type) {
            return false;
        }

        auto saved =
            SaveStructRecord(scene.allocator, registry, scene.Access(), type.Value(), &properties);
        return saved && Node(id, "Material.TextureSample", &saved.Value());
    }

    bool Connect(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        NamePool& names = *scene.Registry().Names();
        auto fromName = names.TryIntern(fromPin);
        auto toName = names.TryIntern(toPin);
        if (!fromName || !toName) {
            return false;
        }

        nodegraph::GraphEdge edge;
        edge.fromNode = from;
        edge.fromPin = fromName.Value();
        edge.toNode = to;
        edge.toPin = toName.Value();
        return graph.edges.TryPushBack(edge).IsOk();
    }

    Scene& scene;
    nodegraph::Graph& graph;
};

// 텍스처 둘(T_brick·T_Ash — 닫아 둔다)과 셸 브라우저 연결을 더한 장면이다.
struct TextureScene : Scene {
    TextureScene() noexcept : browsing(allocator) {
        ready = ready && Create("/Game/T_brick", ObjectTypeIdOf<Texture2D>(), BrickId) &&
                Create("/Game/T_Ash", ObjectTypeIdOf<Texture2D>(), AshId) &&
                assets.session.Packages().Close(FixedId(BrickId)).IsOk() &&
                assets.session.Packages().Close(FixedId(AshId)).IsOk() &&
                browsing.AddProvider(browser, nullptr, BrowserPanel).IsOk();
    }

    ~TextureScene() noexcept {
        browsing.RemoveProvider(browser);
    }

    // M_Red 그래프를 새로 쓴다: Unlit만, 또는 두 텍스처의 합 → Emissive.
    bool WriteRed(bool textured) noexcept {
        auto borrowed = Registry().ResolveForWrite<Material>(Access(), red);
        auto value =
            borrowed ? borrowed.Value().Get() : Result<Material*>::Failure(borrowed.Error());
        auto domain = Registry().Names()->TryIntern("Material");
        if (!value || !domain) {
            return false;
        }

        nodegraph::GraphDocument& document = value.Value()->graph;
        document.graphs.Clear();
        document.domain = domain.Value();
        document.mainGraph = MainGraphId;
        nodegraph::Graph main(Registry().ObjectAllocator());
        main.id = MainGraphId;
        GraphWriter writer{*this, main};
        bool written = writer.Node(OutputNodeId, "Material.Output") &&
                       writer.Node(UnlitNodeId, "Material.SurfaceUnlit") &&
                       writer.Connect(UnlitNodeId, "Result", OutputNodeId, "Surface");
        if (textured) {
            written = written && writer.Sample(BrickNodeId, BrickId) &&
                      writer.Sample(AshNodeId, AshId) && writer.Node(SumNodeId, "Material.Add") &&
                      writer.Connect(BrickNodeId, "RGB", SumNodeId, "A") &&
                      writer.Connect(AshNodeId, "RGB", SumNodeId, "B") &&
                      writer.Connect(SumNodeId, "Result", UnlitNodeId, "EmissiveColor");
        }

        return written && document.graphs.TryPushBack(Move(main)).IsOk();
    }

    bool IsOpen(uint64 id) noexcept {
        return assets.session.Packages().Find(FixedId(id)) != nullptr;
    }

    editor::ShellAssetBrowsing browsing;
    TestBrowser browser;
};

ui::ComboButton* TexturesOf(const SharedPtr<ui::Element>& value) noexcept {
    ui::Element* content = value ? value->ChildAt(EntryContentChild) : nullptr;
    return content != nullptr ? ui::ElementCast<ui::ComboButton>(content->ChildAt(TexturesChild))
                              : nullptr;
}

} // namespace

// 머티리얼 없음 → 꺼짐, 텍스처 없는 머티리얼 → 꺼짐, 텍스처가 있으면 켜짐이고 툴팁이 셋 다 다르다.
// 항목은 대소문자를 가리지 않는 이름 순이고, 고르면 그 에셋을 찾아간다. 닫힌 텍스처 패키지를
// 열어도 실행 취소 기록은 그대로다(툴팁·메뉴·고르기 뒤 모두).
TEST(MeshDetailsTextures_StatesAndMenu) {
    TextureScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.WriteRed(false));
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    details.view->SetAssetContext({.assets = &scene.assets.session, .browsing = &scene.browsing});
    REQUIRE(details.view->SetTargets(details.args));

    SharedPtr<ui::Element> value = details.MakeValue(scene.allocator, "Element0");
    ui::ComboButton* combo = TexturesOf(value);
    REQUIRE(combo != nullptr);
    CHECK(!combo->IsEnabled());
    CHECK(TipShows(combo, NoMaterialTip));
    CHECK(!combo->IsEnabled());

    details.layout->SetSlotMaterial(0, scene.red);
    const auto undoCount = [&]() noexcept { return scene.boxDoc->History().UndoCount(); };
    REQUIRE(undoCount() == 1);
    value = details.MakeValue(scene.allocator, "Element0");
    combo = TexturesOf(value);
    REQUIRE(combo != nullptr);
    CHECK(!combo->IsEnabled());
    CHECK(TipShows(combo, NoTextureTip));

    // 다른 창에서 머티리얼을 고치면 툴팁을 열 때 맞춘다.
    REQUIRE(scene.WriteRed(true));
    CHECK(!combo->IsEnabled());
    CHECK(!scene.IsOpen(BrickId));
    CHECK(TipShows(combo, RedTip));
    CHECK(combo->IsEnabled());
    CHECK(scene.IsOpen(BrickId));
    CHECK(scene.IsOpen(AshId));
    CHECK(undoCount() == 1);

    MenuBench bench(scene.allocator, value);
    REQUIRE(bench.Open(*combo));
    ui::MenuRow* first = FindPart<ui::MenuRow>(combo->MenuContent(),
                                               [](const ui::MenuRow&) noexcept { return true; });
    REQUIRE(first != nullptr);
    CHECK(first->LabelText() == StringView("T_Ash"));
    CHECK(TipShows(first, "Find this texture in the Asset Browser"));
    ui::MenuRow* brick = bench.Row(*combo, "T_brick");
    REQUIRE(brick != nullptr);
    CHECK(undoCount() == 1);
    brick->Invoke();
    CHECK(scene.browser.shows == 1);
    CHECK(scene.browser.shown == FixedId(BrickId));
    CHECK(undoCount() == 1);
    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
}

// 머티리얼을 바꾸면 다음 프레임에 켜짐이 따라간다: 문서 알림(실행 취소 적용 포함) 안에서는
// 번역하거나 패키지를 열지 않는다. 그래프가 빈 머티리얼은 텍스처 없음이다(Warning 없음).
TEST(MeshDetailsTextures_FollowsMaterial) {
    TextureScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.WriteRed(true));
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    WarningCapture warnings;
    details.layout->SetSlotMaterial(1, scene.red);
    details.layout->SetSlotMaterial(1, scene.blue);
    SharedPtr<ui::Element> value = details.MakeValue(scene.allocator, "Element1");
    ui::ComboButton* combo = TexturesOf(value);
    REQUIRE(combo != nullptr);
    CHECK(!combo->IsEnabled());
    MenuBench bench(scene.allocator, value);

    // 슬롯 1은 쓰는 섹션이 없어 행 구성이 그대로다: 같은 단추를 맞춘다.
    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
    CHECK(TexturesOf(value) == combo);
    CHECK(!scene.IsOpen(BrickId));
    bench.Frame();
    CHECK(scene.IsOpen(BrickId));
    CHECK(combo->IsEnabled());
    CHECK(scene.boxDoc->History().UndoCount() == 1);
    CHECK(scene.boxDoc->History().RedoCount() == 1);

    REQUIRE(scene.commands.Redo(scene.Header(scene.boxDoc)).IsSuccess());
    bench.Frame();
    CHECK(!combo->IsEnabled());
    details.layout->SetSlotMaterial(1, ObjectHandle{});
    CHECK(!combo->IsEnabled());
    details.layout->SetSlotMaterial(1, scene.red);
    bench.Frame();
    CHECK(combo->IsEnabled());
    CHECK(warnings.Take() == 0);

    // 브라우저 연결이 없으면 고를 때 Warning이다.
    REQUIRE(bench.Open(*combo));
    ui::MenuRow* brick = bench.Row(*combo, "T_brick");
    REQUIRE(brick != nullptr);
    brick->Invoke();
    CHECK(warnings.Take() == 1);
}

// 에셋 문맥이 없으면 단추는 켜진 채 Warning이고 메뉴가 빈다.
TEST(MeshDetailsTextures_CannotRead) {
    TextureScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.WriteRed(true));
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    details.layout->SetSlotMaterial(1, scene.red);
    details.view->SetAssetContext({});
    REQUIRE(details.view->SetTargets(details.args));
    WarningCapture warnings;
    SharedPtr<ui::Element> value = details.MakeValue(scene.allocator, "Element1");
    ui::ComboButton* combo = TexturesOf(value);
    REQUIRE(combo != nullptr);
    CHECK(combo->IsEnabled());
    CHECK(warnings.Take() == 1);
    CHECK(TipShows(combo, NoMaterialTip));
    CHECK(warnings.Take() == 1);
    MenuBench bench(scene.allocator, value);
    REQUIRE(bench.Open(*combo));
    CHECK(FindPart<ui::MenuRow>(combo->MenuContent(),
                                [](const ui::MenuRow&) noexcept { return true; }) == nullptr);
    CHECK(warnings.Take() == 1);
}

// 창이 닫힌 뒤(Release) 옛 단추는 아무것도 하지 않는다.
TEST(MeshDetailsTextures_AfterRelease) {
    TextureScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.WriteRed(true));
    Details details(scene, MeshEditorKind::Static, scene.boxDoc, scene.box);
    REQUIRE(details.ready);
    details.layout->SetSlotMaterial(1, scene.red);
    SharedPtr<ui::Element> value = details.MakeValue(scene.allocator, "Element1");
    ui::ComboButton* combo = TexturesOf(value);
    REQUIRE(combo != nullptr);
    details.layout->Release();
    CHECK(combo->MakeToolTip().Error() == ErrorCode::NotReady);
}

} // namespace mesh_details_texture_tests_file

#endif // ROCKS_WITH_EDITOR_DATA

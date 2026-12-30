#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../Private/NodePreviews/MaterialNodeChanges.h"
#include "../Private/NodePreviews/MaterialNodePicture.h"
#include "../Private/NodePreviews/MaterialNodePreviewBundles.h"
#include "../Private/NodePreviews/MaterialNodePreviews.h"
#include "../Private/NodePreviews/MaterialNodeTextures.h"
#include "../Private/Preview/MaterialEditorPreferences.h"
#include "MaterialNodeAssetsTestBench.h"

#include <Base/Compiler.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <ShaderCompiler/DevelopmentMaterialBundles.h>
#include <ShaderCore/ShaderLibrary.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiCore/Rendering/NullUiRenderer.h>

// 노드 안의 결과 그림 시험이다(Docs/Design/MaterialEditor 12.5b절): 바뀐 노드 고르기, 셰이더 묶음
// 올리기, 텍스처 잇기, 그림이 준비되어 바뀌는 순서.
#if ROCKS_WITH_EDITOR_DATA

namespace material_node_previews_tests_file {

using namespace material_node_assets_test;
using editor::MaterialNodeChanges;
using editor::MaterialNodePicture;
using editor::MaterialNodePreviewBundles;
using editor::MaterialNodePreviews;
using editor::MaterialNodeShaderState;
using editor::MaterialNodeTextureAccess;
using editor::MaterialNodeTextureReading;
using editor::MaterialNodeTextures;
using editor::MaterialNodeTextureState;

namespace {

constexpr uint64 PicturedMaterialId = 4330;
constexpr StringView PictureFormat = "D3D12_SM6";
constexpr Guid PictureOutput{0x4e50, 1};
constexpr Guid PictureConstant{0x4e50, 2};
constexpr Guid PictureSum{0x4e50, 3};
constexpr Guid PictureNormalize{0x4e50, 4};
constexpr Guid PictureTexture{0x4e50, 5};

// isRefusing인 동안 새 할당을 모두 실패로 돌려준다.
class RefusingAllocator final : public Allocator {
public:
    explicit RefusingAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        return isRefusing ? Result<void*>::Failure(ErrorCode::OutOfMemory)
                          : inner_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    bool isRefusing = false;

private:
    Allocator& inner_;
};
constexpr Guid PictureOther{0x4e50, 6};

// 텍스처를 시험이 정한 때에 준비하는 대역이다.
struct FakeNodeTextures final : MaterialNodeTextureAccess {
    explicit FakeNodeTextures(ui::UiRenderer& used) noexcept : renderer(used) {
    }

    Result<void> Acquire(AssetId) noexcept override {
        ++held;
        return Result<void>::Success();
    }

    void Release(AssetId) noexcept override {
        --held;
    }

    MaterialNodeTextureReading Read(AssetId) const noexcept override {
        return reading;
    }

    Result<ui::UiTextureId> Share(AssetId) noexcept override {
        if (refusesShare) {
            return Result<ui::UiTextureId>::Failure(ErrorCode::OutOfMemory);
        }

        const uint8 pixel[] = {255, 255, 255, 255};
        auto made = renderer.CreateTexture({.width = 1, .height = 1}, pixel);
        shared += made ? 1 : 0;
        return made;
    }

    void Unshare(ui::UiTextureId texture) noexcept override {
        renderer.ReleaseTexture(texture);
        --shared;
    }

    // 새 판이 준비됐다.
    void Finish(uint32 version) noexcept {
        reading.state = MaterialNodeTextureState::Ready;
        reading.handle.slot.index = version;
        reading.handle.slot.generation = 1;
    }

    ui::UiRenderer& renderer;
    MaterialNodeTextureReading reading{};
    int32 held = 0;
    int32 shared = 0;
    bool refusesShare = false;
};

// 표에 오른 묶음을 모두 컴파일한 것으로 한다. failing 형식 묶음은 실패다.
bool FinishShaders(Allocator& allocator, shader::DevelopmentMaterialBundleTable& table,
                   uint64 failing = 0) noexcept {
    auto results = SharedPtr<shader::DevelopmentMaterialResults>::TryMake(allocator, allocator);
    if (!results) {
        return false;
    }

    if (failing != 0 && !results.Value()->AddFailure(PictureFormat, failing,
                                                     shader::ShaderBundleDropReason::JobFailed,
                                                     Array<shader::ShaderDiagnostic>(allocator))) {
        return false;
    }

    return table.PublishResults(results.Value(), table.Generation()).IsOk();
}

MaterialNodePreviewBundles::Bundle MakeBundle(Allocator& allocator, uint8 set) noexcept {
    shader::MaterialShaderBundle bundle;
    bundle.formatId = PictureFormat;
    bundle.shaderSetId.bytes[0] = set;
    bundle.materialSource = "source";
    auto made = shader::MakeDevelopmentMaterialBundle(allocator, bundle);
    return made ? made.Value() : MaterialNodePreviewBundles::Bundle{};
}

uint64 BundleId(const MaterialNodePreviewBundles::Bundle& bundle) noexcept {
    return shader::MaterialShaderBundleId(bundle->shaderSetId);
}

// 머티리얼 하나와 그 노드 그림이다.
struct PictureBench {
    PictureBench() noexcept : renderer(nodes.env.allocator) {
        ok = Make();
    }

    ~PictureBench() {
        shown.Clear();
        previews.Reset();
        bundles.Reset();
    }

    bool Make() noexcept {
        Allocator& allocator = nodes.env.allocator;
        if (!nodes.ok || !nodes.MakeAsset<Material>("M_Pictured", PicturedMaterialId)) {
            return false;
        }

        material = RepresentativeOf(*nodes.set, PicturedMaterialId);
        const bool filled =
            WithBorrow<Material>(nodes.set->Registry(), material, [&](Material& value) noexcept {
                Allocator& objects = nodes.set->Registry().ObjectAllocator();
                value.graph.domain = nodes.Intern(rocks::material::MaterialDomainName);
                value.graph.mainGraph = NodeAssetsGraph;
                value.graph.graphs.Clear();
                value.layout.graphs.Clear();
                Graph main(objects);
                main.id = NodeAssetsGraph;
                GraphLayout place(objects);
                place.graph = NodeAssetsGraph;
                return value.graph.graphs.TryPushBack(Move(main)).IsOk() &&
                       value.layout.graphs.TryPushBack(Move(place)).IsOk();
            });
        auto shaper = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        auto hub = UniquePtr<MaterialNodePreviewBundles>::TryMake(
            allocator, allocator, table,
            MaterialNodePreviewBundles::IsAdopted::CreateLambda(
                [this](uint64) noexcept { return adopted; }),
            MaterialNodePreviewBundles::Adoptions::CreateLambda(
                [this]() noexcept { return adoptions; }));
        auto access = SharedPtr<FakeNodeTextures>::TryMake(allocator, renderer);
        if (!filled || !shaper || !hub || !access) {
            return false;
        }

        bundles = Move(hub.Value());
        textures = access.Value();
        auto made = SharedPtr<MaterialNodePreviews>::TryMake(
            allocator, allocator,
            MaterialNodePreviews::Args{
                .packages = *nodes.set,
                .catalog = nodes.catalog,
                .readRevision =
                    Delegate<uint64()>::CreateLambda([this]() noexcept { return revision; }),
                .material = material,
                .isInView = Delegate<bool(Guid)>::CreateLambda(
                    [this](Guid node) noexcept { return !(node == outside); }),
                .formatId = PictureFormat,
                .renderer = renderer,
                .shaper = SharedPtr<ui::TextShaper>(shaper.Value()),
                .bundles = *bundles,
                .textures = SharedPtr<MaterialNodeTextureAccess>(access.Value()),
                .preferences = preferences});
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        previews = Move(made.Value());
        return Add(PictureOutput, rocks::material::MaterialOutputNodeTypeName);
    }

    template <typename Edit>
    bool Change(Edit&& edit) noexcept {
        ++revision;
        return WithBorrow<Material>(nodes.set->Registry(), material, [&](Material& value) noexcept {
            return edit(value.graph.graphs[0], value.layout);
        });
    }

    bool Add(Guid id, StringView type) noexcept {
        return Add(id, type, nodes.Record(type));
    }

    bool Add(Guid id, StringView type, const Array<uint8>& properties) noexcept {
        Allocator& objects = nodes.set->Registry().ObjectAllocator();
        GraphNode node(objects);
        node.id = id;
        node.type = nodes.Intern(type);
        node.typeSchemaVersion = 1;
        NodeLayout place(objects);
        place.node = id;
        return node.properties.bytes.TryAppend(properties.View()) &&
               Change([&](Graph& graph, GraphDocumentLayout& layout) noexcept {
                   return graph.nodes.TryPushBack(Move(node)).IsOk() &&
                          layout.graphs[0].nodes.TryPushBack(Move(place)).IsOk();
               });
    }

    bool Wire(Guid from, Guid to, StringView toPin) noexcept {
        return Change([&](Graph& graph, GraphDocumentLayout&) noexcept {
            return graph.edges
                .TryPushBack(
                    NodeAssetsBench::Edge(from, nodes.Intern("Result"), to, nodes.Intern(toPin)))
                .IsOk();
        });
    }

    bool SetConstant(Guid id, float value) noexcept {
        const material::MaterialNodeDefinition* definition =
            nodes.catalog.Catalog().Find(nodes.Intern("Material.Constant"));
        NodePropertyWriter writer(nodes.env.allocator, definition->propertiesSchema());
        if (!writer.WriteFloat("r", value)) {
            return false;
        }

        auto bytes = writer.Finish();
        return bytes && Change([&](Graph& graph, GraphDocumentLayout&) noexcept {
                   for (GraphNode& node : graph.nodes) {
                       if (node.id == id) {
                           node.properties.bytes.Clear();
                           return node.properties.bytes.TryAppend(bytes.Value().View()).IsOk();
                       }
                   }

                   return false;
               });
    }

    bool SetLive(Guid id, bool live) noexcept {
        return Change([&](Graph&, GraphDocumentLayout& layout) noexcept {
            for (NodeLayout& node : layout.graphs[0].nodes) {
                if (node.node == id) {
                    node.bodyLive = live;
                    return true;
                }
            }

            return false;
        });
    }

    // id의 본문을 만들고 한 번 그린다.
    SharedPtr<MaterialNodePicture> Show(Guid id) noexcept {
        auto body = previews->MakeBody(id);
        CHECK(body);
        if (!body || !shown.TryPushBack(body.Value())) {
            return {};
        }

        const SharedPtr<MaterialNodePicture> picture = previews->FindPicture(id);
        CHECK(picture && Paint(*picture));
        return picture;
    }

    bool Paint(MaterialNodePicture& picture) noexcept {
        ui::PaintList list(nodes.env.allocator);
        return picture.OnPaint(list, 0).IsOk();
    }

    // 마우스를 picture 안의 point(요소 좌표)로 옮긴다.
    static void MoveTo(MaterialNodePicture& picture, Vec2 point) noexcept {
        const ui::PointerReply reply =
            picture.OnPointerEvent({.type = ui::PointerEventType::Move, .position = point});
        CHECK(!reply.handled);
    }

    // 마우스가 picture에 들어와 값 칸 (x, y)의 가운데에 있다.
    static bool Hover(MaterialNodePicture& picture, uint32 x, uint32 y) noexcept {
        constexpr float Cell = editor::MaterialNodePictureSize / editor::MaterialNodeValueSide;
        const Vec2 size{editor::MaterialNodeBodySize, editor::MaterialNodeBodySize};
        if (!picture.Arrange(ui::Geometry::Root(size, {}))) {
            return false;
        }

        picture.OnMouseEnter(0);
        MoveTo(picture,
               Vec2{editor::MaterialNodePicturePadding, editor::MaterialNodePicturePadding} +
                   Vec2{static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f} * Cell);
        return true;
    }

    // 번역하고, 셰이더를 컴파일해 렌더러가 바꾼 것까지 끝낸다.
    bool Finish() noexcept {
        previews->Update(true);
        previews->PublishShaders();
        const bool finished = FinishShaders(nodes.env.allocator, table);
        adopted = true;
        previews->Update(true);
        return finished;
    }

    NodeAssetsBench nodes;
    ui::NullUiRenderer renderer;
    shader::DevelopmentMaterialBundleTable table;
    editor::MaterialEditorPreferences preferences;
    UniquePtr<MaterialNodePreviewBundles> bundles;
    SharedPtr<FakeNodeTextures> textures;
    SharedPtr<MaterialNodePreviews> previews;
    Array<SharedPtr<ui::Element>> shown{nodes.env.allocator};
    ObjectHandle material{};
    uint64 revision = 1;
    // 화면 밖에 있는 노드다.
    Guid outside{};
    // 렌더러가 새 셰이더로 바꾸었는가다.
    bool adopted = false;
    uint64 adoptions = 1;
    bool ok = false;
};

bool Holds(const Array<Guid>& nodes, Guid node) noexcept {
    for (const Guid& found : nodes) {
        if (found == node) {
            return true;
        }
    }

    return false;
}

} // namespace

// 속성을 바꾸면 그 노드와 뒤의 노드, 연결을 바꾸면 그 입력을 가진 노드만 바뀐다. 이은 것이 없는
// 노드를 지우면 바뀐 노드는 없지만 그래프는 바뀌었다.
TEST(MaterialNodeChanges_FollowsEdges) {
    NodeAssetsBench bench;
    REQUIRE(bench.ok);
    Allocator& allocator = bench.env.allocator;
    MaterialNodeChanges changes(allocator);
    Array<Guid> stale(allocator);
    auto first = changes.Note(bench.document, stale);
    REQUIRE(first);
    CHECK(first.Value() && stale.Size() == bench.document.graphs[0].nodes.Size());

    stale.Clear();
    auto same = changes.Note(bench.document, stale);
    REQUIRE(same);
    CHECK(!same.Value() && stale.IsEmpty());

    // Constant → Call → NextCall → Sum에서 Call의 속성을 바꾼다.
    for (GraphNode& node : bench.document.graphs[0].nodes) {
        if (node.id == CallNode) {
            const Array<uint8> next = bench.CallRecord(TwinFunctionId);
            node.properties.bytes.Clear();
            REQUIRE(node.properties.bytes.TryAppend(next.View()));
        }
    }

    auto edited = changes.Note(bench.document, stale);
    REQUIRE(edited);
    CHECK(edited.Value() && stale.Size() == 3 && !Holds(stale, ConstantNode));
    CHECK(Holds(stale, CallNode) && Holds(stale, NextCallNode) && Holds(stale, SumNode));

    // NextCall로 들어오는 연결을 끊으면 NextCall만이다.
    stale.Clear();
    Array<GraphEdge>& edges = bench.document.graphs[0].edges;
    for (usize index = edges.Size(); index > 0; --index) {
        if (edges[index - 1].toNode == NextCallNode) {
            REQUIRE(edges.TryRemoveAt(index - 1));
        }
    }

    auto unwired = changes.Note(bench.document, stale);
    REQUIRE(unwired);
    CHECK(unwired.Value() && stale.Size() == 1 && Holds(stale, NextCallNode));

    stale.Clear();
    REQUIRE(edges.Size() != 0);
    edges.Clear();
    REQUIRE(changes.Note(bench.document, stale));
    stale.Clear();
    REQUIRE(bench.document.graphs[0].nodes.TryRemoveAt(0));
    auto removed = changes.Note(bench.document, stale);
    REQUIRE(removed);
    CHECK(removed.Value() && stale.IsEmpty());
}

// 새 묶음은 앞에 올린 것의 결과가 나온 뒤에 한 번에 오른다. 같은 묶음을 둘이 쓰면 하나만 오르고,
// 놓은 묶음은 다음에 올릴 때 빠진다. 부서지면 표에서 뺀다.
TEST(MaterialNodePreviewBundles_PublishesInBatches) {
    SystemAllocator allocator;
    shader::DevelopmentMaterialBundleTable table;
    uint64 adopted = 0;
    const auto count = [&]() noexcept {
        const auto current = table.Current();
        return current.snapshot ? current.snapshot->Bundles().Size() : usize{0};
    };
    {
        MaterialNodePreviewBundles bundles(
            allocator, table,
            MaterialNodePreviewBundles::IsAdopted::CreateLambda(
                [&adopted](uint64 id) noexcept { return adopted == id; }));
        CHECK(!bundles.CanPublish());
        CHECK(bundles.Add({}).Error() == ErrorCode::InvalidArgument);
        const auto first = MakeBundle(allocator, 1);
        const auto twin = MakeBundle(allocator, 1);
        const auto second = MakeBundle(allocator, 2);
        REQUIRE(first && twin && second);
        REQUIRE(bundles.Add(first) && bundles.Add(twin));
        CHECK(bundles.StateOf(*first) == MaterialNodeShaderState::Waiting);
        REQUIRE(bundles.CanPublish());
        bundles.Publish();
        CHECK(count() == 1 && !bundles.CanPublish());

        // 컴파일하는 동안 는 묶음은 결과를 기다린다.
        REQUIRE(bundles.Add(second));
        CHECK(!bundles.CanPublish());
        CHECK(bundles.StateOf(*first) == MaterialNodeShaderState::Waiting);
        REQUIRE(FinishShaders(allocator, table));
        CHECK(bundles.StateOf(*first) == MaterialNodeShaderState::Compiled);
        CHECK(bundles.StateOf(*second) == MaterialNodeShaderState::Waiting);
        adopted = BundleId(first);
        CHECK(bundles.StateOf(*first) == MaterialNodeShaderState::Ready);
        REQUIRE(bundles.CanPublish());
        bundles.Remove(*first);
        bundles.Publish();
        CHECK(count() == 2);
        REQUIRE(FinishShaders(allocator, table, BundleId(second)));
        CHECK(bundles.StateOf(*second) == MaterialNodeShaderState::Failed);

        // 놓기만으로는 다시 올리지 않는다. 다음 묶음과 함께 빠진다.
        bundles.Remove(*twin);
        CHECK(!bundles.CanPublish());
        REQUIRE(bundles.Add(MakeBundle(allocator, 3)));
        bundles.Publish();
        CHECK(count() == 2);
    }

    CHECK(count() == 0);
}

// 취소한 컴파일은 기다림을 끝낸다. 멈춘 묶음은 다시 쓰면, 실패한 묶음은 Retry하면 다시 오른다.
// 놓아서 빠졌다가 다시 쓴 묶음은 렌더러가 옛 셰이더를 가지고 있어도 새 결과를 기다린다.
TEST(MaterialNodePreviewBundles_TriesAgain) {
    SystemAllocator allocator;
    shader::DevelopmentMaterialBundleTable table;
    MaterialNodePreviewBundles bundles(
        allocator, table,
        MaterialNodePreviewBundles::IsAdopted::CreateLambda([](uint64) noexcept { return true; }));
    const auto first = MakeBundle(allocator, 1);
    const auto second = MakeBundle(allocator, 2);
    REQUIRE(first && second && bundles.Add(first));
    bundles.Publish();
    CHECK(bundles.StateOf(*first) == MaterialNodeShaderState::Waiting);
    table.NoteStopped(table.Generation());
    CHECK(bundles.StateOf(*first) == MaterialNodeShaderState::Stopped && !bundles.CanPublish());
    REQUIRE(bundles.Add(first));
    CHECK(bundles.StateOf(*first) == MaterialNodeShaderState::Waiting && bundles.CanPublish());
    bundles.Publish();
    REQUIRE(FinishShaders(allocator, table, BundleId(first)));
    CHECK(bundles.StateOf(*first) == MaterialNodeShaderState::Failed);

    // 다시 쓰기만 하면 실패는 그대로다.
    REQUIRE(bundles.Add(first));
    CHECK(!bundles.CanPublish());
    bundles.Retry(*first);
    CHECK(bundles.StateOf(*first) == MaterialNodeShaderState::Waiting && bundles.CanPublish());
    bundles.Publish();
    REQUIRE(FinishShaders(allocator, table));
    CHECK(bundles.StateOf(*first) == MaterialNodeShaderState::Ready);
    bundles.Retry(*first);
    CHECK(!bundles.CanPublish());

    for (int32 index = 0; index < 3; ++index) {
        bundles.Remove(*first);
    }

    REQUIRE(bundles.Add(second));
    bundles.Publish();
    REQUIRE(FinishShaders(allocator, table) && bundles.Add(first));
    CHECK(bundles.StateOf(*first) == MaterialNodeShaderState::Waiting && bundles.CanPublish());
    bundles.Publish();
    REQUIRE(FinishShaders(allocator, table));
    CHECK(bundles.StateOf(*first) == MaterialNodeShaderState::Ready);

    bundles.ReleaseUnused();
    CHECK(table.Current().snapshot);
    bundles.Remove(*first);
    bundles.Remove(*second);
    bundles.ReleaseUnused();
    CHECK(!table.Current().snapshot);
}

// 텍스처 하나를 둘이 나눠 쓰고, 새 판이 오면 새 id로 바뀐 뒤 앞 id를 놓는다.
TEST(MaterialNodeTextures_SharesAndReplaces) {
    SystemAllocator allocator;
    ui::NullUiRenderer renderer(allocator);
    auto access = SharedPtr<FakeNodeTextures>::TryMake(allocator, renderer);
    REQUIRE(access);
    FakeNodeTextures& fake = *access.Value();
    const AssetId asset = FixedId(NormalTextureId);
    {
        MaterialNodeTextures textures(allocator,
                                      SharedPtr<MaterialNodeTextureAccess>(access.Value()));
        REQUIRE(textures.Hold(asset) && textures.Hold(asset));
        CHECK(fake.held == 1 && !textures.NeedsUpdate() && !textures.Update());
        CHECK(textures.StateOf(asset) == MaterialNodeTextureState::Waiting);

        fake.Finish(1);
        CHECK(textures.NeedsUpdate());
        // 처음 이은 것은 바뀐 것이 아니다.
        CHECK(!textures.Update() && !textures.NeedsUpdate());
        CHECK(textures.StateOf(asset) == MaterialNodeTextureState::Ready);
        const ui::UiTextureId before = textures.Find(asset);
        CHECK(!(before == ui::NoUiTexture));

        // 새 판을 읽는 동안은 앞 판이다.
        fake.reading.state = MaterialNodeTextureState::Waiting;
        CHECK(!textures.Update() && textures.Find(asset) == before);
        fake.Finish(2);
        CHECK(textures.Update());
        CHECK(!(textures.Find(asset) == before) && fake.shared == 2);
        textures.ReleaseRetired();
        CHECK(fake.shared == 1);

        // 읽지 못했던 큰 mip이 뒤에 올라오면 handle은 그대로여도 다시 잇는다. 그대로 두면 다시 그릴
        // 까닭이 없어 흐린 그림이 남는다.
        fake.reading.baseMip = 2;
        CHECK(textures.Update());
        textures.ReleaseRetired();
        const ui::UiTextureId blurred = textures.Find(asset);
        CHECK(!textures.NeedsUpdate());
        fake.reading.baseMip = 0;
        CHECK(textures.NeedsUpdate() && textures.Update());
        CHECK(!(textures.Find(asset) == blurred) && fake.shared == 2);
        textures.ReleaseRetired();
        CHECK(fake.shared == 1 && !textures.NeedsUpdate() && !textures.Update());

        // 보이던 텍스처가 CPU 전용으로 바뀌면 앞 id를 놓는다. 다시 올라오면 다시 잇는다.
        fake.reading = {.state = MaterialNodeTextureState::Failed};
        CHECK(textures.NeedsUpdate() && textures.Update());
        CHECK(textures.StateOf(asset) == MaterialNodeTextureState::Failed);
        CHECK(textures.Find(asset) == ui::NoUiTexture && fake.shared == 1);
        textures.ReleaseRetired();
        CHECK(fake.shared == 0 && !textures.NeedsUpdate() && !textures.Update());
        fake.Finish(2);
        CHECK(textures.NeedsUpdate() && !textures.Update());
        CHECK(textures.StateOf(asset) == MaterialNodeTextureState::Ready && fake.shared == 1);

        textures.Drop(asset);
        textures.ReleaseRetired();
        CHECK(fake.held == 1 && fake.shared == 1);
        textures.Drop(asset);
        textures.ReleaseRetired();
        CHECK(fake.held == 0 && fake.shared == 0);

        fake.reading.state = MaterialNodeTextureState::Failed;
        REQUIRE(textures.Hold(asset));
        CHECK(!textures.Update());
        CHECK(textures.StateOf(asset) == MaterialNodeTextureState::Failed);
    }

    CHECK(fake.held == 0);
}

// 메모리가 모자라도 이미 쓰는 텍스처는 새 판으로 바뀐다. 놓을 자리는 처음 쓸 때 잡는다.
TEST(MaterialNodeTextures_ReplacesWithoutMemory) {
    SystemAllocator allocator;
    ui::NullUiRenderer renderer(allocator);
    auto access = SharedPtr<FakeNodeTextures>::TryMake(allocator, renderer);
    REQUIRE(access);
    FakeNodeTextures& fake = *access.Value();
    const AssetId asset = FixedId(NormalTextureId);
    RefusingAllocator limited(allocator);
    {
        MaterialNodeTextures textures(limited,
                                      SharedPtr<MaterialNodeTextureAccess>(access.Value()));
        limited.isRefusing = true;
        CHECK(!textures.Hold(asset) && fake.held == 0);
        limited.isRefusing = false;
        REQUIRE(textures.Hold(asset));
        fake.Finish(1);
        CHECK(!textures.Update());
        const ui::UiTextureId before = textures.Find(asset);

        limited.isRefusing = true;
        fake.Finish(2);
        CHECK(textures.Update() && !textures.NeedsUpdate());
        CHECK(!(textures.Find(asset) == before) && fake.shared == 2);
        textures.ReleaseRetired();
        CHECK(fake.shared == 1);

        fake.reading = {.state = MaterialNodeTextureState::Failed};
        CHECK(textures.Update() && !textures.NeedsUpdate());
        textures.ReleaseRetired();
        CHECK(fake.shared == 0);
    }

    CHECK(fake.held == 0);
}

// 화면에 나온 노드만 번역하고, 셰이더가 준비되면 그림이 바뀐다. 그때까지 프레임은 할 일이 있을
// 때만 부른다. 고친 뒤에는 새 그림이 준비될 때까지 앞 그림이 남는다.
TEST(MaterialNodePreviews_ShowsWhenReady) {
    PictureBench bench;
    REQUIRE(bench.ok);
    MaterialNodePreviews& previews = *bench.previews;
    REQUIRE(bench.Add(PictureConstant, "Material.Constant"));
    auto body = previews.MakeBody(PictureConstant);
    REQUIRE(body);
    const SharedPtr<MaterialNodePicture> picture = previews.FindPicture(PictureConstant);
    REQUIRE(picture);
    previews.Update(true);
    CHECK(previews.TranslationCount() == 0 && !previews.NeedsFrames(true));

    REQUIRE(bench.Paint(*picture));
    CHECK(previews.NeedsFrames(true) && !previews.NeedsFrames(false));
    // 끄는 동안에는 그래프를 읽지 않는다.
    previews.Update(false);
    CHECK(previews.TranslationCount() == 0);
    previews.Update(true);
    CHECK(previews.TranslationCount() == 1 && !picture->HasBrush());
    // 셰이더를 기다리기만 하는 동안에는 프레임이 없다.
    CHECK(!previews.NeedsFrames(true) && !previews.IsSettled());
    REQUIRE(bench.bundles->CanPublish());
    previews.PublishShaders();
    CHECK(!previews.NeedsFrames(true));
    REQUIRE(FinishShaders(bench.nodes.env.allocator, bench.table));
    // 컴파일이 끝나면 렌더러가 바꾸도록 프레임을 그린다.
    CHECK(previews.NeedsFrames(true));
    previews.Update(true);
    CHECK(!picture->HasBrush());
    bench.adopted = true;
    previews.Update(true);
    CHECK(picture->HasBrush() && previews.IsSettled() && !previews.NeedsFrames(true));
    CHECK(bench.renderer.LiveMaterials() == 1);

    // 값을 바꾸면 앞 그림을 보이다가 바꾼다.
    bench.adopted = false;
    REQUIRE(bench.SetConstant(PictureConstant, 0.25f));
    previews.Update(true);
    CHECK(previews.TranslationCount() == 2 && picture->HasBrush() && !previews.IsSettled());
    REQUIRE(bench.Finish());
    CHECK(picture->HasBrush() && previews.IsSettled() && bench.renderer.LiveMaterials() == 1);

    // 노드 요소를 다시 만들어도 그림이 이어진다.
    auto again = previews.MakeBody(PictureConstant);
    REQUIRE(again);
    CHECK(previews.FindPicture(PictureConstant)->HasBrush() && !picture->HasBrush());

    // 노드가 사라지면 그림도 놓는다.
    again.Value().Reset();
    previews.Update(true);
    CHECK(!previews.FindPicture(PictureConstant) && bench.renderer.LiveMaterials() == 0);
}

// 입력이 빠진 노드는 까닭을 보이고, 다른 편집이 그래프를 바꾸면 다시 해 본다. 컴파일하지 못한
// 셰이더도 까닭을 보인다.
TEST(MaterialNodePreviews_ShowsProblems) {
    PictureBench bench;
    REQUIRE(bench.ok);
    MaterialNodePreviews& previews = *bench.previews;
    REQUIRE(bench.Add(PictureNormalize, "Material.Normalize") &&
            bench.Add(PictureConstant, "Material.Constant"));
    const SharedPtr<MaterialNodePicture> broken = bench.Show(PictureNormalize);
    REQUIRE(broken);
    previews.Update(true);
    CHECK(broken->HasProblem() && !broken->HasBrush() && previews.IsSettled());
    CHECK(!bench.bundles->CanPublish());
    CHECK(broken->HasToolTip());

    REQUIRE(bench.Wire(PictureConstant, PictureNormalize, "VectorInput"));
    previews.Update(true);
    previews.PublishShaders();
    const auto snapshot = bench.table.Current().snapshot;
    REQUIRE(snapshot && snapshot->Bundles().Size() == 1);
    const uint64 id = BundleId(snapshot->Bundles()[0]);
    REQUIRE(FinishShaders(bench.nodes.env.allocator, bench.table, id));
    CHECK(previews.NeedsFrames(true));
    previews.Update(true);
    CHECK(broken->HasProblem() && previews.IsSettled());

    CHECK(!previews.NeedsFrames(true));

    previews.RefreshAll();
    CHECK(previews.NeedsFrames(true));
    REQUIRE(bench.Finish());
    CHECK(broken->HasBrush() && !broken->HasProblem());
    // 까닭의 툴팁은 떼고 값의 툴팁을 단다. 값은 아직 읽지 않았다.
    CHECK(broken->HasToolTip() && broken->ValueText().IsEmpty());

    // 셰이더 파일이 틀리면 보이던 그림도 까닭으로 바뀌고, 고치면 번역하지 않고 돌아온다.
    const uint64 translations = previews.TranslationCount();
    REQUIRE(FinishShaders(bench.nodes.env.allocator, bench.table, id));
    CHECK(previews.NeedsFrames(true));
    previews.Update(true);
    CHECK(broken->HasProblem() && !broken->HasBrush() && bench.renderer.LiveMaterials() == 0);
    REQUIRE(FinishShaders(bench.nodes.env.allocator, bench.table));
    CHECK(previews.NeedsFrames(true));
    previews.Update(true);
    CHECK(broken->HasBrush() && previews.TranslationCount() == translations);
}

// 지운 노드의 그림은 요소가 없어질 때까지 남는다. 그동안 번역하지도 문제로 보이지도 않는다.
TEST(MaterialNodePreviews_SkipsRemovedNodes) {
    PictureBench bench;
    REQUIRE(bench.ok);
    MaterialNodePreviews& previews = *bench.previews;
    REQUIRE(bench.Add(PictureConstant, "Material.Constant"));
    const SharedPtr<MaterialNodePicture> picture = bench.Show(PictureConstant);
    REQUIRE(picture);
    REQUIRE(bench.Finish());
    const uint64 translations = previews.TranslationCount();
    REQUIRE(bench.Change([](Graph& graph, GraphDocumentLayout&) noexcept {
        return graph.nodes.TryPopBack().IsOk();
    }));
    previews.RefreshAll();
    previews.Update(true);
    CHECK(previews.TranslationCount() == translations && !picture->HasProblem());
    CHECK(previews.IsSettled());
}

// 컴파일을 취소하면 까닭을 보이고, Force Refresh가 다시 컴파일한다.
TEST(MaterialNodePreviews_RecoversFromCancel) {
    PictureBench bench;
    REQUIRE(bench.ok);
    MaterialNodePreviews& previews = *bench.previews;
    REQUIRE(bench.Add(PictureConstant, "Material.Constant"));
    const SharedPtr<MaterialNodePicture> picture = bench.Show(PictureConstant);
    REQUIRE(picture);
    previews.Update(true);
    previews.PublishShaders();
    bench.table.NoteStopped(bench.table.Generation());
    CHECK(previews.NeedsFrames(true));
    previews.Update(true);
    CHECK(picture->HasProblem() && previews.IsSettled() && !previews.NeedsFrames(true));

    previews.RefreshAll();
    REQUIRE(bench.Finish());
    CHECK(picture->HasBrush() && !picture->HasProblem());
}

// 화면 밖의 노드는 다시 보일 때 만든다.
TEST(MaterialNodePreviews_WaitsUntilInView) {
    PictureBench bench;
    REQUIRE(bench.ok);
    MaterialNodePreviews& previews = *bench.previews;
    REQUIRE(bench.Add(PictureConstant, "Material.Constant") &&
            bench.Add(PictureOther, "Material.Constant"));
    REQUIRE(bench.Show(PictureConstant) && bench.Show(PictureOther));
    bench.outside = PictureOther;
    REQUIRE(bench.Finish());
    CHECK(previews.TranslationCount() == 1 && previews.IsSettled());
    CHECK(!previews.NeedsFrames(true) && !previews.FindPicture(PictureOther)->HasBrush());

    bench.outside = {};
    CHECK(previews.NeedsFrames(true));
    REQUIRE(bench.Finish());
    CHECK(previews.TranslationCount() == 2 && previews.FindPicture(PictureOther)->HasBrush());
}

// All Node Previews를 끄면 바뀐 노드와 실시간으로 정한 노드만 다시 만들고, 켜면 모두 만든다.
TEST(MaterialNodePreviews_LimitsUpdates) {
    PictureBench bench;
    REQUIRE(bench.ok);
    MaterialNodePreviews& previews = *bench.previews;
    CHECK(previews.ShowsAllChanges());
    REQUIRE(bench.Add(PictureConstant, "Material.Constant") &&
            bench.Add(PictureOther, "Material.Constant") && bench.Add(PictureSum, "Material.Add") &&
            bench.Wire(PictureConstant, PictureSum, "A"));
    REQUIRE(bench.Show(PictureConstant) && bench.Show(PictureOther) && bench.Show(PictureSum));
    REQUIRE(bench.Finish());
    CHECK(previews.TranslationCount() == 3 && previews.IsSettled());

    REQUIRE(bench.SetConstant(PictureOther, 0.5f));
    REQUIRE(bench.Finish());
    CHECK(previews.TranslationCount() == 6);

    previews.SetShowsAllChanges(false);
    CHECK(!bench.preferences.Values().allNodePreviews);
    REQUIRE(bench.SetConstant(PictureOther, 0.75f));
    REQUIRE(bench.Finish());
    CHECK(previews.TranslationCount() == 7);
    // 뒤로 이어진 Add도 바뀐다.
    REQUIRE(bench.SetConstant(PictureConstant, 0.75f));
    REQUIRE(bench.Finish());
    CHECK(previews.TranslationCount() == 9);

    // 실시간으로 정하면 그때 한 번, 그 뒤로는 편집마다 다시 만든다. 자리만 바꾼 편집은 아니다.
    REQUIRE(bench.SetLive(PictureSum, true));
    REQUIRE(bench.Finish());
    CHECK(previews.TranslationCount() == 10);
    ++bench.revision;
    REQUIRE(bench.Finish());
    CHECK(previews.TranslationCount() == 10);
    REQUIRE(bench.SetConstant(PictureOther, 1.0f));
    REQUIRE(bench.Finish());
    CHECK(previews.TranslationCount() == 12);

    previews.SetShowsAllChanges(true);
    REQUIRE(bench.Finish());
    CHECK(previews.TranslationCount() == 15 && bench.preferences.Values().allNodePreviews);
}

// 텍스처를 읽는 노드는 텍스처가 올라온 뒤에 그림이 나온다. 새 판이 오면 새 텍스처로 바꾸고 앞
// 것을 놓는다. 멈추면 렌더러에 남는 것이 없다.
TEST(MaterialNodePreviews_WaitsForTextures) {
    PictureBench bench;
    REQUIRE(bench.ok);
    MaterialNodePreviews& previews = *bench.previews;
    REQUIRE(bench.Add(
        PictureTexture, "Material.TextureSample",
        bench.nodes.Filled("Material.TextureSample", {FixedId(MaskTextureId), AssetId{}})));
    const SharedPtr<MaterialNodePicture> picture = bench.Show(PictureTexture);
    REQUIRE(picture);
    REQUIRE(bench.Finish());
    CHECK(!picture->HasBrush() && !picture->HasProblem() && bench.textures->held == 1);
    CHECK(!previews.NeedsFrames(true));

    bench.textures->Finish(1);
    CHECK(previews.NeedsFrames(true));
    previews.Update(true);
    CHECK(picture->HasBrush() && bench.textures->shared == 1);

    bench.textures->Finish(2);
    previews.Update(true);
    CHECK(picture->HasBrush() && bench.textures->shared == 1);
    CHECK(bench.renderer.LiveMaterials() == 1);

    previews.Stop();
    CHECK(!picture->HasBrush() && !previews.IsStarted());
    CHECK(bench.renderer.LiveMaterials() == 0 && bench.renderer.LiveTextures() == 0);
    CHECK(bench.textures->held == 0);
    CHECK(previews.MakeBody(PictureTexture).Error() == ErrorCode::NotReady);
}

// 텍스처를 읽지 못하면 까닭을 보이고 텍스처는 계속 쥔다. 텍스처가 회복하면 그래프를 고치지 않아도
// 그림이 나온다. 보이던 텍스처의 새 판을 잇지 못했을 때도 같다.
TEST(MaterialNodePreviews_RecoversWithTheTexture) {
    PictureBench bench;
    REQUIRE(bench.ok);
    MaterialNodePreviews& previews = *bench.previews;
    REQUIRE(bench.Add(
        PictureTexture, "Material.TextureSample",
        bench.nodes.Filled("Material.TextureSample", {FixedId(MaskTextureId), AssetId{}})));
    const SharedPtr<MaterialNodePicture> picture = bench.Show(PictureTexture);
    REQUIRE(picture);
    REQUIRE(bench.Finish());
    bench.textures->reading.state = MaterialNodeTextureState::Failed;
    CHECK(previews.NeedsFrames(true));
    previews.Update(true);
    CHECK(picture->HasProblem() && !picture->HasBrush() && bench.textures->held == 1);
    // 기다리는 동안 프레임을 계속 그리지 않는다.
    CHECK(previews.IsSettled() && !previews.NeedsFrames(true));
    const uint64 translations = previews.TranslationCount();

    bench.textures->Finish(1);
    CHECK(previews.NeedsFrames(true));
    previews.Update(true);
    CHECK(picture->HasBrush() && !picture->HasProblem() && bench.textures->shared == 1);
    CHECK(previews.IsSettled() && !previews.NeedsFrames(true));

    bench.textures->refusesShare = true;
    bench.textures->Finish(2);
    previews.Update(true);
    CHECK(picture->HasProblem() && !picture->HasBrush());
    CHECK(bench.textures->held == 1 && bench.textures->shared == 0);
    CHECK(previews.IsSettled() && !previews.NeedsFrames(true));

    bench.textures->refusesShare = false;
    bench.textures->Finish(3);
    CHECK(previews.NeedsFrames(true));
    previews.Update(true);
    CHECK(picture->HasBrush() && !picture->HasProblem() && bench.textures->shared == 1);
    CHECK(previews.TranslationCount() == translations && bench.renderer.LiveMaterials() == 1);

    // 보이던 텍스처를 CPU 전용으로 다시 저장하면 앞 그림을 치우고 까닭을 보인다.
    bench.textures->reading = {.state = MaterialNodeTextureState::Failed};
    CHECK(previews.NeedsFrames(true));
    previews.Update(true);
    CHECK(picture->HasProblem() && !picture->HasBrush());
    CHECK(bench.textures->held == 1 && bench.textures->shared == 0);
    CHECK(previews.IsSettled() && !previews.NeedsFrames(true));
}

// 텍스처와 셰이더가 모두 실패하면 셰이더의 까닭을 보인다. 셰이더를 고치면 텍스처의 까닭으로 바뀐다.
TEST(MaterialNodePreviews_ShowsTheCurrentProblem) {
    PictureBench bench;
    REQUIRE(bench.ok);
    MaterialNodePreviews& previews = *bench.previews;
    REQUIRE(bench.Add(
        PictureTexture, "Material.TextureSample",
        bench.nodes.Filled("Material.TextureSample", {FixedId(MaskTextureId), AssetId{}})));
    const SharedPtr<MaterialNodePicture> picture = bench.Show(PictureTexture);
    REQUIRE(picture);
    REQUIRE(bench.Finish());
    CHECK(previews.ProblemPattern(PictureTexture).IsEmpty());
    bench.textures->reading.state = MaterialNodeTextureState::Failed;
    previews.Update(true);
    constexpr StringView TextureProblem = "A texture that this node uses could not be loaded";
    constexpr StringView ShaderProblem = "The material shaders could not be compiled";
    CHECK(previews.ProblemPattern(PictureTexture) == TextureProblem);

    const auto snapshot = bench.table.Current().snapshot;
    REQUIRE(snapshot && snapshot->Bundles().Size() == 1);
    REQUIRE(
        FinishShaders(bench.nodes.env.allocator, bench.table, BundleId(snapshot->Bundles()[0])));
    CHECK(previews.NeedsFrames(true));
    previews.Update(true);
    CHECK(previews.ProblemPattern(PictureTexture).StartsWith(ShaderProblem) &&
          picture->HasProblem());
    CHECK(previews.IsSettled() && !previews.NeedsFrames(true));

    REQUIRE(FinishShaders(bench.nodes.env.allocator, bench.table));
    CHECK(previews.NeedsFrames(true));
    previews.Update(true);
    CHECK(previews.ProblemPattern(PictureTexture) == TextureProblem && picture->HasProblem());
    CHECK(previews.IsSettled() && !previews.NeedsFrames(true));

    bench.textures->Finish(1);
    previews.Update(true);
    CHECK(picture->HasBrush() && previews.ProblemPattern(PictureTexture).IsEmpty());
}

// 텍스처를 아직 읽는 중에 틀린 셰이더를 고치면, 텍스처가 올 때까지 끝난 것이 아니다. 기다리기만
// 하므로 프레임은 그리지 않는다.
TEST(MaterialNodePreviews_WaitsForTexturesAfterTheShaderIsFixed) {
    PictureBench bench;
    REQUIRE(bench.ok);
    MaterialNodePreviews& previews = *bench.previews;
    REQUIRE(bench.Add(
        PictureTexture, "Material.TextureSample",
        bench.nodes.Filled("Material.TextureSample", {FixedId(MaskTextureId), AssetId{}})));
    const SharedPtr<MaterialNodePicture> picture = bench.Show(PictureTexture);
    REQUIRE(picture);
    REQUIRE(bench.Finish());
    const auto snapshot = bench.table.Current().snapshot;
    REQUIRE(snapshot && snapshot->Bundles().Size() == 1);
    REQUIRE(
        FinishShaders(bench.nodes.env.allocator, bench.table, BundleId(snapshot->Bundles()[0])));
    previews.Update(true);
    CHECK(picture->HasProblem() && previews.IsSettled());

    REQUIRE(FinishShaders(bench.nodes.env.allocator, bench.table));
    previews.Update(true);
    CHECK(!picture->HasBrush() && !previews.IsSettled() && !previews.NeedsFrames(true));

    bench.textures->Finish(1);
    CHECK(previews.NeedsFrames(true));
    previews.Update(true);
    CHECK(picture->HasBrush() && !picture->HasProblem() && previews.IsSettled());
}

// 실시간이면 화면에 보이는 동안만 이어 그린다. 켜고 끄면 브러시를 다시 만든다.
TEST(MaterialNodePreviews_RealtimeRedraws) {
    PictureBench bench;
    REQUIRE(bench.ok);
    MaterialNodePreviews& previews = *bench.previews;
    REQUIRE(bench.Add(PictureConstant, "Material.Constant"));
    const SharedPtr<MaterialNodePicture> picture = bench.Show(PictureConstant);
    REQUIRE(picture && bench.Finish());
    CHECK(!previews.IsRealtime() && !previews.NeedsFrames(true));

    previews.SetRealtime(true);
    CHECK(bench.preferences.Values().realtimeNodes && previews.NeedsFrames(true));
    previews.Update(true);
    CHECK(picture->HasBrush() && bench.renderer.LiveMaterials() == 1);
    // 다시 그리지 않았으면 보이지 않는 것이다.
    CHECK(!previews.NeedsFrames(true));
    REQUIRE(bench.Paint(*picture));
    CHECK(previews.NeedsFrames(true));
    previews.Update(true);
    CHECK(!previews.NeedsFrames(true));

    previews.SetRealtime(false);
    previews.Update(true);
    REQUIRE(bench.Paint(*picture));
    CHECK(!previews.NeedsFrames(true) && !bench.preferences.Values().realtimeNodes);
}

// 마우스가 있는 칸의 값을 채널 수만큼 두 자리로 쓴다. 그림 밖의 여백과 값이 없는 동안에는 툴팁을
// 감춘다.
TEST(MaterialNodePicture_WritesValues) {
    PictureBench bench;
    REQUIRE(bench.ok && bench.Add(PictureConstant, "Material.Constant"));
    const SharedPtr<MaterialNodePicture> picture = bench.Show(PictureConstant);
    REQUIRE(picture);
    CHECK(!picture->HasToolTip());
    REQUIRE(bench.Finish() && picture->HasBrush());
    CHECK(picture->HasToolTip());
    auto tip = picture->MakeToolTip();
    REQUIRE(tip);
    CHECK(tip.Value()->GetVisibility() == ui::Visibility::Collapsed);

    // 칸마다 값이 다르다.
    const auto fill = [&](uint32 components) noexcept {
        Array<LinearColor> values(bench.nodes.env.allocator);
        for (uint32 y = 0; y < editor::MaterialNodeValueSide; ++y) {
            for (uint32 x = 0; x < editor::MaterialNodeValueSide; ++x) {
                if (!values.TryPushBack({static_cast<float>(x), static_cast<float>(y) * 0.01234f,
                                         -1234.0f, 0.5f})) {
                    return false;
                }
            }
        }

        return picture->SetValues(Move(values), components).IsOk();
    };
    REQUIRE(bench.Hover(*picture, 4, 10));
    CHECK(picture->IsHovered() && picture->ValueText().IsEmpty());
    // 값이 늦게 와도 열린 툴팁에 나온다.
    REQUIRE(fill(1));
    CHECK(picture->ValueText() == "4" && tip.Value()->GetVisibility() == ui::Visibility::Visible);
    REQUIRE(fill(2));
    CHECK(picture->ValueText() == "4, 0.12");
    REQUIRE(fill(3));
    CHECK(picture->ValueText() == "4, 0.12, -1.2e+03");
    // 그림에는 알파가 없다.
    REQUIRE(fill(4));
    CHECK(picture->ValueText() == "4, 0.12, -1.2e+03");
    Array<LinearColor> wrong(bench.nodes.env.allocator);
    CHECK(picture->SetValues(Move(wrong), 1).Error() == ErrorCode::InvalidArgument);

    REQUIRE(fill(1));
    constexpr float First = editor::MaterialNodePicturePadding;
    constexpr float Last = First + editor::MaterialNodePictureSize;
    bench.MoveTo(*picture, {First, First});
    CHECK(picture->ValueText() == "0");
    bench.MoveTo(*picture, {Last - 0.1f, Last - 0.1f});
    CHECK(picture->ValueText() == "15");
    bench.MoveTo(*picture, {Last, Last - 0.1f});
    CHECK(picture->ValueText().IsEmpty() && picture->HasValues());
    CHECK(tip.Value()->GetVisibility() == ui::Visibility::Collapsed);
    bench.MoveTo(*picture, {First, First - 0.1f});
    CHECK(picture->ValueText().IsEmpty());

    // 나가면 버리고, 그림을 거두면 툴팁도 없다.
    bench.MoveTo(*picture, {First, First});
    CHECK(picture->ValueText() == "0");
    picture->OnMouseLeave(0);
    CHECK(!picture->IsHovered() && !picture->HasValues() && picture->ValueText().IsEmpty());
    REQUIRE(bench.Hover(*picture, 1, 1) && fill(1));
    CHECK(picture->ValueText() == "1");
    picture->ShowProblem(Text(Invariant("Broken")));
    CHECK(picture->HasToolTip() && !picture->HasValues() && picture->ValueText().IsEmpty());
    picture->Clear();
    CHECK(!picture->HasToolTip());
}

// 마우스가 있는 그림 하나만 읽는다. 시간이 멈춰 있으면 그림이 바뀔 때만, 실시간이면 끝날 때마다
// 다시 읽는다.
TEST(MaterialNodePreviews_ReadsHoveredValue) {
    PictureBench bench;
    REQUIRE(bench.ok);
    MaterialNodePreviews& previews = *bench.previews;
    REQUIRE(bench.Add(PictureConstant, "Material.Constant") &&
            bench.Add(PictureOther, "Material.Constant"));
    const SharedPtr<MaterialNodePicture> picture = bench.Show(PictureConstant);
    const SharedPtr<MaterialNodePicture> other = bench.Show(PictureOther);
    REQUIRE(picture && other && bench.Finish());
    const auto requests = [&]() noexcept {
        return bench.renderer.Statistics().materialValueRequests;
    };
    const auto live = [&]() noexcept { return bench.renderer.LiveMaterialValueRequests(); };
    previews.Update(true);
    CHECK(requests() == 0 && !previews.NeedsFrames(true));

    bench.renderer.SetMaterialValue({0.25f, 0.25f, 0.25f, 1.0f}, ErrorCode::NotReady);
    REQUIRE(bench.Hover(*picture, 3, 3));
    CHECK(previews.NeedsFrames(true));
    previews.Update(true);
    previews.Update(true);
    CHECK(requests() == 1 && live() == 1 && picture->ValueText().IsEmpty());
    CHECK(previews.NeedsFrames(true));
    bench.renderer.SetMaterialValue({0.25f, 0.25f, 0.25f, 1.0f});
    previews.Update(true);
    CHECK(picture->ValueText() == "0.25" && live() == 0 && !previews.NeedsFrames(true));
    previews.Update(true);
    CHECK(requests() == 1);

    // 그림이 바뀌면 새 값이 올 때까지 앞 값을 보인다.
    bench.renderer.SetMaterialValue({0.5f, 0.5f, 0.5f, 1.0f}, ErrorCode::NotReady);
    REQUIRE(bench.SetConstant(PictureConstant, 0.5f) && bench.Finish());
    CHECK(requests() == 2 && live() == 1 && picture->ValueText() == "0.25");
    // 기다리는 동안 또 바뀌면 앞 요청을 거둔다.
    REQUIRE(bench.SetConstant(PictureConstant, 0.75f) && bench.Finish());
    CHECK(requests() == 3 && live() == 1);
    // 다른 노드로 옮겨도 요청은 하나다.
    picture->OnMouseLeave(0);
    REQUIRE(bench.Hover(*other, 3, 3));
    previews.Update(true);
    CHECK(requests() == 4 && live() == 1);
    bench.renderer.SetMaterialValue({0.5f, 0.5f, 0.5f, 1.0f});
    previews.Update(true);
    CHECK(other->ValueText() == "0.5" && picture->ValueText().IsEmpty() && live() == 0);

    // 프레임 사이에 나갔다가 들어와도 다시 읽는다.
    other->OnMouseLeave(0);
    REQUIRE(bench.Hover(*other, 3, 3));
    CHECK(previews.NeedsFrames(true));
    previews.Update(true);
    previews.Update(true);
    CHECK(requests() == 5 && other->ValueText() == "0.5");

    // 움직이는 그림은 앞 읽기가 끝날 때마다 다시 읽는다.
    previews.SetRealtime(true);
    previews.Update(true);
    CHECK(requests() == 6 && live() == 1);
    previews.Update(true);
    previews.Update(true);
    CHECK(requests() == 8 && live() == 1 && other->ValueText() == "0.5");
    previews.SetRealtime(false);
    previews.Update(true);
    CHECK(requests() == 9 && live() == 1);

    // 나가면 거둔다.
    other->OnMouseLeave(0);
    CHECK(previews.NeedsFrames(true));
    previews.Update(true);
    CHECK(live() == 0 && !previews.NeedsFrames(true));

    // 닫아도 거둔다.
    REQUIRE(bench.Hover(*other, 3, 3));
    previews.Update(true);
    CHECK(live() == 1);
    previews.Stop();
    CHECK(live() == 0 && !other->HasToolTip());
}

// 읽지 못하면 툴팁을 보이지 않고, 마우스가 다시 들어올 때까지 다시 하지 않는다.
TEST(MaterialNodePreviews_ValueFailsOnce) {
    PictureBench bench;
    REQUIRE(bench.ok && bench.Add(PictureConstant, "Material.Constant"));
    MaterialNodePreviews& previews = *bench.previews;
    const SharedPtr<MaterialNodePicture> picture = bench.Show(PictureConstant);
    REQUIRE(picture && bench.Finish());
    bench.renderer.SetMaterialValue({}, ErrorCode::DependencyFailed);
    REQUIRE(bench.Hover(*picture, 3, 3));
    for (int32 frame = 0; frame < 4; ++frame) {
        previews.Update(true);
    }

    const auto requests = [&]() noexcept {
        return bench.renderer.Statistics().materialValueRequests;
    };
    CHECK(requests() == 1 && picture->ValueText().IsEmpty() && !previews.NeedsFrames(true));
    bench.renderer.SetMaterialValue({1.0f, 1.0f, 1.0f, 1.0f});
    previews.Update(true);
    CHECK(requests() == 1);
    picture->OnMouseLeave(0);
    previews.Update(true);
    REQUIRE(bench.Hover(*picture, 3, 3));
    previews.Update(true);
    previews.Update(true);
    CHECK(requests() == 2 && picture->ValueText() == "1");

    // Update 사이에 나갔다가 들어와도 다시 읽는다.
    bench.renderer.SetMaterialValue({}, ErrorCode::DependencyFailed);
    picture->OnMouseLeave(0);
    REQUIRE(bench.Hover(*picture, 3, 3));
    previews.Update(true);
    previews.Update(true);
    CHECK(requests() == 3 && picture->ValueText().IsEmpty());
    bench.renderer.SetMaterialValue({1.0f, 1.0f, 1.0f, 1.0f});
    picture->OnMouseLeave(0);
    REQUIRE(bench.Hover(*picture, 3, 3));
    CHECK(previews.NeedsFrames(true));
    previews.Update(true);
    previews.Update(true);
    CHECK(requests() == 4 && picture->ValueText() == "1");
}

// 셰이더 파일을 고치면 같은 그림의 값도 다시 읽는다. 새 값이 올 때까지 앞 값을 보인다.
TEST(MaterialNodePreviews_ValueFollowsShaders) {
    PictureBench bench;
    REQUIRE(bench.ok && bench.Add(PictureConstant, "Material.Constant"));
    MaterialNodePreviews& previews = *bench.previews;
    const SharedPtr<MaterialNodePicture> picture = bench.Show(PictureConstant);
    REQUIRE(picture && bench.Finish());
    bench.renderer.SetMaterialValue({1.0f, 1.0f, 1.0f, 1.0f});
    REQUIRE(bench.Hover(*picture, 3, 3));
    previews.Update(true);
    previews.Update(true);
    CHECK(picture->ValueText() == "1" && !previews.NeedsFrames(true));
    bench.renderer.SetMaterialValue({0.5f, 0.5f, 0.5f, 1.0f});
    ++bench.adoptions;
    CHECK(previews.NeedsFrames(true));
    previews.Update(true);
    CHECK(picture->ValueText() == "1");
    previews.Update(true);
    CHECK(picture->ValueText() == "0.5" && !previews.NeedsFrames(true));
    CHECK(bench.renderer.Statistics().materialValueRequests == 2);
}

// 결과 노드처럼 출력이 없는 노드와 모르는 종류에는 그림이 없다.
TEST(MaterialNodePreviews_PicksNodes) {
    PictureBench bench;
    REQUIRE(bench.ok);
    GraphNode node(bench.nodes.env.allocator);
    const auto has = [&](StringView type) noexcept {
        node.type = bench.nodes.Intern(type);
        return bench.previews->HasBody(node);
    };
    CHECK(has("Material.Constant") && has("Material.TextureSample") && has("Material.CustomHlsl"));
    // UE처럼 함수 호출에는 그림이 없다.
    CHECK(!has("Material.FunctionCall"));
    CHECK(!has(rocks::material::MaterialOutputNodeTypeName) && !has("Material.Unknown"));
}

} // namespace material_node_previews_tests_file

#endif // ROCKS_WITH_EDITOR_DATA

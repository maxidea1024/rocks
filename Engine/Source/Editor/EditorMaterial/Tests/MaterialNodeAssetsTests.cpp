#include "../../../Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../../Developer/AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "../../../Runtime/AssetRuntime/Tests/AssetTestSupport.h"
#include "../Private/MaterialNodeAssets.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorFramework/Shell/AssetBrowsingProvider.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialFunctionBase.generated.h>
#include <Material/MaterialFunctionBase.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <Material/MaterialModule.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/MaterialGuidPinKey.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallInput.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallInput.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallOutput.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallOutput.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>
#include <NodeGraph/GraphMenu.h>
#include <NodeGraph/GraphMutator.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/NodeTypeDescriptor.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

// 에셋이 정하는 머티리얼 노드 속성의 시험이다(Docs/Design/MaterialEditor 9.2절 MEN7·MEN7a): 고른
// 에셋을 새 노드에 넣기(맞는 종류·모양·첫 것·읽지 못함), Details에서 에셋을 바꾼 뒤의 샘플러
// 종류와 함수 핀·연결. 명령은 문서에 실제로 적용해 본다.
#if ROCKS_WITH_EDITOR_DATA

namespace material_node_assets_tests_file {

using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::nodegraph;
using editor::AssetBrowsingProvider;
using editor::GraphNodePropertyChange;
using editor::GraphNodePropertyEdit;
using editor::MaterialNodeAssets;
using editor::ShellAssetBrowsing;
using material::SamplerType;

namespace {

constexpr uint64 NormalTextureId = 4300;
constexpr uint64 MaskTextureId = 4301;
constexpr uint64 CubeTextureId = 4302;
constexpr uint64 FirstFunctionId = 4303;
constexpr uint64 SecondFunctionId = 4304;
constexpr uint64 FunctionInstanceId = 4305;
// 그래프가 비어 핀을 읽을 수 없는 함수다.
constexpr uint64 BrokenFunctionId = 4306;
// 부모가 없는 함수 인스턴스, 핀 id가 겹친 함수, 이름이 같은 입력이 둘인 함수다.
constexpr uint64 LooseInstanceId = 4307;
constexpr uint64 ClashFunctionId = 4308;
constexpr uint64 TwinFunctionId = 4309;
constexpr uint64 AbsentAssetId = 4399;

constexpr Guid NodeAssetsGraph{0x4e41, 1};
constexpr Guid ConstantNode{0x4e41, 10};
constexpr Guid CallNode{0x4e41, 11};
constexpr Guid NextCallNode{0x4e41, 12};
constexpr Guid SumNode{0x4e41, 13};
constexpr Guid RetainedNode{0x4e41, 15};
// 첫 함수: 입력 A·B, 출력 Result. 둘째 함수: 입력 A·C, 출력 Extra·RESULT(대소문자만 다르다).
constexpr Guid FirstA{0x4e42, 1};
constexpr Guid FirstB{0x4e42, 2};
constexpr Guid FirstResult{0x4e42, 3};
constexpr Guid SecondA{0x4e43, 1};
constexpr Guid SecondC{0x4e43, 2};
constexpr Guid SecondExtra{0x4e43, 3};
constexpr Guid SecondResult{0x4e43, 4};
constexpr Guid TwinA{0x4e44, 1};
constexpr Guid TwinOtherA{0x4e44, 2};
constexpr Guid TwinResult{0x4e44, 3};
constexpr Guid ClashPin{0x4e45, 1};
constexpr Guid ClashOtherNode{0x4e45, 2};
constexpr uint64 NodeAssetsSource = 0x4e41ull;
constexpr uint64 NodeAssetsSeed = 0x4e41ull;

// 고른 에셋을 시험이 정하는 브라우저다.
struct ChosenAssets final : AssetBrowsingProvider {
    Result<void> SelectedAssets(Array<AssetId>& out) noexcept override {
        return out.TryAppend(chosen);
    }

    Result<void> ShowAssets(Span<const AssetId>) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> ImportInto(StringView) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Span<const AssetId> chosen;
};

struct NodeAssetsBench {
    NodeAssetsBench() noexcept
        : root("material-node-assets"), project(env.allocator, root.Root()),
          hooks(env.allocator, env.types), catalog(env.allocator, env.names),
          browsing(env.allocator), document(env.allocator), layout(env.allocator) {
        ok = Make();
    }

    ~NodeAssetsBench() {
        browsing.RemoveProvider(browser);
        assets.Reset();
        set.Reset();
    }

    bool Make() noexcept {
        Allocator& allocator = env.allocator;
        if (!env.Ready() || !project.ready || !project.files.Ready() || !project.Rebuild() ||
            !root.made || !RegisterMaterialTypes(env.modules) || !catalog.Initialize()) {
            return false;
        }

        EditorPackageSetConfig config = Config(env, project);
        config.hooks = &hooks;
        auto packages = UniquePtr<EditorPackageSet>::TryMake(allocator, allocator, config);
        if (!packages || !packages.Value()->Initialize() || !lock.Acquire(project.layout, 0)) {
            return false;
        }

        set = Move(packages.Value());
        if (!MakeAsset<Texture2D>("T_Normal", NormalTextureId) ||
            !MakeAsset<Texture2D>("T_Mask", MaskTextureId) ||
            !MakeAsset<TextureCube>("T_Sky", CubeTextureId) ||
            !MakeAsset<MaterialFunction>("MF_First", FirstFunctionId) ||
            !MakeAsset<MaterialFunction>("MF_Second", SecondFunctionId) ||
            !MakeAsset<MaterialFunctionInstance>("MFI_Second", FunctionInstanceId) ||
            !MakeAsset<MaterialFunction>("MF_Broken", BrokenFunctionId) ||
            !MakeAsset<MaterialFunctionInstance>("MFI_Loose", LooseInstanceId) ||
            !MakeAsset<MaterialFunction>("MF_Clash", ClashFunctionId) ||
            !MakeAsset<MaterialFunction>("MF_Twin", TwinFunctionId) || !FillAssets() ||
            !browsing.AddProvider(browser, nullptr, StringView())) {
            return false;
        }

        auto made = UniquePtr<MaterialNodeAssets>::TryMake(
            allocator, allocator,
            MaterialNodeAssets::Sources{.packages = *set,
                                        .index = project.index,
                                        .browsing = &browsing,
                                        .catalog = catalog.Catalog()});
        if (!made) {
            return false;
        }

        assets = Move(made.Value());
        return MakeDocument();
    }

    template <class T>
    bool MakeAsset(StringView name, uint64 id) noexcept {
        String text(env.allocator);
        auto path = text.TryAssign("/Game/Nodes/") && text.TryAppend(name)
                        ? ParseLogicalPath(env.allocator, text.View())
                        : Result<LogicalPath>::Failure(ErrorCode::OutOfMemory);
        return path && set->Create(path.Value(), GeneratedType<T>::Id(), FixedId(id)) &&
               set->Save(FixedId(id), lock, EditorSaveOptions{});
    }

    bool FillAssets() noexcept {
        ObjectRegistry& objects = set->Registry();
        const ObjectHandle instance = RepresentativeOf(*set, FunctionInstanceId);
        const auto compress = [&](uint64 id, TextureCompressionSettings value) noexcept {
            return WithBorrow<Texture2D>(objects, RepresentativeOf(*set, id),
                                         [&](Texture2D& texture) noexcept {
                                             texture.compressionSettings = value;
                                             texture.srgb = false;
                                             return true;
                                         });
        };
        return compress(NormalTextureId, TextureCompressionSettings::Normalmap) &&
               compress(MaskTextureId, TextureCompressionSettings::Masks) &&
               FillFunction(FirstFunctionId, {{FirstA, "A"}, {FirstB, "B"}},
                            {{FirstResult, "Result"}, {}}) &&
               FillFunction(SecondFunctionId, {{SecondA, "A"}, {SecondC, "C"}},
                            {{SecondExtra, "Extra"}, {SecondResult, "RESULT"}}) &&
               FillFunction(ClashFunctionId, {{ClashPin, "A"}, {ClashPin, "B", ClashOtherNode}},
                            {{}, {}}) &&
               FillFunction(TwinFunctionId, {{TwinA, "A"}, {TwinOtherA, "A"}},
                            {{TwinResult, "Result"}, {}}) &&
               WithBorrow<MaterialFunctionInstance>(
                   objects, instance, [&](MaterialFunctionInstance& value) noexcept {
                       return objects
                           .SetReference(set->Access(), instance, value.parent,
                                         RepresentativeOf(*set, SecondFunctionId))
                           .IsOk();
                   });
    }

    struct PinSpec {
        Guid id;
        StringView name;
        // 0이면 노드 id는 핀 id와 같다.
        Guid node{};
    };

    struct PinPair {
        PinSpec first;
        PinSpec second;
    };

    // 입력 둘과 출력(id가 0이면 뺀다)을 가진 함수 그래프를 넣는다.
    bool FillFunction(uint64 asset, const PinPair& inputs, const PinPair& outputs) noexcept {
        return WithBorrow<MaterialFunction>(
            set->Registry(), RepresentativeOf(*set, asset),
            [&](MaterialFunction& function) noexcept {
                function.graph.domain = Intern("MaterialFunction");
                function.graph.mainGraph = NodeAssetsGraph;
                Graph main(set->Registry().ObjectAllocator());
                main.id = NodeAssetsGraph;
                return AddFunctionPin(main, "Material.FunctionInput", "inputName", inputs.first) &&
                       AddFunctionPin(main, "Material.FunctionInput", "inputName", inputs.second) &&
                       AddFunctionPin(main, "Material.FunctionOutput", "outputName",
                                      outputs.first) &&
                       AddFunctionPin(main, "Material.FunctionOutput", "outputName",
                                      outputs.second) &&
                       function.graph.graphs.TryPushBack(Move(main)).IsOk();
            });
    }

    bool AddFunctionPin(Graph& graph, StringView type, StringView nameField,
                        const PinSpec& pin) noexcept {
        if (pin.id == Guid{}) {
            return true;
        }

        const material::MaterialNodeDefinition* definition = catalog.Catalog().Find(Intern(type));
        if (definition == nullptr) {
            return false;
        }

        NodePropertyWriter writer(env.allocator, definition->propertiesSchema());
        auto bytes = writer.WriteText(nameField, pin.name) && writer.WriteGuid("id", pin.id)
                         ? writer.Finish()
                         : Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
        GraphNode node(set->Registry().ObjectAllocator());
        node.id = pin.node == Guid{} ? pin.id : pin.node;
        node.type = Intern(type);
        node.typeSchemaVersion = 1;
        return bytes && node.properties.bytes.TryAppend(bytes.Value().View()).IsOk() &&
               graph.nodes.TryPushBack(Move(node)).IsOk();
    }

    Name Intern(StringView text) noexcept {
        auto name = env.names.TryIntern(text);
        return name ? name.Value() : Name();
    }

    // Constant → 첫 호출.A·B, 첫 호출.Result → 둘째 호출.A, 둘째 호출.Result → Add.A다.
    bool MakeDocument() noexcept {
        document.domain = Intern("Material");
        document.mainGraph = NodeAssetsGraph;
        Graph main(env.allocator);
        main.id = NodeAssetsGraph;
        GraphLayout mainLayout(env.allocator);
        mainLayout.graph = NodeAssetsGraph;
        if (!document.graphs.TryPushBack(Move(main)) ||
            !layout.graphs.TryPushBack(Move(mainLayout))) {
            return false;
        }

        auto made = UniquePtr<GraphMutator>::TryMake(env.allocator, document, layout,
                                                     catalog.Registry(), ids);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        mutator = Move(made.Value());
        GraphCommandList list(env.allocator);
        const Array<uint8> call = CallRecord(FirstFunctionId);
        return AddNode(list, ConstantNode, "Material.Constant", Record("Material.Constant")) &&
               AddNode(list, CallNode, "Material.FunctionCall", call) &&
               AddNode(list, NextCallNode, "Material.FunctionCall", call) &&
               AddNode(list, SumNode, "Material.Add", Record("Material.Add")) &&
               list.InsertEdge(NodeAssetsGraph,
                               Edge(ConstantNode, Intern("Result"), CallNode, Pin(FirstA))) &&
               list.InsertEdge(NodeAssetsGraph,
                               Edge(ConstantNode, Intern("Result"), CallNode, Pin(FirstB))) &&
               list.InsertEdge(NodeAssetsGraph,
                               Edge(CallNode, Pin(FirstResult), NextCallNode, Pin(FirstA))) &&
               list.InsertEdge(NodeAssetsGraph,
                               Edge(NextCallNode, Pin(FirstResult), SumNode, Intern("A"))) &&
               Apply(list);
    }

    // type의 속성 기본값 Record다(속성이 없으면 빈 바이트).
    Array<uint8> Record(StringView type) noexcept {
        const material::MaterialNodeDefinition* definition = catalog.Catalog().Find(Intern(type));
        CHECK(definition != nullptr);
        if (definition == nullptr || definition->propertiesSchema == nullptr) {
            return Array<uint8>(env.allocator);
        }

        auto bytes = NodePropertyWriter(env.allocator, definition->propertiesSchema()).Finish();
        CHECK(bytes);
        return bytes ? Move(bytes.Value()) : Array<uint8>(env.allocator);
    }

    // function을 고른 새 함수 호출의 Record다.
    Array<uint8> CallRecord(uint64 function) noexcept {
        return Filled("Material.FunctionCall", {FixedId(function), AssetId{}});
    }

    struct Choice {
        AssetId first;
        AssetId second;
    };

    // 에셋을 고른 채 만든 type 노드의 Record다.
    Array<uint8> Filled(StringView type, const Choice& choice) noexcept {
        Array<uint8> properties = Record(type);
        const AssetId chosen[] = {choice.first, choice.second};
        browser.chosen = Span<const AssetId>(chosen, choice.second.IsNull() ? 1 : 2);
        CHECK(assets->FillSelected(Intern(type), properties));
        browser.chosen = {};
        return properties;
    }

    // type의 새 노드를 메뉴 항목 item으로 채운다(놓을 때와 같다).
    bool FillNew(StringView type, AssetId item, Array<uint8>& properties) noexcept {
        NodeTypeDescriptor descriptor;
        descriptor.type = Intern(type);
        return assets->FillNew({.type = descriptor, .hostItem = item.value}, properties).IsOk();
    }

    bool AddNode(GraphCommandList& list, Guid id, StringView type,
                 const Array<uint8>& properties) noexcept {
        GraphNode node(env.allocator);
        node.id = id;
        node.type = Intern(type);
        node.typeSchemaVersion = 1;
        NodeLayout place(env.allocator);
        place.node = id;
        return node.properties.bytes.TryAppend(properties.View()) &&
               list.InsertNode(NodeAssetsGraph, node, place);
    }

    Name Pin(Guid id) noexcept {
        auto key =
            material::MaterialGuidPinKey(env.names, material::MaterialFunctionCallPinPrefix, id);
        CHECK(key);
        return key ? key.Value() : Name();
    }

    static GraphEdge Edge(Guid from, Name fromPin, Guid to, Name toPin) noexcept {
        GraphEdge edge;
        edge.fromNode = from;
        edge.fromPin = fromPin;
        edge.toNode = to;
        edge.toPin = toPin;
        return edge;
    }

    bool Apply(const GraphCommandList& list) noexcept {
        GraphCommandFailure failure;
        auto applied = mutator->Execute(NodeAssetsSource, mutator->Revision(), list, &failure);
        CHECK(failure.reason == GraphCommandReason::None);
        return applied.IsOk();
    }

    bool Has(Guid from, Name fromPin, Guid to, Name toPin) noexcept {
        for (const GraphEdge& edge : document.graphs[0].edges) {
            if (edge.fromNode == from && edge.fromPin == fromPin && edge.toNode == to &&
                edge.toPin == toPin) {
                return true;
            }
        }

        return false;
    }

    usize EdgeCount() noexcept {
        return document.graphs[0].edges.Size();
    }

    // nodes의 참조 field를 asset으로 바꾸는 편집을 처리기에 넘기고, 성공하면 문서에 적용한다.
    Result<void> Change(Span<const Guid> nodes, StringView field, AssetId asset) noexcept {
        const GraphReadView view = mutator->View();
        const Graph* graph = view.FindGraph(NodeAssetsGraph);
        Array<GraphNodePropertyEdit> edits(env.allocator);
        for (const Guid id : nodes) {
            const GraphNode* node = view.FindNode(*graph, id);
            GraphNodePropertyEdit edit(env.allocator);
            edit.node = id;
            if (node == nullptr ||
                !WithReference(node->type, node->properties.bytes.View(), field, asset,
                               edit.properties) ||
                !edits.TryPushBack(Move(edit))) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        GraphCommandList list(env.allocator);
        GraphCommandList after(env.allocator);
        GraphNodePropertyChange change{.view = view,
                                       .graph = NodeAssetsGraph,
                                       .nodes = edits.View(),
                                       .before = list,
                                       .after = after};
        if (auto adjusted = assets->Adjust(change); !adjusted) {
            return adjusted;
        }

        for (const GraphNodePropertyEdit& edit : edits) {
            if (auto written =
                    list.SetNodeProperties(NodeAssetsGraph, edit.node, edit.properties.View());
                !written) {
                return written;
            }
        }

        if (auto joined = list.Append(after); !joined) {
            return joined;
        }

        return Apply(list) ? Result<void>::Success()
                           : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // Details의 에셋 칸이 하는 것처럼 참조 field만 바꾼다.
    bool WithReference(Name type, Span<const uint8> properties, StringView field, AssetId asset,
                       Array<uint8>& out) noexcept {
        const TypeSchema& schema = catalog.Catalog().Find(type)->propertiesSchema();
        const TypeSchema& referenceSchema =
            GeneratedType<material::MaterialAssetReference>::Schema();
        NodePropertyWriter reference(env.allocator, referenceSchema);
        NodePropertyWriter writer(env.allocator, schema);
        auto reader = NodePropertyReader::Open(env.allocator, properties, schema);
        const StringView replaced[] = {field};
        if (!reader || !reference.WriteGuid("assetId", asset.value)) {
            return false;
        }

        auto record = reference.Finish();
        if (!record || !writer.WriteRecord(field, referenceSchema, record.Value().View()) ||
            !writer.CopyFieldsExcept(reader.Value(), replaced)) {
            return false;
        }

        auto bytes = writer.Finish();
        out = bytes ? Move(bytes.Value()) : Array<uint8>(env.allocator);
        return bytes.IsOk();
    }

    // Record의 참조 field와 샘플러 종류다.
    struct Seen {
        AssetId asset;
        bool classIsTexture2D = false;
        int64 sampler = -1;
    };

    Seen Look(StringView type, StringView field, Span<const uint8> properties) noexcept {
        Seen seen;
        auto reader = NodePropertyReader::Open(
            env.allocator, properties, catalog.Catalog().Find(Intern(type))->propertiesSchema());
        CHECK(reader);
        if (!reader) {
            return seen;
        }

        auto reference = reader.Value().OpenStruct(
            field, GeneratedType<material::MaterialAssetReference>::Schema());
        CHECK(reference);
        if (!reference) {
            return seen;
        }

        seen.asset = AssetId{reference.Value().ReadGuid("assetId", Guid{}).Value()};
        seen.classIsTexture2D = reference.Value().ReadText("expectedClass").Value() == "Texture2D";
        auto sampler = reader.Value().ReadInteger("samplerType", -1);
        seen.sampler = sampler ? sampler.Value() : -1;
        return seen;
    }

    // 문서의 node Record다.
    Span<const uint8> Stored(Guid node) noexcept {
        const GraphReadView view = mutator->View();
        const GraphNode* found = view.FindNode(*view.FindGraph(NodeAssetsGraph), node);
        CHECK(found != nullptr);
        return found != nullptr ? found->properties.bytes.View() : Span<const uint8>{};
    }

    // Record의 입력·출력 수다.
    usize PinCount(Span<const uint8> properties, bool inputs) noexcept {
        auto reader = NodePropertyReader::Open(
            env.allocator, properties,
            catalog.Catalog().Find(Intern("Material.FunctionCall"))->propertiesSchema());
        CHECK(reader);
        auto list = inputs ? reader.Value().OpenStructArray(
                                 "inputs", GeneratedType<material::FunctionCallInput>::Schema())
                           : reader.Value().OpenStructArray(
                                 "outputs", GeneratedType<material::FunctionCallOutput>::Schema());
        CHECK(list);
        return list ? list.Value().Count() : 0;
    }

    AssetEnv env;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    AssetDatabaseLock lock;
    UniquePtr<EditorPackageSet> set;
    MaterialCookCatalog catalog;
    ChosenAssets browser;
    ShellAssetBrowsing browsing;
    UniquePtr<MaterialNodeAssets> assets;
    GraphDocument document;
    GraphDocumentLayout layout;
    SeededGraphIdSource ids{NodeAssetsSeed, NodeAssetsGraph};
    UniquePtr<GraphMutator> mutator;
    bool ok = false;
};

bool SameRecord(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

// 고른 텍스처가 새 노드에 들어가고 샘플러 종류가 맞는다. 여럿이면 맞는 첫 것이고, 모양이 다른
// 텍스처·다른 형식·없는 에셋은 넣지 않는다.
TEST(MaterialNodeAssets_FillTexture) {
    NodeAssetsBench bench;
    REQUIRE(bench.ok);
    constexpr StringView Sample = "Material.TextureSample";
    const auto normal = bench.Look(
        Sample, "texture",
        bench.Filled(Sample, {FixedId(FirstFunctionId), FixedId(NormalTextureId)}).View());
    CHECK(normal.asset == FixedId(NormalTextureId) && normal.classIsTexture2D);
    CHECK(normal.sampler == static_cast<int64>(SamplerType::Normal));
    const auto mask =
        bench.Look(Sample, "texture",
                   bench.Filled(Sample, {FixedId(MaskTextureId), FixedId(NormalTextureId)}).View());
    CHECK(mask.asset == FixedId(MaskTextureId));
    CHECK(mask.sampler == static_cast<int64>(SamplerType::Masks));

    constexpr StringView Flat = "Material.TextureSampleParameter2D";
    constexpr StringView Cube = "Material.TextureSampleParameterCube";
    CHECK(SameRecord(bench.Filled(Flat, {FixedId(CubeTextureId), AssetId{}}), bench.Record(Flat)));
    CHECK(
        SameRecord(bench.Filled(Cube, {FixedId(NormalTextureId), AssetId{}}), bench.Record(Cube)));
    CHECK(bench
              .Look(Cube, "texture",
                    bench.Filled(Cube, {FixedId(NormalTextureId), FixedId(CubeTextureId)}).View())
              .asset == FixedId(CubeTextureId));
    CHECK(SameRecord(bench.Filled(Sample, {FixedId(FirstFunctionId), FixedId(AbsentAssetId)}),
                     bench.Record(Sample)));
    // 참조가 없는 노드는 그대로다.
    constexpr StringView Constant = "Material.Constant";
    CHECK(SameRecord(bench.Filled(Constant, {FixedId(NormalTextureId), AssetId{}}),
                     bench.Record(Constant)));
}

// 고른 함수(인스턴스는 부모)의 핀이 새 호출에 들어간다. 함수를 읽지 못하면 빈 노드다.
TEST(MaterialNodeAssets_FillFunction) {
    NodeAssetsBench bench;
    REQUIRE(bench.ok);
    constexpr StringView Call = "Material.FunctionCall";
    const Array<uint8> first = bench.CallRecord(FirstFunctionId);
    CHECK(bench.PinCount(first.View(), true) == 2 && bench.PinCount(first.View(), false) == 1);
    const Array<uint8> instance = bench.CallRecord(FunctionInstanceId);
    CHECK(bench.PinCount(instance.View(), true) == 2);
    CHECK(bench.PinCount(instance.View(), false) == 2);
    CHECK(bench.Look(Call, "materialFunction", instance.View()).asset ==
          FixedId(FunctionInstanceId));
    CHECK(SameRecord(bench.CallRecord(BrokenFunctionId), bench.Record(Call)));
    CHECK(SameRecord(bench.CallRecord(LooseInstanceId), bench.Record(Call)));
    CHECK(SameRecord(bench.CallRecord(ClashFunctionId), bench.Record(Call)));
}

// 함수 항목으로 만든 호출 노드는 고른 에셋이 아니라 그 함수를 부른다. 쓸 수 없으면 실패한다.
TEST(MaterialNodeAssets_FillItem) {
    NodeAssetsBench bench;
    REQUIRE(bench.ok);
    constexpr StringView Call = "Material.FunctionCall";
    const AssetId chosen[] = {FixedId(FirstFunctionId)};
    bench.browser.chosen = chosen;
    Array<uint8> properties = bench.Record(Call);
    REQUIRE(bench.FillNew(Call, FixedId(SecondFunctionId), properties));
    CHECK(bench.Look(Call, "materialFunction", properties.View()).asset ==
          FixedId(SecondFunctionId));
    CHECK(bench.PinCount(properties.View(), false) == 2);

    properties = bench.Record(Call);
    REQUIRE(bench.FillNew(Call, AssetId{}, properties));
    CHECK(bench.Look(Call, "materialFunction", properties.View()).asset ==
          FixedId(FirstFunctionId));

    properties = bench.Record(Call);
    for (const uint64 bad : {AbsentAssetId, BrokenFunctionId, NormalTextureId}) {
        CHECK(!bench.FillNew(Call, FixedId(bad), properties));
        CHECK(SameRecord(properties, bench.Record(Call)));
    }

    CHECK(!bench.FillNew("Material.TextureSample", FixedId(FirstFunctionId), properties));
    bench.browser.chosen = {};
}

// Details에서 텍스처를 바꾸면 샘플러 종류가 따라온다. 비우거나 읽지 못하면 그대로다.
TEST(MaterialNodeAssets_AdjustTexture) {
    NodeAssetsBench bench;
    REQUIRE(bench.ok);
    constexpr StringView Sample = "Material.TextureSample";
    constexpr Guid TextureNode{0x4e41, 14};
    GraphCommandList list(bench.env.allocator);
    REQUIRE(bench.AddNode(list, TextureNode, Sample, bench.Record(Sample)) && bench.Apply(list));
    const auto change = [&](AssetId asset, SamplerType expected) noexcept {
        const Guid nodes[] = {TextureNode};
        CHECK(bench.Change(nodes, "texture", asset));
        const auto seen = bench.Look(Sample, "texture", bench.Stored(TextureNode));
        CHECK(seen.asset == asset && seen.sampler == static_cast<int64>(expected));
    };
    change(FixedId(NormalTextureId), SamplerType::Normal);
    change(FixedId(MaskTextureId), SamplerType::Masks);
    change(AssetId{}, SamplerType::Masks);
    change(FixedId(AbsentAssetId), SamplerType::Masks);
}

// 함수를 바꾸면 이름이 같은 핀의 연결이 새 핀으로 옮겨 가고 나머지는 끊긴다. 서로 이어진 두 호출을
// 한 번에 바꿔도 된다. 이름은 대소문자를 가리지 않는다.
TEST(MaterialNodeAssets_AdjustFunctionRelinks) {
    NodeAssetsBench bench;
    REQUIRE(bench.ok);
    const Name value = bench.Intern("Result");
    const Name sum = bench.Intern("A");
    REQUIRE(bench.EdgeCount() == 4);

    const Guid one[] = {CallNode};
    REQUIRE(bench.Change(one, "materialFunction", FixedId(SecondFunctionId)));
    CHECK(bench.EdgeCount() == 3);
    CHECK(bench.Has(ConstantNode, value, CallNode, bench.Pin(SecondA)));
    CHECK(bench.Has(CallNode, bench.Pin(SecondResult), NextCallNode, bench.Pin(FirstA)));
    CHECK(bench.PinCount(bench.Stored(CallNode), false) == 2);

    const Guid both[] = {CallNode, NextCallNode};
    REQUIRE(bench.Change(both, "materialFunction", FixedId(FunctionInstanceId)));
    CHECK(bench.EdgeCount() == 3);
    CHECK(bench.Has(CallNode, bench.Pin(SecondResult), NextCallNode, bench.Pin(SecondA)));
    CHECK(bench.Has(NextCallNode, bench.Pin(SecondResult), SumNode, sum));

    // 비우면 핀도 연결도 없다.
    const Guid next[] = {NextCallNode};
    REQUIRE(bench.Change(next, "materialFunction", AssetId{}));
    CHECK(bench.PinCount(bench.Stored(NextCallNode), true) == 0);
    CHECK(bench.EdgeCount() == 1);
}

// 새 함수에 이름이 같은 입력이 여럿이면 저마다 같은 이름의 첫 옛 입력의 연결을 받는다(UE와 같다).
TEST(MaterialNodeAssets_AdjustFunctionTwinInputs) {
    NodeAssetsBench bench;
    REQUIRE(bench.ok);
    const Name value = bench.Intern("Result");
    const Guid nodes[] = {CallNode};
    REQUIRE(bench.Change(nodes, "materialFunction", FixedId(TwinFunctionId)));
    CHECK(bench.EdgeCount() == 4);
    CHECK(bench.Has(ConstantNode, value, CallNode, bench.Pin(TwinA)));
    CHECK(bench.Has(ConstantNode, value, CallNode, bench.Pin(TwinOtherA)));
    CHECK(bench.Has(CallNode, bench.Pin(TwinResult), NextCallNode, bench.Pin(FirstA)));
}

// 연결의 다른 끝이 이제 없는 핀(고아 핀)이어도 함수를 바꿀 수 있고 그 연결도 옮겨 간다.
TEST(MaterialNodeAssets_AdjustFunctionKeepsRetainedPin) {
    NodeAssetsBench bench;
    REQUIRE(bench.ok);
    const Name gone = bench.Intern("Gone");
    GraphNode node(bench.env.allocator);
    node.id = RetainedNode;
    node.type = bench.Intern("Material.Add");
    node.typeSchemaVersion = 1;
    RetainedPin pin(bench.env.allocator);
    pin.key = gone;
    NodeLayout place(bench.env.allocator);
    place.node = RetainedNode;
    GraphCommandList list(bench.env.allocator);
    REQUIRE(node.properties.bytes.TryAppend(bench.Record("Material.Add").View()) &&
            node.retainedPins.TryPushBack(Move(pin)) &&
            list.InsertNode(NodeAssetsGraph, node, place) &&
            list.InsertEdge(NodeAssetsGraph, NodeAssetsBench::Edge(CallNode, bench.Pin(FirstResult),
                                                                   RetainedNode, gone)) &&
            bench.Apply(list));

    const Guid nodes[] = {CallNode};
    REQUIRE(bench.Change(nodes, "materialFunction", FixedId(SecondFunctionId)));
    CHECK(bench.Has(CallNode, bench.Pin(SecondResult), RetainedNode, gone));
    CHECK(!bench.Has(CallNode, bench.Pin(FirstResult), RetainedNode, gone));
    // 옮겨 간 뒤 호출 노드에는 옛 핀이 남지 않는다.
    const GraphReadView view = bench.mutator->View();
    const GraphNode* call = view.FindNode(*view.FindGraph(NodeAssetsGraph), CallNode);
    REQUIRE(call != nullptr);
    CHECK(call->retainedPins.IsEmpty());
}

// 함수를 읽지 못하면 편집을 거절하고 문서는 그대로다.
TEST(MaterialNodeAssets_AdjustFunctionRefuses) {
    NodeAssetsBench bench;
    REQUIRE(bench.ok);
    const Guid nodes[] = {CallNode};
    const uint64 before = bench.mutator->Revision();
    CHECK(!bench.Change(nodes, "materialFunction", FixedId(BrokenFunctionId)));
    CHECK(!bench.Change(nodes, "materialFunction", FixedId(AbsentAssetId)));
    CHECK(!bench.Change(nodes, "materialFunction", FixedId(LooseInstanceId)));
    CHECK(!bench.Change(nodes, "materialFunction", FixedId(ClashFunctionId)));
    CHECK(bench.mutator->Revision() == before && bench.EdgeCount() == 4);
}

} // namespace material_node_assets_tests_file

#endif // ROCKS_WITH_EDITOR_DATA

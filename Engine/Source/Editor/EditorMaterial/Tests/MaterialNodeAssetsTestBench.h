#pragma once

#include "../../../Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../../Developer/AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "../../../Runtime/AssetRuntime/Tests/AssetTestSupport.h"
#include "../Private/MaterialNodeAssets.h"
#include "AppliedAssetReaderFake.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorFramework/Shell/AssetBrowsingProvider.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Material/MaterialAssetHooks.h>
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
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackInput.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackInput.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackProperties.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>
#include <NodeGraph/GraphMenu.h>
#include <NodeGraph/GraphMutator.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/NodeTypeDescriptor.h>
#include <TestSupport/Test.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <Texture/RenderTargetTexture.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

// 머티리얼 노드가 가리키는 에셋을 갖춘 시험대다(텍스처·함수·함수 인스턴스와 문서 하나).
#if ROCKS_WITH_EDITOR_DATA

namespace material_node_assets_test {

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

inline constexpr uint64 NormalTextureId = 4300;
inline constexpr uint64 MaskTextureId = 4301;
inline constexpr uint64 CubeTextureId = 4302;
inline constexpr uint64 FirstFunctionId = 4303;
inline constexpr uint64 SecondFunctionId = 4304;
inline constexpr uint64 FunctionInstanceId = 4305;
// 그래프가 비어 핀을 읽을 수 없는 함수다.
inline constexpr uint64 BrokenFunctionId = 4306;
// 부모가 없는 함수 인스턴스, 핀 id가 겹친 함수, 이름이 같은 입력이 둘인 함수다.
inline constexpr uint64 LooseInstanceId = 4307;
inline constexpr uint64 ClashFunctionId = 4308;
inline constexpr uint64 TwinFunctionId = 4309;
// 기본 형식(RGBA16f)과 sRGB 형식의 2D render target이다.
inline constexpr uint64 RenderTargetId = 4310;
inline constexpr uint64 SrgbRenderTargetId = 4311;
inline constexpr uint64 GroundTextureId = 4312;
inline constexpr uint64 PlainGroundTextureId = 4313;
inline constexpr uint64 AbsentAssetId = 4399;

inline constexpr Guid NodeAssetsGraph{0x4e41, 1};
inline constexpr Guid ConstantNode{0x4e41, 10};
inline constexpr Guid CallNode{0x4e41, 11};
inline constexpr Guid NextCallNode{0x4e41, 12};
inline constexpr Guid SumNode{0x4e41, 13};
inline constexpr Guid RetainedNode{0x4e41, 15};
// 첫 함수: 입력 A·B, 출력 Result. 둘째 함수: 입력 A·C, 출력 Extra·RESULT(대소문자만 다르다).
inline constexpr Guid FirstA{0x4e42, 1};
inline constexpr Guid FirstB{0x4e42, 2};
inline constexpr Guid FirstResult{0x4e42, 3};
inline constexpr Guid SecondA{0x4e43, 1};
inline constexpr Guid SecondC{0x4e43, 2};
inline constexpr Guid SecondExtra{0x4e43, 3};
inline constexpr Guid SecondResult{0x4e43, 4};
inline constexpr Guid TwinA{0x4e44, 1};
inline constexpr Guid TwinOtherA{0x4e44, 2};
inline constexpr Guid TwinResult{0x4e44, 3};
inline constexpr Guid ClashPin{0x4e45, 1};
inline constexpr Guid ClashOtherNode{0x4e45, 2};
inline constexpr uint64 NodeAssetsSource = 0x4e41ull;
inline constexpr uint64 NodeAssetsSeed = 0x4e41ull;

// 고른 에셋을 시험이 정하는 브라우저다.
struct ChosenAssets final : AssetBrowsingProvider {
    Result<void> SelectedAssets(Array<AssetId>& out) noexcept override {
        return out.TryAppend(chosen);
    }

    Result<void> ShowAssets(Span<const AssetId> assets) noexcept override {
        shown = assets[0];
        return Result<void>::Success();
    }

    Result<void> ImportInto(StringView) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> BeginCreate(editor::AssetInlineCreateArgs&&) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Span<const AssetId> chosen;
    // 마지막에 보이라고 한 에셋이다.
    AssetId shown{};
};

struct NodeAssetsBench {
    NodeAssetsBench() noexcept
        : root("material-node-assets"), project(env.allocator, root.Root()),
          hooks(env.allocator, env.types), registrations(env.allocator),
          catalog(env.allocator, env.names), browsing(env.allocator), document(env.allocator),
          layout(env.allocator) {
        ok = Make();
    }

    ~NodeAssetsBench() {
        browsing.RemoveProvider(browser);
        assets.Reset();
        applied.Release();
        set.Reset();
    }

    bool Make() noexcept {
        Allocator& allocator = env.allocator;
        if (!env.Ready() || !project.ready || !project.files.Ready() || !project.Rebuild() ||
            !root.made || !RegisterMaterialTypes(env.modules) || !catalog.Initialize() ||
            !RegisterMaterialAssetHooks(hooks, registrations)) {
            return false;
        }

        EditorPackageSetConfig config = Config(env, project);
        config.hooks = &hooks;
        auto packages = UniquePtr<EditorPackageSet>::TryMake(allocator, allocator, config);
        if (!packages || !packages.Value()->Initialize() || !lock.Acquire(project.layout, 0)) {
            return false;
        }

        set = Move(packages.Value());
        applied.Watch(*set);
        if (!MakeAsset<Texture2D>("T_Normal", NormalTextureId) ||
            !MakeAsset<Texture2D>("T_Mask", MaskTextureId) ||
            !MakeAsset<TextureCube>("T_Sky", CubeTextureId) ||
            !MakeAsset<RenderTargetTexture2D>("RT_Linear", RenderTargetId) ||
            !MakeAsset<RenderTargetTexture2D>("RT_Srgb", SrgbRenderTargetId) ||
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
                                        .catalog = catalog.Catalog(),
                                        .applied = &applied});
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
               WithBorrow<RenderTargetTexture2D>(
                   objects, RepresentativeOf(*set, SrgbRenderTargetId),
                   [](RenderTargetTexture2D& target) noexcept {
                       target.targetFormat = RenderTargetTextureFormat::RGBA8Srgb;
                       return true;
                   }) &&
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

    // 함수의 노출 이름을 바꾸고 저장한다(색인에 태그가 남는다).
    bool ExposeFunction(uint64 function, StringView caption) noexcept {
        return WithBorrow<MaterialFunction>(
                   set->Registry(), RepresentativeOf(*set, function),
                   [&](MaterialFunction& value) noexcept {
                       return value.userExposedCaption.TryAssign(caption).IsOk();
                   }) &&
               set->MarkDirty(FixedId(function)) &&
               set->Save(FixedId(function), lock, EditorSaveOptions{});
    }

    // 입력 둘과 출력(id가 0이면 뺀다)을 가진 함수 그래프를 넣는다.
    bool FillFunction(uint64 asset, const PinPair& inputs, const PinPair& outputs) noexcept {
        return FillFunction(RepresentativeOf(*set, asset), inputs, outputs);
    }

    bool FillFunction(ObjectHandle asset, const PinPair& inputs, const PinPair& outputs) noexcept {
        return WithBorrow<MaterialFunction>(
            set->Registry(), asset, [&](MaterialFunction& function) noexcept {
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
            edit.place = {.graph = NodeAssetsGraph, .node = id};
            if (node == nullptr ||
                !WithReference(node->type, node->properties.bytes.View(), field, asset,
                               edit.properties) ||
                !edits.TryPushBack(Move(edit))) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        return ApplyEdits(edits);
    }

    // node의 속성 전체를 properties로 바꾸는 편집을 처리기에 넘기고, 성공하면 문서에 적용한다.
    Result<void> ChangeRecord(Guid node, Array<uint8>&& properties) noexcept {
        Array<GraphNodePropertyEdit> edits(env.allocator);
        GraphNodePropertyEdit edit(env.allocator);
        edit.place = {.graph = NodeAssetsGraph, .node = node};
        edit.properties = Move(properties);
        if (auto added = edits.TryPushBack(Move(edit)); !added) {
            return added;
        }

        return ApplyEdits(edits);
    }

    Result<void> ApplyEdits(Array<GraphNodePropertyEdit>& edits) noexcept {
        const GraphReadView view = mutator->View();
        GraphCommandList list(env.allocator);
        GraphCommandList after(env.allocator);
        Array<editor::GraphNodeDescriptionEdit> descriptions(env.allocator);
        GraphNodePropertyChange change{.view = view,
                                       .nodes = edits,
                                       .descriptions = descriptions,
                                       .before = list,
                                       .after = after};
        if (auto adjusted = assets->Adjust(change); !adjusted) {
            return adjusted;
        }

        for (const GraphNodePropertyEdit& edit : edits) {
            if (auto written = list.SetNodeProperties(edit.place.graph, edit.place.node,
                                                      edit.properties.View());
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

    // 쓸 수 있는 레이어와 혼합, Vector3 입력들을 담은 Layer Stack의 Record다.
    Array<uint8> StackRecord(Span<const uint64> layers, Span<const uint64> blends,
                             Span<const StringView> inputs) noexcept {
        NodePropertyWriter writer(env.allocator,
                                  GeneratedType<material::LayerStackProperties>::Schema());
        const TypeSchema& inputSchema = GeneratedType<material::LayerStackInput>::Schema();
        Array<Array<uint8>> records(env.allocator);
        bool isMade = true;
        for (const StringView name : inputs) {
            NodePropertyWriter input(env.allocator, inputSchema);
            auto bytes = input.WriteText("inputName", name) &&
                                 input.WriteEnum("inputType", material::FunctionInputType::Vector3)
                             ? input.Finish()
                             : Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
            isMade = isMade && bytes && records.TryPushBack(Move(bytes.Value()));
        }

        isMade = isMade && WriteFunctionList(writer, "availableLayers", layers) &&
                 WriteFunctionList(writer, "availableBlends", blends) &&
                 writer.WriteRecordArray("layerInputs", inputSchema, records.View());
        CHECK(isMade);
        auto made = writer.Finish();
        CHECK(made);
        return made ? Move(made.Value()) : Array<uint8>(env.allocator);
    }

    bool WriteFunctionList(NodePropertyWriter& writer, StringView field,
                           Span<const uint64> functions) noexcept {
        const TypeSchema& schema = GeneratedType<material::MaterialAssetReference>::Schema();
        Array<Array<uint8>> records(env.allocator);
        for (const uint64 function : functions) {
            NodePropertyWriter reference(env.allocator, schema);
            auto bytes = reference.WriteGuid("assetId", FixedId(function).value)
                             ? reference.Finish()
                             : Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
            if (!bytes || !records.TryPushBack(Move(bytes.Value()))) {
                return false;
            }
        }

        return writer.WriteRecordArray(field, schema, records.View()).IsOk();
    }

    // Layer Stack의 Record가 차례로 names인 Vector3 입력을 갖는지다.
    bool HasStackInputs(Span<const uint8> properties, Span<const StringView> names) noexcept {
        auto reader = NodePropertyReader::Open(
            env.allocator, properties, GeneratedType<material::LayerStackProperties>::Schema());
        if (!reader) {
            return false;
        }

        auto list = reader.Value().OpenStructArray(
            "layerInputs", GeneratedType<material::LayerStackInput>::Schema());
        if (!list || list.Value().Count() != names.Size()) {
            return false;
        }

        for (usize index = 0; index < names.Size(); ++index) {
            auto input = list.Value().Element(index);
            if (!input || input.Value().ReadText("inputName").Value() != names[index] ||
                input.Value().ReadInteger("inputType", -1).Value() !=
                    static_cast<int64>(material::FunctionInputType::Vector3)) {
                return false;
            }
        }

        return true;
    }

    // Record의 참조 field와 샘플러 종류다.
    struct Seen {
        AssetId asset;
        bool classIsTexture2D = false;
        int64 sampler = -1;
        // 가상 텍스처 노드의 내용 종류다.
        int64 content = -1;
        bool isAdaptive = false;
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
        auto content = reader.Value().ReadInteger("materialType", -1);
        seen.content = content ? content.Value() : -1;
        auto adaptive = reader.Value().ReadBool("adaptive", false);
        seen.isAdaptive = adaptive && adaptive.Value();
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
    Array<AssetTypeHookRegistration> registrations;
    AssetDatabaseLock lock;
    UniquePtr<EditorPackageSet> set;
    MaterialCookCatalog catalog;
    ChosenAssets browser;
    ShellAssetBrowsing browsing;
    material_editor_test::AppliedAssetReaderFake applied;
    UniquePtr<MaterialNodeAssets> assets;
    GraphDocument document;
    GraphDocumentLayout layout;
    SeededGraphIdSource ids{NodeAssetsSeed, NodeAssetsGraph};
    UniquePtr<GraphMutator> mutator;
    bool ok = false;
};

} // namespace material_node_assets_test

#endif // ROCKS_WITH_EDITOR_DATA

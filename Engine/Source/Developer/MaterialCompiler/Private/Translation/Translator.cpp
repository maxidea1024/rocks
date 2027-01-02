#include "Translator.h"

#include <MaterialSchema/MaterialParameterMetadata.h>

#include <Core/Containers/HashSet.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialCompiler/MaterialLoweringContext.h>
#include <MaterialCompiler/MaterialLoweringTable.h>
#include <MaterialSchema/MaterialCollectionSignature.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialPrerequisite.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <Platform/Memory.h>

#include "../FindWholeResidentTextures.h"
#include "ExpandedGuid.h"
#include "LoweringContext.h"
#include "LoweringTable.h"
#include "MergeCollapsedGraphs.h"
#include "SurfaceShadingModels.h"

// 그래프 → IR 번역기 본체다(Docs/Design/MaterialSystem 6.8절).
namespace rocks::material::detail {

namespace {

// 출력 노드의 MS2a 핀 하나다(6.8절 "출력 노드 MS2a 핀과 진입점").
struct OutputSlot {
    StringView pin;
    IrEntry entry;
    MaterialPinType type;
};

// 진입점 순서(7.3절)대로다. 같은 진입점 안은 핀 순서다.
constexpr OutputSlot OutputSlots[] = {
    {"WorldPositionOffset", IrEntry::Vertex, MaterialPinType::Float3},
    {"AmbientOcclusion", IrEntry::Surface, MaterialPinType::Float1},
    {"Refraction", IrEntry::Surface, MaterialPinType::Float3},
    {"SurfaceThickness", IrEntry::Surface, MaterialPinType::Float1},
    {"Opacity", IrEntry::Opacity, MaterialPinType::Float1},
    {"OpacityMask", IrEntry::OpacityMask, MaterialPinType::Float1},
    {"PixelDepthOffset", IrEntry::PixelDepthOffset, MaterialPinType::Float1},
    {"Displacement", IrEntry::Displacement, MaterialPinType::Float1},
};

// CustomizedUv 출력 핀 키이자 Vertex 결과 slot이다(UE MP_CustomizedUVs0–7).
constexpr StringView CustomizedUvPins[] = {"CustomizedUv0", "CustomizedUv1", "CustomizedUv2",
                                           "CustomizedUv3", "CustomizedUv4", "CustomizedUv5",
                                           "CustomizedUv6", "CustomizedUv7"};

// 노드 종류 이름의 머티리얼 접두다(진단의 "(Node <짧은 이름>)" — 6.12절 MS2e2).
constexpr StringView MaterialNodeTypePrefix = "Material.";

// 사용자 보간이 있을 때 UV와 사용자 보간을 합친 scalar 상한이다(UE MaxNumScalars = 8 × 2 —
// HLSLMaterialTranslator.cpp:1851–1858, Renderer 21.9절 MSR22).
constexpr uint32 MaxInterpolantScalars = 16;
// UV 채널 하나의 scalar 수다(float2).
constexpr uint32 TexCoordScalars = 2;

// 영역의 진단용 영어 이름이다(V6 문구).
StringView DomainText(MaterialDomain domain) noexcept {
    switch (domain) {
    case MaterialDomain::Surface:
        return "Surface";
    case MaterialDomain::DeferredDecal:
        return "DeferredDecal";
    case MaterialDomain::LightFunction:
        return "LightFunction";
    case MaterialDomain::Volume:
        return "Volume";
    case MaterialDomain::PostProcess:
        return "PostProcess";
    case MaterialDomain::UserInterface:
        return "UserInterface";
    }

    return "unknown";
}

// 진입점이 정점 문맥 둘 중 하나인가.
bool IsVertexEntry(IrEntry entry) noexcept {
    return entry == IrEntry::Vertex || entry == IrEntry::VertexPrevious ||
           entry == IrEntry::CustomOutputVertex || entry == IrEntry::CustomOutputVertexPrevious;
}

// 출력 슬롯 진입점이 문맥에 속하는가(정점 슬롯은 정점·이전 정점 문맥 둘 다 — 6.9절).
bool SlotInContext(IrEntry entry, EvaluationContext context) noexcept {
    return context == EvaluationContext::Pixel ? !IsVertexEntry(entry) : IsVertexEntry(entry);
}

bool IsTranslucent(BlendMode mode) noexcept {
    return mode != BlendMode::Opaque && mode != BlendMode::Masked;
}

// 슬롯의 값을 읽는 pass가 있는 재질인가다. 밀어낸 표면은 Polyte가 그리는 Surface 영역의 Opaque와
// Masked에만 있다(Docs/Design/Polyte 9.1절).
bool SlotHasPass(const OutputSlot& slot, const MaterialTraitsDesc& traits) noexcept {
    return slot.entry != IrEntry::Displacement ||
           (traits.domain == MaterialDomain::Surface && !IsTranslucent(traits.blendMode));
}

// Surface 미연결 고전 핀이다(5.6.1절 MS11 — 픽셀 문맥 뿌리, 숨은 변환 고전 표면의 입력).
constexpr StringView ClassicOutputPins[] = {
    "BaseColor", "Metallic", "Specular",        "Roughness",   "Anisotropy",  "EmissiveColor",
    "Normal",    "Tangent",  "SubsurfaceColor", "CustomData0", "CustomData1", "ShadingModel"};

} // namespace

bool Translator::OutputPinActive(StringView key,
                                 const MaterialShadingModelSet* exact) const noexcept {
    const Optional<MaterialOutputPin> pin = FindMaterialOutputPin(key);
    if (!pin) {
        return false;
    }

    const MaterialTraitsDesc& traits = input_.traits;
    if (exact != nullptr || modelsKnown_) {
        const MaterialShadingModelSet models = exact != nullptr ? *exact : knownModels_;
        return IsMaterialOutputPinActive(pin.Value(),
                                         MaterialOutputPinState{traits, surfaceConnected_, models});
    }

    // traits가 shading model을 정하면(고전 preset, Surface 미연결) 그 집합이 곧 정확하다.
    if (!surfaceConnected_ && !traits.useMaterialAttributes &&
        traits.shadingModel != ShadingModelPreset::FromMaterialExpression) {
        const MaterialShadingModelSet models =
            MaterialShadingModelsForDomain(traits, MaterialShadingModelSet());
        return IsMaterialOutputPinActive(pin.Value(),
                                         MaterialOutputPinState{traits, surfaceConnected_, models});
    }

    // 그래프가 정한다: lit 모델 전부 또는 Unlit 하나(UE IsLit은 Unlit이 섞이면 거짓이다).
    MaterialTraitsDesc fromGraph = traits;
    fromGraph.shadingModel = ShadingModelPreset::FromMaterialExpression;
    MaterialShadingModelSet lit;
    for (uint32 model = static_cast<uint32>(ShadingModelPreset::DefaultLit);
         model <= static_cast<uint32>(ShadingModelPreset::ThinTranslucent); ++model) {
        lit.Add(static_cast<ShadingModelPreset>(model));
    }

    const MaterialShadingModelSet candidates[] = {
        MaterialShadingModelsForDomain(fromGraph, lit),
        MaterialShadingModelsForDomain(fromGraph,
                                       MaterialShadingModelSet::Of(ShadingModelPreset::Unlit))};
    for (const MaterialShadingModelSet& models : candidates) {
        if (IsMaterialOutputPinActive(pin.Value(),
                                      MaterialOutputPinState{traits, surfaceConnected_, models})) {
            return true;
        }
    }

    return false;
}

MaterialShadingModelSet Translator::ExactShadingModels() const noexcept {
    // 번역이 낸 집합은 Renderer 14.2절 번호 = ShadingModelPreset 값 비트다.
    MaterialTraitsDesc fromGraph = input_.traits;
    fromGraph.shadingModel = ShadingModelPreset::FromMaterialExpression;
    MaterialShadingModelSet reached;
    reached.bits = static_cast<uint16>(shadingModels_);
    return MaterialShadingModelsForDomain(fromGraph, reached);
}

Result<void> Translator::ResolveClassicModels(LoweringContext& context) noexcept {
    // ShadingModel 핀은 FromMaterialExpression일 때만 활성이다. 아니면 traits·영역이 정한다.
    MaterialShadingModelSet graph;
    if (OutputPinActive("ShadingModel", nullptr)) {
        auto connected = context.IsConnected("ShadingModel");
        if (!connected) {
            return Result<void>::Failure(connected.Error());
        }

        if (connected.Value()) {
            auto value = context.Input("ShadingModel");
            if (!value) {
                return Result<void>::Failure(value.Error());
            }

            if (value.Value() == NoIrValue) {
                // 위쪽 오류가 이미 진단했다.
                return Result<void>::Success();
            }

            auto reached = ReachableShadingModels(builder_, value.Value());
            if (!reached) {
                return Result<void>::Failure(reached.Error());
            }

            graph.bits = static_cast<uint16>(reached.Value());
        }
    }

    knownModels_ = MaterialShadingModelsForDomain(input_.traits, graph);
    modelsKnown_ = true;
    return Result<void>::Success();
}

Result<void> Translator::LowerOutputRoots(const nodegraph::GraphNode& output,
                                          RootPhase phase) noexcept {
    SystemAllocator scratch;
    Array<Name> roots(scratch);
    Array<usize> starts(scratch);
    Array<usize> order(scratch);
    if (auto rooted = ContextRoots(phase, roots); !rooted) {
        return rooted;
    }

    if (auto rooted = RootStarts(output, roots.View(), starts); !rooted) {
        return rooted;
    }

    if (auto planned = PlanOrder(starts.View(), order); !planned) {
        return planned;
    }

    return LowerPlanned(order.View());
}

Translator::Translator(Allocator& allocator, const MaterialTranslationInput& input,
                       MaterialTranslation& out) noexcept
    : allocator_(allocator), input_(input), out_(out), builder_(allocator), preview_(allocator),
      flattened_(allocator), flattenedGraphs_(allocator), flattenedSources_(allocator),
      snapshotProblems_(allocator), reportedLoops_(allocator), collapsedOwners_(allocator),
      expanded_(allocator), origins_(allocator), calls_(allocator), staleInputs_(allocator),
      callOutputs_(allocator), functionInputs_(allocator), snapshots_(allocator),
      syntheticOwners_(allocator), staticAlternatives_(allocator), staticRoots_(allocator),
      syntheticLayers_(allocator), layers_(allocator), layerDiagnostics_(allocator),
      nodes_(allocator), edges_(allocator), outputsVertex_(allocator), outputsPrevious_(allocator),
      outputsPixel_(allocator), statesVertex_(allocator), statesPrevious_(allocator),
      statesPixel_(allocator), outputsVirtualTexture_(allocator), statesVirtualTexture_(allocator),
      lowerings_(allocator), lazyNodes_(allocator), incomingStart_(allocator), incoming_(allocator),
      cutInputs_(allocator), results_(allocator), collections_(allocator), samplers_(allocator),
      deferred_(allocator), surfaces_(allocator), attributeEntries_(allocator),
      attributeRanges_(allocator), attributeOutputs_(allocator), aggregateLayouts_(allocator),
      aggregateSlots_(allocator), aggregateRecords_(allocator), aggregateValues_(allocator),
      defines_(allocator), customOutputs_(allocator), slotTexts_(allocator) {
}

namespace {

// snapshot의 그래프를 가진 에셋이다. 함수 인스턴스의 그래프는 기반 함수의 것이다.
Guid GraphOwner(const MaterialGraphSnapshot& snapshot) noexcept {
    return snapshot.baseAsset == Guid{} ? snapshot.asset : snapshot.baseAsset;
}

} // namespace

const nodegraph::GraphNode* Translator::FindNode(Guid id) const noexcept {
    const usize* index = nodes_.Find(id);
    return index == nullptr ? nullptr : &graph_->nodes[*index];
}

bool Translator::IsCut(Guid node, Name pin) const noexcept {
    return cutInputs_.Contains(PinKey{node, pin});
}

bool Translator::HasConnection(const nodegraph::GraphNode& consumer, Name pin) const noexcept {
    const nodegraph::GraphNode* current = &consumer;
    Name currentPin = pin;
    // 비활성 노드 사슬을 따라간다. 사슬은 노드 수를 넘을 수 없으므로 그만큼에서 멈춘다(순환 보호).
    for (usize step = 0; step <= graph_->nodes.Size(); ++step) {
        const usize* edgeIndex = edges_.Find(PinKey{current->id, currentPin});
        if (edgeIndex == nullptr) {
            return false;
        }

        const nodegraph::GraphEdge& edge = graph_->edges[*edgeIndex];
        const nodegraph::GraphNode* source = FindNode(edge.fromNode);
        if (source == nullptr) {
            return false;
        }

        if (source->enableState != nodegraph::NodeEnableState::Disabled) {
            return true;
        }

        const MaterialNodeDefinition* definition = input_.catalog.Find(source->type);
        if (definition == nullptr) {
            return false;
        }

        bool passed = false;
        for (const MaterialPassThrough& pair : definition->passThrough) {
            auto output = input_.names.TryFind(pair.output);
            auto inputPin = input_.names.TryFind(pair.input);
            if (output && inputPin && output.Value() == edge.fromPin) {
                current = source;
                currentPin = inputPin.Value();
                passed = true;
                break;
            }
        }

        if (!passed) {
            return false;
        }
    }

    return false;
}

Result<bool> Translator::ReferenceSampler(uint8 source, Guid id, uint32 samplers,
                                          uint32& count) noexcept {
    count = samplerCount_;
    for (const SamplerSlot& slot : samplers_) {
        if (slot.source == source && slot.id == id) {
            return Result<bool>::Success(true);
        }
    }

    if (samplerCount_ + samplers > Target(MaterialTargetField::MaxSamplers).maxSamplers) {
        count = samplerCount_ + samplers;
        return Result<bool>::Success(false);
    }

    if (auto added = samplers_.TryPushBack(SamplerSlot{source, id}); !added) {
        return Result<bool>::Failure(added.Error());
    }

    samplerCount_ += samplers;
    count = samplerCount_;
    return Result<bool>::Success(true);
}

Result<bool> Translator::ReferenceUserSceneTexture(StringView name, uint32& index) noexcept {
    auto interned = input_.names.TryIntern(name);
    if (!interned) {
        return Result<bool>::Failure(interned.Error());
    }

    for (usize at = 0; at < out_.userSceneTextures.Size(); ++at) {
        if (out_.userSceneTextures[at] == interned.Value()) {
            index = static_cast<uint32>(at);
            return Result<bool>::Success(true);
        }
    }

    if (out_.userSceneTextures.Size() >= MaxUserSceneTextures) {
        return Result<bool>::Success(false);
    }

    index = static_cast<uint32>(out_.userSceneTextures.Size());
    if (auto added = out_.userSceneTextures.TryPushBack(interned.Value()); !added) {
        return Result<bool>::Failure(added.Error());
    }

    return Result<bool>::Success(true);
}

Result<void> Translator::DeferError(IrValueId value, MaterialDiagnosticCode code, Guid node,
                                    StringView message, DeferredModelCondition models) noexcept {
    if (value == NoIrValue) {
        return Result<void>::Success();
    }

    return deferred_.TryPushBack(DeferredError{value, code, node, message, models});
}

Result<void> Translator::CheckDeferred() noexcept {
    // 피연산자 번호는 늘 그 값보다 작으므로 큰 번호부터 내려가며 퍼뜨리면 한 번에 끝난다.
    if (deferred_.IsEmpty()) {
        return Result<void>::Success();
    }

    const Span<const IrValue> values = builder_.Values();
    SystemAllocator scratch;
    Array<bool> reached(scratch);
    if (auto sized = reached.TryResize(values.Size()); !sized) {
        return sized;
    }

    for (bool& item : reached) {
        item = false;
    }

    for (const IrResult& result : results_) {
        reached[result.value] = true;
    }

    for (usize index = values.Size(); index > 0; --index) {
        if (!reached[index - 1]) {
            continue;
        }

        for (uint8 operand = 0; operand < values[index - 1].operandCount; ++operand) {
            reached[values[index - 1].operands[operand]] = true;
        }
    }

    for (const DeferredError& error : deferred_) {
        if (error.value >= values.Size() || !reached[error.value] ||
            !error.models.Holds(shadingModels_)) {
            continue;
        }

        if (auto reported = Report(nodegraph::GraphDiagnosticSeverity::Error, error.code,
                                   error.node, Name(), error.message);
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

Result<bool> Translator::ReferenceCollection(Guid asset) noexcept {
    for (const Guid& existing : collections_) {
        if (existing == asset) {
            return Result<bool>::Success(true);
        }
    }

    if (collections_.Size() >= MaxMaterialCollections) {
        return Result<bool>::Success(false);
    }

    if (auto added = collections_.TryPushBack(asset); !added) {
        return Result<bool>::Failure(added.Error());
    }

    return Result<bool>::Success(true);
}

const NodeLowering* Translator::FindLowering(Name type) const noexcept {
    return lowerings_.Find(type);
}

Result<void> Translator::AddLowering(StringView type, const NodeLowering& lowering, bool lazyInputs,
                                     Span<const StringView> eagerInputs) noexcept {
    auto name = input_.names.TryFind(type);
    if (!name) {
        // 문서에 없는 종류 이름은 pool에도 없다.
        return name.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                   : Result<void>::Failure(name.Error());
    }

    if (auto added = lowerings_.Insert(name.Value(), lowering); !added) {
        return Result<void>::Failure(added.Error());
    }

    if (lazyInputs) {
        if (auto added = lazyNodes_.Insert(name.Value(), eagerInputs); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> Translator::Report(nodegraph::GraphDiagnosticSeverity severity,
                                MaterialDiagnosticCode code, Guid node, Name pin,
                                StringView message) noexcept {
    return ReportInFunction(severity, code, node, pin, message, NoInnerFunction, Guid{});
}

Result<void> Translator::ReportInFunction(nodegraph::GraphDiagnosticSeverity severity,
                                          MaterialDiagnosticCode code, Guid node, Name pin,
                                          StringView message, uint32 innerSnapshot,
                                          Guid innerNode) noexcept {
    SystemAllocator scratch;
    String text(scratch);
    Guid outer = node;
    auto moved = DescribeOrigin(node, innerSnapshot, outer, text);
    if (!moved) {
        return Result<void>::Failure(moved.Error());
    }

    MaterialInnerSite inner = InnerSiteOf(innerSnapshot == NoInnerFunction ? node : innerNode);
    if (innerSnapshot != NoInnerFunction && innerNode == Guid{}) {
        inner.asset = GraphOwner(*snapshots_[innerSnapshot]);
    }

    if (text.IsEmpty()) {
        return ReportAt(severity, code, outer, moved.Value() ? Name() : pin, message, inner);
    }

    if (auto built = text.TryAppend(message); !built) {
        return built;
    }

    return ReportAt(severity, code, outer, Name(), text.View(), inner);
}

MaterialInnerSite Translator::InnerSiteOf(Guid node) const noexcept {
    Guid at = node;
    for (usize step = 0; step <= syntheticOwners_.Count(); ++step) {
        const Guid* owner = syntheticOwners_.Find(at);
        if (owner == nullptr) {
            break;
        }

        at = *owner;
    }

    const ExpandedOrigin* origin = origins_.Find(at);
    return origin != nullptr
               ? MaterialInnerSite{GraphOwner(*snapshots_[origin->snapshot]), origin->original}
               : MaterialInnerSite{};
}

Result<bool> Translator::DescribeOrigin(Guid node, uint32 innerSnapshot, Guid& outer,
                                        String& path) const noexcept {
    using OriginResult = Result<bool>;
    // 펼친 사본의 진단은 주 그래프의 가장 바깥 호출 노드 위치에 내고 호출 경로와 노드 종류를 문구
    // 앞에 붙인다(6.12절 MS2e2 — UE HLSLMaterialTranslator.cpp:4392–4437). 함수 사본 → 호출 노드,
    // 레이어 합성 호출 → 레이어 노드를 번갈아 끝까지 올라간다(합성 호출은 경로 이름에 넣지 않는다).
    SystemAllocator scratch;
    Array<uint32> chain(scratch);
    if (innerSnapshot != NoInnerFunction) {
        if (auto added = chain.TryPushBack(innerSnapshot); !added) {
            return OriginResult::Failure(added.Error());
        }
    }

    outer = node;
    bool moved = false;
    for (usize step = 0; step <= origins_.Count() + syntheticOwners_.Count(); ++step) {
        if (const ExpandedOrigin* origin = origins_.Find(outer)) {
            if (auto added = chain.TryPushBack(origin->snapshot); !added) {
                return OriginResult::Failure(added.Error());
            }

            outer = origin->call;
            moved = true;
            continue;
        }

        if (const Guid* owner = syntheticOwners_.Find(outer)) {
            outer = *owner;
            moved = true;
            continue;
        }

        break;
    }

    if (chain.IsEmpty()) {
        return OriginResult::Success(moved);
    }

    Result<void> built = path.TryAssign("(Function ");
    for (usize at = chain.Size(); built && at > 0; --at) {
        built = path.TryAppend(snapshots_[chain[at - 1]]->name);
        if (built && at > 1) {
            built = path.TryAppend("|");
        }
    }

    if (built) {
        built = path.TryAppend(") ");
    }

    const nodegraph::GraphNode* located = origins_.Contains(node) ? FindNode(node) : nullptr;
    if (built && located != nullptr && !(located->type == functionCallType_) &&
        !(located->type == functionInputType_) && !(located->type == functionOutputType_)) {
        auto type = input_.names.Acquire(located->type);
        if (!type) {
            return OriginResult::Failure(type.Error());
        }

        // 종류 짧은 이름이다(UE 클래스 이름에서 "MaterialExpression"을 뗀 것 — Rocks는
        // "Material.").
        StringView shortName = type.Value().View();
        if (shortName.StartsWith(MaterialNodeTypePrefix, StringComparison::CaseSensitive)) {
            auto rest =
                shortName.TryRightBytes(shortName.ByteCount() - MaterialNodeTypePrefix.ByteCount());
            shortName = rest ? rest.Value() : shortName;
        }

        const StringView parts[] = {"(Node ", shortName, ") "};
        for (StringView part : parts) {
            if (built) {
                built = path.TryAppend(part);
            }
        }
    }

    return built ? OriginResult::Success(moved) : OriginResult::Failure(built.Error());
}

Result<void> Translator::ReportWholeResidentTextures() noexcept {
    bool streams = false;
    for (const IrTexture& texture : out_.module.Textures()) {
        streams = streams || StreamsTextureMips(texture.kind);
    }

    if (!streams) {
        return Result<void>::Success();
    }

    Array<WholeResidentTexture> textures(allocator_);
    if (auto found = FindWholeResidentTextures(out_.module, textures); !found) {
        return found;
    }

    for (const WholeResidentTexture& texture : textures) {
        // WholeResidentCause 순서다.
        static constexpr StringView Messages[] = {
            "Gather reads the largest mip, so the texture is not streamed and all of its mips stay "
            "in memory",
            "Custom HLSL reads the texture in a way that needs every mip, so the texture is not "
            "streamed and all of its mips stay in memory",
            "Custom HLSL includes or defines can change how textures are read, so the textures of "
            "this material are not streamed and all of their mips stay in memory"};
        Name pin;
        if (!texture.input.IsEmpty()) {
            auto made = Names().TryIntern(texture.input);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            pin = made.Value();
        }

        if (auto reported = Report(nodegraph::GraphDiagnosticSeverity::Info,
                                   MaterialDiagnosticCode::WholeResidentTexture, texture.node, pin,
                                   Messages[static_cast<usize>(texture.cause)]);
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

Result<void> Translator::CollectExpandedSites() noexcept {
    if (origins_.Count() == 0 && syntheticOwners_.Count() == 0) {
        return Result<void>::Success();
    }

    SystemAllocator scratch;
    HashSet<Guid> seen(scratch);
    for (const IrValue& value : out_.module.Values()) {
        const Guid site = value.site.node;
        if (seen.Contains(site) ||
            (origins_.Find(site) == nullptr && syntheticOwners_.Find(site) == nullptr)) {
            continue;
        }

        if (auto added = seen.Add(Guid(site)); !added) {
            return Result<void>::Failure(added.Error());
        }

        MaterialExpandedSite expanded(out_.expandedSites.GetAllocator());
        expanded.site = site;
        expanded.inner = InnerSiteOf(site);
        if (auto described = DescribeOrigin(site, NoInnerFunction, expanded.node, expanded.path);
            !described) {
            return Result<void>::Failure(described.Error());
        }

        if (auto added = out_.expandedSites.TryPushBack(Move(expanded)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> Translator::ReportAt(nodegraph::GraphDiagnosticSeverity severity,
                                  MaterialDiagnosticCode code, Guid node, Name pin,
                                  StringView message, const MaterialInnerSite& inner) noexcept {
    if (severity == nodegraph::GraphDiagnosticSeverity::Error) {
        failed_ = true;
        ++errorCount_;
    }

    // 같은 (코드, 노드, 핀, 문구)는 한 번만 남긴다(여러 문맥에서 번역한 노드 — UE
    // HLSLMaterialTranslator.cpp:4446–4455). 오류 수는 세므로 노드는 그 문맥에서도 실패다.
    const uint32 diagnosticCode = ToDiagnosticCode(code);
    for (const nodegraph::GraphDiagnostic& item : out_.diagnostics.items) {
        if (item.code == diagnosticCode && item.node == node && item.pin == pin &&
            item.severity == severity && item.message.View() == message) {
            return Result<void>::Success();
        }
    }

    if (!inner.IsEmpty()) {
        const auto index = static_cast<uint32>(out_.diagnostics.items.Size());
        if (auto added = out_.innerSites.TryPushBack(MaterialDiagnosticInnerSite{index, inner});
            !added) {
            return added;
        }
    }

    // 하위 그래프에서 옮긴 노드는 원래 그래프 위치다(편집기가 그 그래프에서 노드를 찾는다).
    const Guid* owner = collapsedOwners_.Find(node);
    return out_.diagnostics.Add(severity, diagnosticCode, input_.asset,
                                owner != nullptr ? *owner : graph_->id, node, pin, message);
}

Result<void> Translator::RecordOutput(Guid node, Name pin, IrValueId value) noexcept {
    auto inserted = Outputs().Insert(PinKey{node, pin}, value);
    if (!inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    if (inserted.Value() == InsertOutcome::AlreadyPresent) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> Translator::BuildIndex() noexcept {
    for (usize index = 0; index < graph_->nodes.Size(); ++index) {
        if (auto added = nodes_.Insert(graph_->nodes[index].id, index); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    for (usize index = 0; index < graph_->edges.Size(); ++index) {
        const nodegraph::GraphEdge& edge = graph_->edges[index];
        if (auto added = edges_.Insert(PinKey{edge.toNode, edge.toPin}, index); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    // 들어오는 간선 인접 목록(CSR)이다. 간선 저장 순서를 그대로 둔다.
    if (auto sized = incomingStart_.TryResize(graph_->nodes.Size() + 1); !sized) {
        return sized;
    }

    for (usize& start : incomingStart_) {
        start = 0;
    }

    for (const nodegraph::GraphEdge& edge : graph_->edges) {
        if (const usize* target = nodes_.Find(edge.toNode)) {
            ++incomingStart_[*target + 1];
        }
    }

    for (usize index = 1; index < incomingStart_.Size(); ++index) {
        incomingStart_[index] += incomingStart_[index - 1];
    }

    if (auto sized = incoming_.TryResize(incomingStart_[graph_->nodes.Size()]); !sized) {
        return sized;
    }

    {
        SystemAllocator scratch;
        Array<usize> cursor(scratch);
        if (auto copied = cursor.TryAppend(incomingStart_.View()); !copied) {
            return copied;
        }

        for (usize index = 0; index < graph_->edges.Size(); ++index) {
            if (const usize* target = nodes_.Find(graph_->edges[index].toNode)) {
                incoming_[cursor[*target]++] = index;
            }
        }
    }

    const Span<const LoweringEntry> groups[] = {ConstantLowerings(),
                                                MathLowerings(),
                                                FlowLowerings(),
                                                ContextValueLowerings(),
                                                CoordinateLowerings(),
                                                TransformLowerings(),
                                                SwitchLowerings(),
                                                InterpolatorLowerings(),
                                                SupplyLowerings(),
                                                ParameterLowerings(),
                                                TextureLowerings(),
                                                SparseVolumeTextureLowerings(),
                                                VirtualTextureLowerings(),
                                                FontLowerings(),
                                                SceneLowerings(),
                                                SurfaceLowerings(),
                                                SurfaceOperatorLowerings(),
                                                SurfaceHelperLowerings(),
                                                OutputInputLowerings(),
                                                AttributeLowerings(),
                                                FunctionLowerings(),
                                                AdvancedLowerings(),
                                                NoiseLowerings(),
                                                CustomLowerings()};
    for (Span<const LoweringEntry> group : groups) {
        for (const LoweringEntry& entry : group) {
            if (auto added = AddLowering(entry.type, NodeLowering{entry.fn, nullptr},
                                         entry.lazyInputs, entry.eagerInputs);
                !added) {
                return added;
            }
        }
    }

    // 등록한 모듈의 노드다. 종류 이름은 엔진 노드와 겹치지 않는다(등록 검사).
    if (input_.nodes != nullptr) {
        for (const MaterialNodeGroup& group : input_.nodes->RegisteredGroups()) {
            if (group.lowerings == nullptr) {
                continue;
            }

            for (const MaterialLoweringEntry& entry : group.lowerings->entries) {
                if (auto added = AddLowering(entry.type, NodeLowering{nullptr, entry.fn},
                                             entry.lazyInputs, entry.eagerInputs);
                    !added) {
                    return added;
                }
            }
        }
    }

    auto reroute = input_.names.TryFind(nodegraph::RerouteNodeTypeName);
    auto rerouteIn = input_.names.TryIntern(nodegraph::ReroutePinIn);
    if (!rerouteIn) {
        return Result<void>::Failure(rerouteIn.Error());
    }

    auto rerouteOut = input_.names.TryIntern(nodegraph::ReroutePinOut);
    if (!rerouteOut) {
        return Result<void>::Failure(rerouteOut.Error());
    }

    auto usage = input_.names.TryFind("Material.NamedRerouteUsage");
    rerouteType_ = reroute ? reroute.Value() : Name();
    rerouteIn_ = rerouteIn.Value();
    rerouteOut_ = rerouteOut.Value();
    namedRerouteUsage_ = usage ? usage.Value() : Name();
    return Result<void>::Success();
}

Result<IrValueId> Translator::LowerConnection(const nodegraph::GraphNode& consumer, Name pin,
                                              bool& connected) noexcept {
    connected = false;
    const usize* edgeIndex = edges_.Find(PinKey{consumer.id, pin});
    if (edgeIndex == nullptr) {
        return Result<IrValueId>::Success(NoIrValue);
    }

    if (cutInputs_.Contains(PinKey{consumer.id, pin})) {
        // 계획 때 순환(V2)으로 진단하고 끊은 입력이다.
        connected = true;
        return Result<IrValueId>::Success(NoIrValue);
    }

    const nodegraph::GraphEdge& edge = graph_->edges[*edgeIndex];
    const nodegraph::GraphNode* source = FindNode(edge.fromNode);
    if (source == nullptr) {
        // 끊긴 간선은 문서 검증(GI2)이 막는다. 연결이 없는 것처럼 다룬다.
        return Result<IrValueId>::Success(NoIrValue);
    }

    if (source->enableState != nodegraph::NodeEnableState::Disabled &&
        calls_.Contains(source->id)) {
        // 펼친 호출 노드는 번역하지 않고 그 출력 사본의 입력으로 넘어간다(6.12절 MS2e2 — 쓰는
        // 출력만 번역한다, UE도 출력마다 compile한다).
        return LowerCallOutput(*source, edge.fromPin, connected);
    }

    if (source->enableState == nodegraph::NodeEnableState::Disabled) {
        // 비활성 노드는 통과 쌍이 있으면 그 입력을, 없으면 연결이 없는 것처럼
        // 다룬다(NodeGraph 6.5절).
        const MaterialNodeDefinition* definition = input_.catalog.Find(source->type);
        if (definition == nullptr) {
            return Result<IrValueId>::Success(NoIrValue);
        }

        for (const MaterialPassThrough& pair : definition->passThrough) {
            auto output = input_.names.TryFind(pair.output);
            if (!output || !(output.Value() == edge.fromPin)) {
                continue;
            }

            auto inputPin = input_.names.TryFind(pair.input);
            if (!inputPin) {
                return Result<IrValueId>::Success(NoIrValue);
            }

            const NodeState* state = States().Find(source->id);
            if (state != nullptr && *state == NodeState::Visiting) {
                if (auto reported = Report(nodegraph::GraphDiagnosticSeverity::Error,
                                           MaterialDiagnosticCode::Cycle, source->id, edge.fromPin,
                                           "Data flow cycle through a disabled node");
                    !reported) {
                    return Result<IrValueId>::Failure(reported.Error());
                }

                connected = true;
                return Result<IrValueId>::Success(NoIrValue);
            }

            if (auto marked = States().InsertOrAssign(source->id, NodeState::Visiting); !marked) {
                return Result<IrValueId>::Failure(marked.Error());
            }

            auto passed = LowerConnection(*source, inputPin.Value(), connected);
            States().Erase(source->id);
            return passed;
        }

        return Result<IrValueId>::Success(NoIrValue);
    }

    connected = true;
    return LowerNodeOutput(*source, edge.fromPin);
}

Result<IrValueId> Translator::LowerNodeOutput(const nodegraph::GraphNode& node, Name pin) noexcept {
    if (const IrValueId* known = Outputs().Find(PinKey{node.id, pin})) {
        return Result<IrValueId>::Success(*known);
    }

    const NodeState* state = States().Find(node.id);
    if (state == nullptr) {
        // 계획 밖의 요청이다(의존을 미리 알 수 없었다). 깊이 상한 안에서 재귀로 번역한다.
        if (depth_ >= MaxLoweringDepth) {
            if (auto reported = Report(nodegraph::GraphDiagnosticSeverity::Error,
                                       MaterialDiagnosticCode::GraphTooDeep, node.id, pin,
                                       "Node chain is deeper than the translator limit");
                !reported) {
                return Result<IrValueId>::Failure(reported.Error());
            }

            return Result<IrValueId>::Success(NoIrValue);
        }

        // 늦은 입력(번역 때 고르는 스위치의 가지)이다. 그 노드에서 닿는 노드로 작은 번역 순서를
        // 만들어 반복으로 번역한다(재귀는 스위치가 겹친 깊이만큼 — 6.9절 MS2b3).
        const usize* index = nodes_.Find(node.id);
        if (index == nullptr) {
            return Result<IrValueId>::Failure(ErrorCode::InvalidArgument);
        }

        SystemAllocator scratch;
        Array<usize> order(scratch);
        const usize starts[] = {*index};
        ++depth_;
        auto planned = PlanOrder(starts, order);
        auto lowered = planned ? LowerPlanned(order.View()) : Move(planned);
        --depth_;
        if (!lowered) {
            return Result<IrValueId>::Failure(lowered.Error());
        }

        if (const IrValueId* value = Outputs().Find(PinKey{node.id, pin})) {
            return Result<IrValueId>::Success(*value);
        }

        state = States().Find(node.id);
    }

    if (state != nullptr && *state == NodeState::Pending) {
        return PendingOutput(node, pin);
    }

    if (state != nullptr && *state == NodeState::Visiting) {
        if (auto reported = Report(nodegraph::GraphDiagnosticSeverity::Error,
                                   MaterialDiagnosticCode::Cycle, node.id, pin, "Data flow cycle");
            !reported) {
            return Result<IrValueId>::Failure(reported.Error());
        }

        return Result<IrValueId>::Success(NoIrValue);
    }

    if (state != nullptr && *state == NodeState::Done) {
        // 오류 없이 번역한 노드에 그 핀 값이 없으면 lowering이 내지 않은 출력 핀이다.
        if (auto reported = Report(nodegraph::GraphDiagnosticSeverity::Error,
                                   MaterialDiagnosticCode::InvalidProperty, node.id, pin,
                                   "Output pin has no value");
            !reported) {
            return Result<IrValueId>::Failure(reported.Error());
        }
    }

    return Result<IrValueId>::Success(NoIrValue);
}

Result<void> Translator::LowerNodeOnce(const nodegraph::GraphNode& node) noexcept {
    if (auto marked = States().InsertOrAssign(node.id, NodeState::Visiting); !marked) {
        return Result<void>::Failure(marked.Error());
    }

    const uint32 errorsBefore = errorCount_;
    // 연결된 입력이 값 없이 들어오면(위쪽 오류) 이 노드도 실패다 — 받는 쪽이 다시 진단하지 않는다.
    bool poisoned = false;
    Result<void> lowered = Result<void>::Success();
    if (!(rerouteType_ == Name()) && node.type == rerouteType_) {
        // 공통 재경유(Graph.Reroute)는 입력을 그대로 넘긴다.
        bool connected = false;
        auto value = LowerConnection(node, rerouteIn_, connected);
        if (!value) {
            lowered = Result<void>::Failure(value.Error());
        } else if (!connected) {
            lowered = Report(nodegraph::GraphDiagnosticSeverity::Error,
                             MaterialDiagnosticCode::MissingInput, node.id, rerouteIn_,
                             "Reroute has no input");
        } else if (value.Value() == NoIrValue) {
            poisoned = true;
        } else {
            lowered = RecordOutput(node.id, rerouteOut_, value.Value());
        }
    } else if (const MaterialNodeDefinition* definition = input_.catalog.Find(node.type);
               definition == nullptr ||
               (definition->status == MaterialNodeStatus::PrerequisiteMissing &&
                FindLowering(node.type) == nullptr)) {
        // 모르는 노드·TODO 노드는 바로 진단하지 않고 출력마다 자리 값을 낸다(static 해석·DCE 뒤
        // 살아 있는 것만 진단 — 6.10절 MS2c1).
        if (auto marked = States().InsertOrAssign(node.id, NodeState::Pending); !marked) {
            return Result<void>::Failure(marked.Error());
        }

        return Result<void>::Success();
    } else if (const NodeLowering* lowering = FindLowering(node.type); lowering == nullptr) {
        SystemAllocator scratch;
        String message(scratch);
        const StringView prerequisite = MaterialPrerequisiteId(definition->prerequisite);
        const bool waiting = definition->status == MaterialNodeStatus::PrerequisiteMissing &&
                             !prerequisite.IsEmpty();
        Result<void> built = waiting
                                 ? message.TryAssign("Node is not translated until prerequisite ")
                                 : message.TryAssign("Node is not translated in this stage yet");
        if (built && waiting) {
            built = message.TryAppend(prerequisite);
            if (built) {
                built = message.TryAppend(" exists");
            }
        }

        lowered =
            built ? Report(nodegraph::GraphDiagnosticSeverity::Error,
                           MaterialDiagnosticCode::NotYetLowered, node.id, Name(), message.View())
                  : Move(built);
    } else {
        LoweringContext context(*this, node, *definition);
        if (lowering->registered != nullptr) {
            MaterialLoweringContext registered(context);
            lowered = lowering->registered(registered);
        } else {
            lowered = lowering->builtin(context);
        }

        poisoned = context.Poisoned();
    }

    if (!lowered) {
        return lowered;
    }

    const NodeState state =
        errorCount_ == errorsBefore && !poisoned ? NodeState::Done : NodeState::Failed;
    if (auto marked = States().InsertOrAssign(node.id, state); !marked) {
        return Result<void>::Failure(marked.Error());
    }

    return Result<void>::Success();
}

Result<void> Translator::CollectDependencies(usize node, bool isPlan,
                                             Array<Dependency>& out) noexcept {
    out.Clear();
    const nodegraph::GraphNode& consumer = graph_->nodes[node];
    const MaterialNodeDefinition* consumerDefinition =
        consumer.enableState == nodegraph::NodeEnableState::Disabled
            ? input_.catalog.Find(consumer.type)
            : nullptr;
    for (usize at = incomingStart_[node]; at < incomingStart_[node + 1]; ++at) {
        const nodegraph::GraphEdge& edge = graph_->edges[incoming_[at]];
        if (isPlan && consumer.enableState != nodegraph::NodeEnableState::Disabled &&
            !IsEagerInput(consumer, edge.toPin)) {
            continue;
        }

        if (consumer.enableState == nodegraph::NodeEnableState::Disabled) {
            // 비활성 노드는 통과 쌍의 입력만 넘긴다(그 밖의 위쪽은 번역하지 않는다 —
            // NodeGraph 6.5절).
            bool passes = false;
            if (consumerDefinition != nullptr) {
                for (const MaterialPassThrough& pair : consumerDefinition->passThrough) {
                    auto inputPin = input_.names.TryFind(pair.input);
                    passes = passes || (inputPin && inputPin.Value() == edge.toPin);
                }
            }

            if (!passes) {
                continue;
            }
        }

        if (const usize* source = ResolveSource(edge)) {
            if (auto added = out.TryPushBack(Dependency{*source, PinKey{edge.toNode, edge.toPin}});
                !added) {
                return added;
            }
        }
    }

    // 레이어 노드는 사슬 끝 합성 호출의 첫 출력에 기댄다(간선이 없는 의존 — 6.12절 MS2e3).
    if (const LayerResult* layer = layers_.Find(consumer.id);
        layer != nullptr && layer->valid && !layer->passThrough) {
        nodegraph::GraphEdge edge;
        edge.fromNode = layer->output.node;
        edge.fromPin = layer->output.pin;
        if (const usize* source = ResolveSource(edge)) {
            if (auto added = out.TryPushBack(Dependency{*source, PinKey{consumer.id, Name()}});
                !added) {
                return added;
            }
        }
    }

    // 끈 FunctionInput과 이름 있는 재경유는 값을 내지 않는다. 계획에는 넣어도 번역이 건너뛴다.
    if (!isPlan && consumer.enableState == nodegraph::NodeEnableState::Disabled) {
        return Result<void>::Success();
    }

    // FunctionInput 사본은 호출 노드 입력을 읽는다(간선이 없는 의존 — 6.12절 MS2e2). 끊는 키는 그
    // 호출 노드 입력이다(LowerConnection이 본다).
    if (const PinKey* binding = functionInputs_.Find(consumer.id)) {
        if (const usize* edgeIndex = edges_.Find(*binding)) {
            if (const usize* source = ResolveSource(graph_->edges[*edgeIndex])) {
                if (auto added = out.TryPushBack(Dependency{*source, *binding}); !added) {
                    return added;
                }
            }
        }
    }

    // 이름 있는 재경유 쓰임은 선언 노드의 출력을 읽는다(간선이 없는 의존).
    if (const usize* source = NamedRerouteDeclaration(consumer)) {
        if (auto added = out.TryPushBack(Dependency{*source, PinKey{consumer.id, Name()}});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Guid Translator::ReadRerouteDeclaration(const nodegraph::GraphNode& usage) const noexcept {
    const MaterialNodeDefinition* definition = input_.catalog.Find(usage.type);
    if (definition == nullptr || definition->propertiesSchema == nullptr) {
        return Guid{};
    }

    SystemAllocator scratch;
    auto reader = nodegraph::NodePropertyReader::Open(scratch, usage.properties.bytes.View(),
                                                      definition->propertiesSchema());
    if (!reader) {
        return Guid{};
    }

    auto declaration = reader.Value().ReadGuid("declaration", Guid{});
    return declaration ? declaration.Value() : Guid{};
}

const usize*
Translator::NamedRerouteDeclaration(const nodegraph::GraphNode& consumer) const noexcept {
    if (namedRerouteUsage_ == Name() || !(consumer.type == namedRerouteUsage_)) {
        return nullptr;
    }

    return nodes_.Find(CopiedNodeId(consumer.id, ReadRerouteDeclaration(consumer)));
}

bool Translator::IsEagerInput(const nodegraph::GraphNode& consumer, Name pin) const noexcept {
    const Span<const StringView>* eager = lazyNodes_.Find(consumer.type);
    if (eager == nullptr) {
        return true;
    }

    for (StringView key : *eager) {
        auto name = input_.names.TryFind(key);
        if (name && name.Value() == pin) {
            return true;
        }
    }

    return false;
}

Result<void> Translator::RootStarts(const nodegraph::GraphNode& output, Span<const Name> roots,
                                    Array<usize>& starts) noexcept {
    starts.Clear();
    for (const nodegraph::GraphEdge& edge : graph_->edges) {
        bool active = false;
        for (Name root : roots) {
            active = active || edge.toPin == root;
        }

        if (!(edge.toNode == output.id) || !active) {
            continue;
        }

        if (const usize* source = ResolveSource(edge)) {
            if (auto added = starts.TryPushBack(*source); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> Translator::LowerPlanned(Span<const usize> order) noexcept {
    for (usize index : order) {
        const nodegraph::GraphNode& node = graph_->nodes[index];
        if (node.enableState == nodegraph::NodeEnableState::Disabled ||
            States().Contains(node.id)) {
            continue;
        }

        if (auto lowered = LowerNodeOnce(node); !lowered) {
            return lowered;
        }
    }

    return Result<void>::Success();
}

Result<void> Translator::PlanOrder(Span<const usize> starts, Array<usize>& order) noexcept {
    // 반복 깊이 우선(회색 = 방문 중, 검정 = 끝). 이미 번역한 노드는 검정, 번역 중인 노드(늦은
    // 입력을 요청한 스위치와 그 위 — 6.9절)는 회색으로 시작한다.
    enum class Mark : uint8 {
        White = 0,
        Gray = 1,
        Black = 2
    };

    struct Frame {
        usize node = 0;
        usize next = 0;
        usize first = 0;
        usize count = 0;
    };

    SystemAllocator scratch;
    Array<Mark> marks(scratch);
    if (auto sized = marks.TryResize(graph_->nodes.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < marks.Size(); ++index) {
        const NodeState* state = States().Find(graph_->nodes[index].id);
        marks[index] = state == nullptr                ? Mark::White
                       : *state == NodeState::Visiting ? Mark::Gray
                                                       : Mark::Black;
    }

    // 프레임마다 의존 목록을 한 배열에 이어 둔다(프레임이 끝나면 그 꼬리를 버린다).
    Array<Dependency> pending(scratch);
    Array<Dependency> collected(scratch);
    Array<Frame> stack(scratch);
    const auto push = [&](usize node) noexcept -> Result<void> {
        marks[node] = Mark::Gray;
        if (auto gathered = CollectDependencies(node, true, collected); !gathered) {
            return gathered;
        }

        Frame frame;
        frame.node = node;
        frame.first = pending.Size();
        frame.count = collected.Size();
        for (const Dependency& dependency : collected) {
            if (auto added = pending.TryPushBack(dependency); !added) {
                return added;
            }
        }

        return stack.TryPushBack(frame);
    };

    for (usize start : starts) {
        if (marks[start] != Mark::White) {
            continue;
        }

        if (auto pushed = push(start); !pushed) {
            return pushed;
        }

        while (!stack.IsEmpty()) {
            Frame& top = stack[stack.Size() - 1];
            if (top.next < top.count) {
                const Dependency dependency = pending[top.first + top.next];
                ++top.next;
                if (marks[dependency.source] == Mark::Gray) {
                    // 순환 간선이다: 진단하고 그 입력을 끊는다.
                    if (auto cut = cutInputs_.Insert(dependency.input, true); !cut) {
                        return Result<void>::Failure(cut.Error());
                    }

                    // 펼치지 못한 접힌 노드의 고리는 이미 알렸다(PrepareGraph).
                    if (reportedLoops_.Contains(dependency.input.node) &&
                        reportedLoops_.Contains(graph_->nodes[dependency.source].id)) {
                        continue;
                    }

                    if (auto reported = Report(nodegraph::GraphDiagnosticSeverity::Error,
                                               MaterialDiagnosticCode::Cycle, dependency.input.node,
                                               dependency.input.pin, "Data flow cycle");
                        !reported) {
                        return reported;
                    }
                } else if (marks[dependency.source] == Mark::White) {
                    if (auto pushed = push(dependency.source); !pushed) {
                        return pushed;
                    }
                }

                continue;
            }

            const Frame finished = top;
            (void)stack.TryPopBack();
            if (auto shrunk = pending.TryResize(finished.first); !shrunk) {
                return shrunk;
            }

            marks[finished.node] = Mark::Black;
            if (auto added = order.TryPushBack(finished.node); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> Translator::CheckParameterNames() noexcept {
    // V8(6.8절): 파라미터 마커 노드의 parameterName이 대소문자 무시로 같고 종류가 다르면 오류다.
    // scope별이다(6.12절 MS2e2): 주 그래프와 "공유" 파라미터는 전역 scope(Guid{}) 하나, 공유가 아닌
    // 사본 파라미터는 그 호출 노드 scope다.
    // 종류는 파라미터 값 hook의 MaterialParameterType이다(UE EMaterialParameterType — 개정 58
    // UXR16). 파라미터 마커 노드는 모두 hook을 가진다(카탈로그 등록 검사).
    struct Seen {
        StringView name;
        MaterialParameterType kind = MaterialParameterType::Scalar;
        Guid scope;
    };

    SystemAllocator scratch;
    Array<Seen> seen(scratch);
    for (const nodegraph::GraphNode& node : graph_->nodes) {
        const MaterialNodeDefinition* definition = input_.catalog.Find(node.type);
        if (definition == nullptr || definition->propertiesSchema == nullptr ||
            !HasNodeFlag(definition->flags, MaterialNodeFlags::Parameter)) {
            continue;
        }

        auto reader = nodegraph::NodePropertyReader::Open(scratch, node.properties.bytes.View(),
                                                          definition->propertiesSchema());
        if (!reader) {
            // 속성을 읽지 못하는 노드는 그 노드의 lowering이 진단한다.
            continue;
        }

        if (definition->parameterValue == nullptr) {
            // 카탈로그가 막는다(파라미터 마커 노드는 hook이 있어야 등록된다) — 정의 결함이다.
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        MaterialParameterMetadata metadata;
        auto read = definition->parameterValue(reader.Value(), metadata);
        if (!read) {
            if (read.Error() == ErrorCode::OutOfMemory || read.Error() == ErrorCode::NotFound) {
                return Result<void>::Failure(read.Error());
            }

            // 속성이 손상된 노드는 그 노드의 lowering이 진단한다(위와 같다).
            continue;
        }

        if (!read.Value()) {
            continue;
        }

        const MaterialParameterType kind = metadata.type;

        auto name = reader.Value().ReadText("parameterName");
        if (!name || name.Value().IsEmpty()) {
            continue;
        }

        Guid scope;
        if (const ExpandedOrigin* origin = origins_.Find(node.id)) {
            auto shared = reader.Value().ReadBool("shared", false);
            if (!shared && shared.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(shared.Error());
            }

            scope = shared && shared.Value() ? Guid{} : origin->call;
        }

        for (const Seen& earlier : seen) {
            if (earlier.scope == scope && NameTextEquals(earlier.name, name.Value()) &&
                earlier.kind != kind) {
                if (auto reported =
                        Report(nodegraph::GraphDiagnosticSeverity::Error,
                               MaterialDiagnosticCode::ParameterConflict, node.id, Name(),
                               "Parameter name is used by a parameter of another kind");
                    !reported) {
                    return reported;
                }

                break;
            }
        }

        if (auto added = seen.TryPushBack(Seen{name.Value(), kind, scope}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> Translator::TranslateOutputs(const nodegraph::GraphNode& output) noexcept {
    const MaterialNodeDefinition* definition = input_.catalog.Find(output.type);
    if (definition == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto marked = States().InsertOrAssign(output.id, NodeState::Visiting); !marked) {
        return Result<void>::Failure(marked.Error());
    }

    LoweringContext context(*this, output, *definition);
    // 속성 집합 출력이면 진입점 칸을 기록에서 읽는다(6.12절 MS2e1). 개별 핀 연결은 V5다. 아니면
    // Attributes 핀 연결이 V5다.
    const bool attributes = input_.traits.useMaterialAttributes;
    SystemAllocator scratch;
    Array<MaterialAttributeEntry> entries(scratch);
    if (attributes) {
        auto record = AttributesFromOutput(context, entries);
        if (!record) {
            return record;
        }

    } else if (context_ == EvaluationContext::Pixel) {
        auto connected = context.IsConnected("Attributes");
        if (!connected) {
            return Result<void>::Failure(connected.Error());
        }

        if (connected.Value()) {
            if (auto reported = context.Warning(
                    MaterialDiagnosticCode::InactiveOutput, "Attributes",
                    "Attributes pin is used only when the material uses material attributes; it "
                    "is ignored");
                !reported) {
                return reported;
            }
        }
    }

    if (attributes && context_ == EvaluationContext::Pixel) {
        // Surface 핀은 속성 집합이어도 쓴다(UE CompilePropertyEx — 5.6.1절). 나머지 개별 핀은
        // 숨김이다.
        Array<StringView> ignored(scratch);
        for (const MaterialOutputPinInfo& info : MaterialOutputPins()) {
            if (info.pin != MaterialOutputPin::Attributes &&
                info.pin != MaterialOutputPin::Surface) {
                if (auto added = ignored.TryPushBack(info.key); !added) {
                    return added;
                }
            }
        }

        for (StringView pin : ignored) {
            auto connected = context.IsConnected(pin);
            if (!connected) {
                return Result<void>::Failure(connected.Error());
            }

            if (connected.Value()) {
                if (auto reported = context.Warning(
                        MaterialDiagnosticCode::InactiveOutput, pin,
                        "Output pin is not used when the material uses material attributes; it is "
                        "ignored");
                    !reported) {
                    return reported;
                }
            }
        }
    }

    // 픽셀 문맥은 표면을 먼저 번역해 shading model 집합을 정하고, 그 집합에서 활성인 핀만
    // 번역한다(5.6.1절 MS11 — UE는 활성 속성만 컴파일하므로 비활성 핀 아래 노드는 진단도 없다).
    if (context_ == EvaluationContext::Pixel) {
        if (attributes) {
            attributeOutputs_.Clear();
            for (const MaterialAttributeEntry& entry : entries) {
                if (auto copied = attributeOutputs_.TryPushBack(entry); !copied) {
                    return copied;
                }
            }
        } else if (!surfaceConnected_) {
            if (auto resolved = ResolveClassicModels(context); !resolved) {
                return resolved;
            }

            if (auto lowered = LowerOutputRoots(output, RootPhase::Classic); !lowered) {
                return lowered;
            }
        }

        if (auto surface = TranslateSurface(context); !surface) {
            return surface;
        }

        if (surfacePending_) {
            knownModels_ = ExactShadingModels();
            modelsKnown_ = true;
        }

        if (auto lowered = LowerOutputRoots(output, RootPhase::Slots); !lowered) {
            return lowered;
        }
    }

    for (const OutputSlot& slot : OutputSlots) {
        if (attributes) {
            if (!SlotInContext(slot.entry, context_) || !OutputPinActive(slot.pin, nullptr) ||
                !SlotHasPass(slot, input_.traits)) {
                continue;
            }

            const MaterialAttributeDefinition* definition = FindAttributeByName(slot.pin);
            if (definition == nullptr) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            // 설정하지 않은 높이는 0이 아니라 "변위 없음"이다.
            bool stored = slot.entry != IrEntry::Displacement;
            for (const MaterialAttributeEntry& entry : entries) {
                stored = stored || entry.id == definition->id;
            }

            if (!stored) {
                continue;
            }

            auto value = context.AttributeValue(entries.View(), *definition);
            if (!value) {
                return Result<void>::Failure(value.Error());
            }

            auto coerced = context.Coerce(value.Value(), slot.type, slot.pin);
            if (!coerced) {
                return Result<void>::Failure(coerced.Error());
            }

            if (coerced.Value() == NoIrValue) {
                continue;
            }

            const IrEntry entry = context_ == EvaluationContext::VertexPrevious
                                      ? IrEntry::VertexPrevious
                                      : slot.entry;
            if (auto added = results_.TryPushBack(IrResult{entry, slot.pin, coerced.Value()});
                !added) {
                return added;
            }

            continue;
        }

        auto connected = context.IsConnected(slot.pin);
        if (!connected) {
            return Result<void>::Failure(connected.Error());
        }

        if (!SlotInContext(slot.entry, context_)) {
            continue;
        }

        if (!OutputPinActive(slot.pin, nullptr) || !SlotHasPass(slot, input_.traits)) {
            bool isIgnored = connected.Value();
            if (isIgnored) {
                auto used = MaskedVariantUsesPin(output, slot.pin);
                if (!used) {
                    return Result<void>::Failure(used.Error());
                }

                isIgnored = !used.Value();
            }

            if (isIgnored) {
                if (auto reported = context.Warning(
                        MaterialDiagnosticCode::InactiveOutput, slot.pin,
                        "Output pin is not used by this domain, blend mode and shading model; it "
                        "is ignored");
                    !reported) {
                    return reported;
                }
            }

            continue;
        }

        if (slot.entry == IrEntry::Displacement && !connected.Value()) {
            continue;
        }

        auto value = context.Input(slot.pin);
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        auto coerced = context.Coerce(value.Value(), slot.type, slot.pin);
        if (!coerced) {
            return Result<void>::Failure(coerced.Error());
        }

        if (coerced.Value() == NoIrValue) {
            continue;
        }

        const IrEntry entry =
            context_ == EvaluationContext::VertexPrevious ? IrEntry::VertexPrevious : slot.entry;
        if (auto added = results_.TryPushBack(IrResult{entry, slot.pin, coerced.Value()}); !added) {
            return added;
        }
    }

    if (context_ == EvaluationContext::Pixel) {
        if (auto finished = FinishSurface(context); !finished) {
            return finished;
        }
    }

    if (auto marked = States().InsertOrAssign(output.id, NodeState::Done); !marked) {
        return Result<void>::Failure(marked.Error());
    }

    return Result<void>::Success();
}

Result<void> Translator::ContextRoots(RootPhase phase, Array<Name>& roots) const noexcept {
    roots.Clear();
    // 이름이 문서에 있으면 뿌리로 넣는다(없으면 그 핀에 연결도 없다).
    const auto addRoot = [this, &roots](StringView key) noexcept -> Result<void> {
        auto pin = input_.names.TryFind(key);
        if (!pin) {
            return pin.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                      : Result<void>::Failure(pin.Error());
        }

        return roots.TryPushBack(pin.Value());
    };

    const bool attributes = input_.traits.useMaterialAttributes;
    const bool pixel = context_ == EvaluationContext::Pixel;
    if (phase == RootPhase::Classic) {
        // 숨은 변환 고전 표면의 입력이다(5.6.1절 MS11 — 고전 기록은 Opacity 핀도 읽는다).
        if (!pixel || attributes || surfaceConnected_) {
            return Result<void>::Success();
        }

        for (StringView key : ClassicOutputPins) {
            if (key == StringView("ShadingModel") || !OutputPinActive(key, nullptr)) {
                continue;
            }

            if (auto added = addRoot(key); !added) {
                return added;
            }
        }

        // Volume 숨은 변환(VolumetricFogCloud 기록)은 AO 핀도 읽는다.
        if (input_.traits.domain == MaterialDomain::Volume &&
            OutputPinActive("AmbientOcclusion", nullptr)) {
            if (auto added = addRoot("AmbientOcclusion"); !added) {
                return added;
            }
        }

        return OutputPinActive("Opacity", nullptr) ? addRoot("Opacity") : Result<void>::Success();
    }

    if (phase == RootPhase::Context) {
        // 속성 집합 출력은 모든 문맥의 뿌리다(6.12절 MS2e1 — 칸마다 그 진입점 문맥에서 읽는다).
        // Surface 핀은 속성 집합이어도 픽셀 문맥 뿌리다(5.6.1절 MS11).
        if (attributes) {
            if (auto added = addRoot("Attributes"); !added) {
                return added;
            }

            return pixel ? addRoot("Surface") : Result<void>::Success();
        }

        // 픽셀 문맥은 shading model 집합을 정하는 핀부터다: Surface 핀(표면 트리의 뿌리 — 6.11절
        // MS2d1), 연결이 없으면 ShadingModel 핀이다. 나머지는 집합을 정한 뒤(Classic·Slots)다.
        if (pixel) {
            if (auto added = addRoot("Surface"); !added) {
                return added;
            }

            if (!surfaceConnected_ && OutputPinActive("ShadingModel", nullptr)) {
                return addRoot("ShadingModel");
            }

            return Result<void>::Success();
        }
    } else if (attributes) {
        // 속성 집합의 칸은 Context 단계에서 이미 번역했다.
        return Result<void>::Success();
    }

    for (const OutputSlot& slot : OutputSlots) {
        if (!SlotInContext(slot.entry, context_) || !OutputPinActive(slot.pin, nullptr)) {
            continue;
        }

        if (auto added = addRoot(slot.pin); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> Translator::CheckContextValues() noexcept {
    // 진입점 결과에서 닿는 값만 본다(DCE 뒤 — UE도 활성 속성에서 닿는 식만 컴파일한다). 단계는
    // 정점(정점·이전 정점 진입점)과 픽셀 둘이다.
    const Span<const MaterialContextValue> table = MaterialContextValues();
    SystemAllocator scratch;
    Array<bool> visited(scratch);
    if (auto sized = visited.TryResize(builder_.Count()); !sized) {
        return sized;
    }

    Array<IrValueId> stack(scratch);
    // 픽셀 단계를 먼저 보며 닿는 보간 값을 모으고, 정점 단계는 정점 진입점 결과와 그 보간 값의 정점
    // 쪽을 본다(DCE 뒤 — 결과에서 빠진 보간기는 진단하지 않는다, UE
    // HLSLMaterialTranslator.cpp:771–809).
    Array<IrValueId> interpolated(scratch);
    for (uint32 stage = 0; stage < 2; ++stage) {
        const bool vertex = stage == 1;
        for (bool& item : visited) {
            item = false;
        }

        for (const IrResult& result : results_) {
            if (IsVertexEntry(result.entry) != vertex) {
                continue;
            }

            if (auto pushed = stack.TryPushBack(result.value); !pushed) {
                return pushed;
            }
        }

        if (vertex) {
            // 픽셀 진입점이 보간하는 정점 값도 정점 단계다.
            for (IrValueId operand : interpolated) {
                if (auto pushed = stack.TryPushBack(operand); !pushed) {
                    return pushed;
                }
            }
        }

        while (!stack.IsEmpty()) {
            auto popped = stack.TryPopBack();
            if (!popped) {
                return Result<void>::Failure(popped.Error());
            }

            const IrValueId id = popped.Value();
            if (visited[id]) {
                continue;
            }

            visited[id] = true;
            const IrValue& value = builder_.Value(id);
            if (value.op == IrOp::Interpolate) {
                // 보간 값 아래는 정점 단계다(정점 단계 차례에 본다 — 6.9절 MS2b4a).
                if (auto added = interpolated.TryPushBack(value.operands[0]); !added) {
                    return added;
                }

                continue;
            }

            if (vertex && (value.op == IrOp::Ddx || value.op == IrOp::Ddy)) {
                if (auto reported = Report(nodegraph::GraphDiagnosticSeverity::Error,
                                           MaterialDiagnosticCode::StageViolation, value.site.node,
                                           Name(), "Pixel-only value reaches a vertex output");
                    !reported) {
                    return reported;
                }

                continue;
            }

            if (value.op == IrOp::Extern && value.immediate[0] < table.Size()) {
                const MaterialContextValue& context = table[static_cast<usize>(value.immediate[0])];
                const MaterialStageMask stageMask =
                    vertex ? MaterialVertexStage : MaterialPixelStage;
                if ((context.stages & stageMask) == 0) {
                    SystemAllocator text;
                    String message(text);
                    const StringView parts[] = {"'", context.name, "' is not available in the ",
                                                vertex ? StringView("vertex") : StringView("pixel"),
                                                " stage"};
                    for (StringView part : parts) {
                        if (auto appended = message.TryAppend(part); !appended) {
                            return appended;
                        }
                    }

                    if (auto reported = Report(nodegraph::GraphDiagnosticSeverity::Error,
                                               MaterialDiagnosticCode::StageViolation,
                                               value.site.node, Name(), message.View());
                        !reported) {
                        return reported;
                    }
                }

                if ((context.domains & ToMask(input_.traits.domain)) == 0) {
                    SystemAllocator text;
                    String message(text);
                    const StringView parts[] = {"'", context.name, "' is not available in the ",
                                                DomainText(input_.traits.domain),
                                                " material domain"};
                    for (StringView part : parts) {
                        if (auto appended = message.TryAppend(part); !appended) {
                            return appended;
                        }
                    }

                    if (auto reported = Report(nodegraph::GraphDiagnosticSeverity::Error,
                                               MaterialDiagnosticCode::UnsupportedCapability,
                                               value.site.node, Name(), message.View());
                        !reported) {
                        return reported;
                    }
                }
            }

            for (uint8 index = 0; index < value.operandCount; ++index) {
                if (auto pushed = stack.TryPushBack(value.operands[index]); !pushed) {
                    return pushed;
                }
            }
        }
    }

    // V15(6.9절 MS2b3): 깊이에 닿는 진입점(WPO·OpacityMask·PDO·Displacement)에서 렌더 경로 조건
    // 값이 닿으면 오류다(공통 depth pass와 경로 전용 base pass의 깊이가 달라진다 — 5장 V15).
    const IrEntry depthEntries[] = {IrEntry::Vertex, IrEntry::VertexPrevious, IrEntry::OpacityMask,
                                    IrEntry::PixelDepthOffset, IrEntry::Displacement};
    const MaterialContextValue* deferred = FindMaterialContextValue("RenderPathDeferred");
    const MaterialContextValue* forward = FindMaterialContextValue("RenderPathForwardPlus");
    for (bool& item : visited) {
        item = false;
    }

    for (const IrResult& result : results_) {
        bool depth = false;
        for (IrEntry entry : depthEntries) {
            depth = depth || result.entry == entry;
        }

        // 정점 진입점은 WPO만 깊이에 닿는다(CustomizedUv는 아니다).
        depth = depth &&
                (!IsVertexEntry(result.entry) || result.slot == StringView("WorldPositionOffset"));

        if (depth) {
            if (auto pushed = stack.TryPushBack(result.value); !pushed) {
                return pushed;
            }
        }
    }

    while (!stack.IsEmpty()) {
        auto popped = stack.TryPopBack();
        if (!popped) {
            return Result<void>::Failure(popped.Error());
        }

        const IrValueId id = popped.Value();
        if (visited[id]) {
            continue;
        }

        visited[id] = true;
        const IrValue& value = builder_.Value(id);
        if (value.op == IrOp::Extern && value.immediate[0] < table.Size() &&
            (&table[static_cast<usize>(value.immediate[0])] == deferred ||
             &table[static_cast<usize>(value.immediate[0])] == forward)) {
            if (auto reported =
                    Report(nodegraph::GraphDiagnosticSeverity::Error,
                           MaterialDiagnosticCode::RenderPathDepth, value.site.node, Name(),
                           "Render path switch reaches WorldPositionOffset, "
                           "OpacityMask, PixelDepthOffset or Displacement");
                !reported) {
                return reported;
            }
        }

        for (uint8 index = 0; index < value.operandCount; ++index) {
            if (auto pushed = stack.TryPushBack(value.operands[index]); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<IrValueId> Translator::LowerInContext(EvaluationContext context,
                                             const nodegraph::GraphNode& consumer, Name pin,
                                             bool& connected) noexcept {
    const EvaluationContext saved = context_;
    context_ = context;
    auto value = LowerConnection(consumer, pin, connected);
    context_ = saved;
    return value;
}

Result<void> Translator::AttributesFromOutput(LoweringContext& context,
                                              Array<MaterialAttributeEntry>& entries) noexcept {
    entries.Clear();
    auto connected = context.IsConnected("Attributes");
    if (!connected || !connected.Value()) {
        return connected ? Result<void>::Success() : Result<void>::Failure(connected.Error());
    }

    auto value = context.Input("Attributes");
    if (!value || value.Value() == NoIrValue) {
        return value ? Result<void>::Success() : Result<void>::Failure(value.Error());
    }

    auto copied = CopyAttributes(value.Value(), entries);
    if (!copied) {
        return Result<void>::Failure(copied.Error());
    }

    if (!copied.Value()) {
        // UE MaterialIRModuleBuilder.cpp:712–716(속성 집합이 아닌 값).
        return context.Error(MaterialDiagnosticCode::TypeMismatch, "Attributes",
                             "Cannot connect a non MaterialAttributes node to a MaterialAttributes "
                             "pin.");
    }

    return Result<void>::Success();
}

Result<uint32> Translator::CountPixelTexCoords() noexcept {
    const Span<const IrValue> values = builder_.Values();
    Array<bool> reached(allocator_);
    if (auto sized = reached.TryResize(values.Size()); !sized) {
        return Result<uint32>::Failure(sized.Error());
    }

    for (bool& item : reached) {
        item = false;
    }

    for (const IrResult& result : results_) {
        const bool vertexStage = result.entry == IrEntry::Vertex ||
                                 result.entry == IrEntry::VertexPrevious ||
                                 result.entry == IrEntry::CustomOutputVertex ||
                                 result.entry == IrEntry::CustomOutputVertexPrevious;
        if (!vertexStage) {
            reached[result.value] = true;
        }
    }

    // 피연산자 번호는 늘 그 값보다 작으므로 큰 번호부터 내려가면 한 번에 퍼진다. 보간 값 아래는
    // 정점에서 읽으므로 세지 않는다.
    uint32 count = 0;
    const Span<const MaterialContextValue> table = MaterialContextValues();
    for (usize index = values.Size(); index > 0; --index) {
        const IrValue& value = values[index - 1];
        if (!reached[index - 1] || value.op == IrOp::Interpolate) {
            continue;
        }

        for (uint8 operand = 0; operand < value.operandCount; ++operand) {
            reached[value.operands[operand]] = true;
        }

        if (value.op != IrOp::Extern || value.operandCount != 1 ||
            table[static_cast<usize>(value.immediate[0])].name != StringView("TexCoord")) {
            continue;
        }

        const IrValue& slot = values[value.operands[0]];
        if (slot.op == IrOp::Constant) {
            count = math::Max(count, static_cast<uint32>(slot.immediate[0]) + 1);
        }
    }

    return Result<uint32>::Success(count);
}

Result<void> Translator::TranslateCustomizedUvs(const nodegraph::GraphNode& output) noexcept {
    // UE: 픽셀이 쓰는 UV 채널 수만큼 정점 단계로 컴파일하고, i < NumCustomizedUVs이고 연결이 있으면
    // 그 값, 아니면 정점 TexCoord(i) 그대로(HLSLMaterialTranslator.cpp:1684–1697,
    // Material.cpp:7254–7268).
    const MaterialNodeDefinition* definition = input_.catalog.Find(output.type);
    if (definition == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto pixelTexCoords = CountPixelTexCoords();
    if (!pixelTexCoords) {
        return Result<void>::Failure(pixelTexCoords.Error());
    }

    context_ = EvaluationContext::Vertex;
    LoweringContext context(*this, output, *definition);
    const uint32 limit = input_.traits.customizedUvCount;
    for (uint32 index = 0; index < sizeof(CustomizedUvPins) / sizeof(CustomizedUvPins[0]);
         ++index) {
        const StringView pin = CustomizedUvPins[index];
        auto connected = context.IsConnected(pin);
        if (!connected) {
            return Result<void>::Failure(connected.Error());
        }

        // 속성 집합 출력이면 개별 핀은 이미 V5다(TranslateOutputs — 경고는 하나).
        if (connected.Value() && index >= limit && !input_.traits.useMaterialAttributes) {
            if (auto reported = context.Warning(MaterialDiagnosticCode::InactiveOutput, pin,
                                                "Customized UV pin is beyond the material's "
                                                "customized UV count; it is ignored");
                !reported) {
                return reported;
            }
        }

        if (index >= pixelTexCoords.Value()) {
            continue;
        }

        IrValueId value = NoIrValue;
        if (input_.traits.useMaterialAttributes && index < limit) {
            // 속성 집합의 CustomizedUV 칸(없으면 TexCoord — UE CompileDefaultValue)이다.
            Array<MaterialAttributeEntry> entries(allocator_);
            if (auto read = AttributesFromOutput(context, entries); !read) {
                return read;
            }

            StringBuilder<> name(allocator_);
            name << "CustomizedUV" << index;
            if (auto status = name.Status(); !status) {
                return status;
            }

            const MaterialAttributeDefinition* definition = FindAttributeByName(name.View());
            if (definition == nullptr) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            auto attribute = context.AttributeValue(entries.View(), *definition);
            if (!attribute) {
                return Result<void>::Failure(attribute.Error());
            }

            auto coerced = context.Coerce(attribute.Value(), MaterialPinType::Float2, pin);
            if (!coerced) {
                return Result<void>::Failure(coerced.Error());
            }

            value = coerced.Value();
        } else if (connected.Value() && index < limit) {
            auto custom = context.Input(pin);
            if (!custom) {
                return Result<void>::Failure(custom.Error());
            }

            auto coerced = context.Coerce(custom.Value(), MaterialPinType::Float2, pin);
            if (!coerced) {
                return Result<void>::Failure(coerced.Error());
            }

            value = coerced.Value();
        } else {
            auto slot = builder_.UIntConstant(Span<const uint32>(&index, 1));
            if (!slot) {
                return Result<void>::Failure(slot.Error());
            }

            const IrValueId arguments[] = {slot.Value()};
            auto passthrough = context.ContextValue("TexCoord", arguments);
            if (!passthrough) {
                return Result<void>::Failure(passthrough.Error());
            }

            value = passthrough.Value();
        }

        if (value == NoIrValue) {
            continue;
        }

        if (auto added = results_.TryPushBack(IrResult{IrEntry::Vertex, pin, value}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> Translator::CheckInterpolantBudget() noexcept {
    uint32 texCoords = 0;
    for (const IrResult& result : results_) {
        texCoords +=
            result.entry == IrEntry::Vertex && result.slot != StringView("WorldPositionOffset")
                ? TexCoordScalars
                : 0u;
    }

    const uint32 custom = out_.module.InterpolantComponents();
    const uint32 used = texCoords + custom;
    out_.interpolants = used;
    // UE는 사용자 보간이 있을 때만 UV와 합쳐 상한을 본다.
    if (custom == 0 || used <= MaxInterpolantScalars) {
        return Result<void>::Success();
    }

    out_.module.Clear();
    StringBuilder<> message(allocator_);
    message << "Maximum number of custom vertex interpolators exceeded. (" << used << " / "
            << MaxInterpolantScalars << " scalar values) (TexCoord: " << texCoords
            << " scalars, Custom: " << custom << " scalars)";
    if (auto status = message.Status(); !status) {
        return status;
    }

    return Report(nodegraph::GraphDiagnosticSeverity::Error, MaterialDiagnosticCode::BudgetExceeded,
                  Guid{}, Name(), message.View());
}

namespace {

// 텍스처 핀 타입의 IR 텍스처 종류다(아니면 None).
IrTextureKind PendingTextureKind(MaterialPinType pin) noexcept {
    switch (pin) {
    case MaterialPinType::Texture2D:
        return IrTextureKind::Texture2D;
    case MaterialPinType::TextureCube:
        return IrTextureKind::TextureCube;
    case MaterialPinType::Texture2DArray:
        return IrTextureKind::Texture2DArray;
    case MaterialPinType::TextureCubeArray:
        return IrTextureKind::TextureCubeArray;
    case MaterialPinType::Texture3D:
        return IrTextureKind::Texture3D;
    case MaterialPinType::TextureExternal:
        return IrTextureKind::External;
    case MaterialPinType::SparseVolumeTexture:
        return IrTextureKind::SparseVolumeTexture;
    default:
        return IrTextureKind::None;
    }
}

} // namespace

Result<IrValueId> Translator::PendingOutput(const nodegraph::GraphNode& node, Name pin) noexcept {
    // 타입은 정의 출력 핀의 타입(수·Bool·텍스처)이고, Numeric·Any·모르는 노드는 Float4다.
    IrType type = IrFloat(MaxIrComponents);
    IrPendingKind kind = IrPendingKind::UnknownNode;
    uint8 prerequisite = 0;
    if (const MaterialNodeDefinition* definition = input_.catalog.Find(node.type)) {
        kind = IrPendingKind::PrerequisiteMissing;
        prerequisite = static_cast<uint8>(definition->prerequisite);
        for (const MaterialPinDefinition& definitionPin : definition->pins) {
            auto name = input_.names.TryFind(definitionPin.key);
            if (definitionPin.direction != nodegraph::PinDirection::Output || !name ||
                !(name.Value() == pin)) {
                continue;
            }

            // 수·Bool 핀은 그 타입, 텍스처 핀은 그 텍스처 종류다(받는 쪽 검사가 덧붙지 않게).
            IrType pinType;
            if (LoweringPinIrType(definitionPin.type, pinType)) {
                type = pinType;
            } else if (const IrTextureKind texture = PendingTextureKind(definitionPin.type);
                       texture != IrTextureKind::None) {
                type = IrTextureType(texture);
            } else if (definitionPin.type == MaterialPinType::Surface) {
                type = IrSurfaceType();
            } else if (definitionPin.type == MaterialPinType::ShadingModel) {
                type = IrUInt(1);
            }
        }
    }

    builder_.SetSite(IrSite{node.id, StringView()});
    auto value = builder_.Pending(type, kind, prerequisite, node.id);
    if (!value) {
        return value;
    }

    if (auto recorded = RecordOutput(node.id, pin, value.Value()); !recorded) {
        return Result<IrValueId>::Failure(recorded.Error());
    }

    return value;
}

Result<void> Translator::AddStaticAlternative(IrValueId chosen, IrValueId alternative) noexcept {
    if (alternative == NoIrValue || alternative == chosen) {
        return Result<void>::Success();
    }

    if (chosen == NoIrValue) {
        return staticRoots_.TryPushBack(alternative);
    }

    return staticAlternatives_.TryPushBack(StaticAlternative{chosen, alternative});
}

MaterialReachedNode Translator::ReachedLocation(Guid node) const noexcept {
    // 펼친 사본이면 그 원본 문서(함수·MaterialSample snapshot)의 노드다. 원본 노드를 담은 그래프를
    // 찾고, 없으면(그 안에서 평탄화한 하위 그래프 사본) 그 문서의 주 그래프다.
    if (const ExpandedOrigin* origin = origins_.Find(node)) {
        const MaterialGraphSnapshot* snapshot =
            origin->snapshot < snapshots_.Size() ? snapshots_[origin->snapshot] : nullptr;
        if (snapshot != nullptr && snapshot->document != nullptr) {
            const nodegraph::GraphDocument& document = *snapshot->document;
            for (const nodegraph::Graph& graph : document.graphs) {
                for (const nodegraph::GraphNode& candidate : graph.nodes) {
                    if (candidate.id == origin->original) {
                        return MaterialReachedNode{snapshot->asset, graph.id, origin->original};
                    }
                }
            }

            return MaterialReachedNode{snapshot->asset, document.mainGraph, origin->original};
        }
    }

    // 주 문서의 노드다(하위 그래프에서 옮긴 노드는 원래 그래프).
    const Guid* owner = collapsedOwners_.Find(node);
    return MaterialReachedNode{input_.asset, owner != nullptr ? *owner : graph_->id, node};
}

Result<void> Translator::CheckPending() noexcept {
    // 결과에서 닿는 Pending마다 진단한다. 조건 값(Bool 문맥 값)을 조건으로 한 Select의 가지로만
    // 닿으면 경고다(19.2.1절 — 그 가지를 고르는 조합의 거부는 쿠킹이 한다).
    SystemAllocator scratch;
    Array<uint8> reached(scratch);
    if (auto sized = reached.TryResize(builder_.Count()); !sized) {
        return sized;
    }

    for (uint8& item : reached) {
        item = 0;
    }

    struct Visit {
        IrValueId value;
        bool conditional;
    };

    // 닿은 표시 비트다(무조건·조건).
    constexpr uint8 ReachedPlain = 1;
    constexpr uint8 ReachedConditional = 2;
    Array<Visit> stack(scratch);
    for (const IrResult& result : results_) {
        if (auto pushed = stack.TryPushBack(Visit{result.value, false}); !pushed) {
            return pushed;
        }
    }

    // 도달 판정 모드의 static 선택 뿌리(고른 값이 빈 선택의 다른 쪽)는 조건부로 닿는다.
    for (const IrValueId root : staticRoots_) {
        if (auto pushed = stack.TryPushBack(Visit{root, true}); !pushed) {
            return pushed;
        }
    }

    while (!stack.IsEmpty()) {
        auto popped = stack.TryPopBack();
        if (!popped) {
            return Result<void>::Failure(popped.Error());
        }

        const Visit visit = popped.Value();
        const uint8 bit = visit.conditional ? ReachedConditional : ReachedPlain;
        if ((reached[visit.value] & bit) != 0 ||
            (visit.conditional && (reached[visit.value] & ReachedPlain) != 0)) {
            continue;
        }

        reached[visit.value] |= bit;
        // 도달 판정 모드: 이 값을 고른 static 선택의 고르지 않은 쪽도 조건부로 닿는다.
        for (const StaticAlternative& alternative : staticAlternatives_) {
            if (alternative.chosen != visit.value) {
                continue;
            }

            if (auto pushed = stack.TryPushBack(Visit{alternative.alternative, true}); !pushed) {
                return pushed;
            }
        }

        const IrValue& value = builder_.Value(visit.value);
        if (value.op == IrOp::Pending) {
            continue;
        }

        const bool conditionSelect = value.op == IrOp::Select &&
                                     builder_.Value(value.operands[0]).op == IrOp::Extern &&
                                     builder_.Value(value.operands[0]).type == IrBool(1);
        for (uint8 index = 0; index < value.operandCount; ++index) {
            const bool branch = conditionSelect && index > 0;
            if (auto pushed =
                    stack.TryPushBack(Visit{value.operands[index], visit.conditional || branch});
                !pushed) {
                return pushed;
            }
        }
    }

    // 값 번호 순으로 진단한다(결정적 순서).
    for (usize index = 0; index < builder_.Count(); ++index) {
        const IrValue& value = builder_.Value(static_cast<IrValueId>(index));
        if (value.op != IrOp::Pending || reached[index] == 0) {
            continue;
        }

        const bool plain = (reached[index] & ReachedPlain) != 0;
        const Guid node{value.immediate[2], value.immediate[3]};
        const auto severity = plain ? nodegraph::GraphDiagnosticSeverity::Error
                                    : nodegraph::GraphDiagnosticSeverity::Warning;
        if (value.immediate[0] == static_cast<uint64>(IrPendingKind::UnknownNode)) {
            if (input_.allStaticBranches) {
                if (auto pushed = out_.reachedUnknownNodes.TryPushBack(ReachedLocation(node));
                    !pushed) {
                    return pushed;
                }
            }

            // 펼치지 못해 남은 접힌 노드는 그 까닭을 이미 알렸다.
            if (IsReportedCollapsed(node)) {
                continue;
            }

            if (auto reported = Report(severity, MaterialDiagnosticCode::UnknownNode, node, Name(),
                                       "Node type is not registered");
                !reported) {
                return reported;
            }

            continue;
        }

        String message(scratch);
        const StringView prerequisite =
            MaterialPrerequisiteId(static_cast<MaterialPrerequisite>(value.immediate[1]));
        const StringView parts[] = {"Node is not translated until prerequisite ", prerequisite,
                                    " exists"};
        for (StringView part : parts) {
            if (auto appended = message.TryAppend(part); !appended) {
                return appended;
            }
        }

        if (auto reported = Report(severity, MaterialDiagnosticCode::PrerequisiteMissing, node,
                                   Name(), message.View());
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

Result<bool> Translator::PrepareGraph() noexcept {
    auto domain = input_.names.TryFind(MaterialDomainName);
    if (!domain || !(input_.document.domain == domain.Value())) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    for (const nodegraph::Graph& graph : input_.document.graphs) {
        if (graph.id == input_.document.mainGraph) {
            graph_ = &graph;
        }
    }

    if (graph_ == nullptr) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    // 하위 그래프(Graph.Collapsed)를 평탄하게 만든다(6.12절 개정 56 — 함수 펼치기 전).
    Array<nodegraph::FlattenedNodeOwner> owners(allocator_);
    Array<nodegraph::FlattenProblem> problems(allocator_);
    auto flattened = use_ == GraphUse::List
                         ? MergeCollapsedGraphs(input_.document, *graph_, input_.names, flattened_)
                         : nodegraph::FlattenCollapsedGraphs(input_.document, *graph_, input_.names,
                                                             flattened_, owners, problems);
    if (!flattened) {
        return Result<bool>::Failure(flattened.Error());
    }

    const bool isPreview = !(input_.previewNode == Guid{});
    if (!problems.IsEmpty()) {
        hasFlattenProblem_ = true;
        for (const nodegraph::FlattenProblem& problem : problems) {
            if (auto inserted = collapsedOwners_.InsertOrAssign(problem.node, problem.graph);
                !inserted) {
                return Result<bool>::Failure(inserted.Error());
            }

            if (!isPreview && problem.kind == nodegraph::FlattenProblemKind::Loop) {
                if (auto added = reportedLoops_.Add(Guid(problem.node)); !added) {
                    return Result<bool>::Failure(added.Error());
                }
            }
        }

        // 노드 미리보기는 그 문제가 고른 노드의 상류일 때만 진단한다(SelectPreviewNode). 그 밖의
        // 접힌 그래프 문제는 오류다 — 주 그래프 그대로 번역해 다른 진단도 모은다.
        if (!isPreview) {
            hasReportedMainProblem_ = true;
            if (auto reported = ReportFlattenProblems(problems.View()); !reported) {
                return Result<bool>::Failure(reported.Error());
            }
        }
    } else if (flattened.Value()) {
        graph_ = &flattened_;
        for (const nodegraph::FlattenedNodeOwner& owner : owners) {
            if (auto inserted = collapsedOwners_.InsertOrAssign(owner.node, owner.graph);
                !inserted) {
                return Result<bool>::Failure(inserted.Error());
            }
        }
    }

    if (isPreview) {
        auto selected = SelectPreviewNode(problems.View());
        if (!selected || !selected.Value()) {
            return selected;
        }
    }

    if (auto expanded = ExpandFunctions(); !expanded) {
        return Result<bool>::Failure(expanded.Error());
    }

    if (auto indexed = BuildIndex(); !indexed) {
        return Result<bool>::Failure(indexed.Error());
    }

    auto outputType = input_.names.TryFind(MaterialOutputNodeTypeName);
    const nodegraph::GraphNode* output = nullptr;
    if (outputType) {
        // MaterialSample 사본의 출력 노드는 이 머티리얼의 출력이 아니다(6.12절 MS2e2).
        for (const nodegraph::GraphNode& node : graph_->nodes) {
            if (node.type == outputType.Value() && !origins_.Contains(node.id)) {
                output = &node;
                break;
            }
        }
    }

    if (output == nullptr) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    outputNode_ = output;
    auto surfacePin = input_.names.TryFind("Surface");
    if (!surfacePin && surfacePin.Error() != ErrorCode::NotFound) {
        return Result<bool>::Failure(surfacePin.Error());
    }

    surfaceConnected_ = surfacePin && HasConnection(*output, surfacePin.Value());
    return Result<bool>::Success(true);
}

Result<void> Translator::Run() noexcept {
    out_.module.Clear();
    out_.diagnostics.items.Clear();
    out_.userSceneTextures.Clear();
    out_.physicalMaterialOutputs.Clear();
    out_.virtualTextureOutputMask = 0;
    out_.decalWrites = 0;
    out_.clearCoatBottomNormal = false;
    out_.irisNormal = false;
    out_.manipulatesTexCoords = false;
    out_.forwardScreenSpaceReflections = ForwardScreenSpaceReflectionUse::None;
    out_.composesTransmittance = false;
    out_.contactShadows = false;
    out_.cloudFogging = false;
    out_.translucencyLightingMode = TranslucencyLightingMode::SurfacePerPixelLighting;
    out_.dependencies.Clear();
    out_.expandedSites.Clear();
    out_.innerSites.Clear();
    out_.samplers = 0;
    out_.interpolants = 0;
    out_.previewComponents = 0;
    out_.previewRoot =
        input_.previewNode == Guid{} ? MaterialPreviewRoot::Color : input_.previewRoot;
    out_.succeeded = false;
    out_.consultedTarget = NoMaterialTargetFields;
    auto prepared = PrepareGraph();
    if (!prepared || !prepared.Value()) {
        return prepared ? Result<void>::Success() : Result<void>::Failure(prepared.Error());
    }

    if (auto checked = CheckParameterNames(); !checked) {
        return checked;
    }

    // 평가 문맥마다(정점 → 이전 정점 → 픽셀 — 6.9절) 의존 후위 순서로 번역한다(입력이 늘 먼저 —
    // 재귀 없음). 비활성 노드는 번역하지 않는다(받는 쪽이 통과 쌍을 따른다). 이전 정점 문맥은 정점
    // 문맥이 WPO 결과를 냈을 때만 번역한다(UE HLSLMaterialTranslator.cpp:1663–1667).
    const EvaluationContext contexts[] = {
        EvaluationContext::Vertex, EvaluationContext::VertexPrevious, EvaluationContext::Pixel};
    for (EvaluationContext context : contexts) {
        if (context == EvaluationContext::VertexPrevious) {
            bool hasOffset = false;
            for (const IrResult& result : results_) {
                hasOffset = hasOffset || result.entry == IrEntry::Vertex;
            }

            if (!hasOffset) {
                continue;
            }
        }

        context_ = context;
        modelsKnown_ = false;
        if (auto lowered = LowerOutputRoots(*outputNode_, RootPhase::Context); !lowered) {
            return lowered;
        }

        if (auto translated = TranslateOutputs(*outputNode_); !translated) {
            return translated;
        }
    }

    if (auto custom = TranslateCustomOutputs(); !custom) {
        return custom;
    }

    if (auto customized = TranslateCustomizedUvs(*outputNode_); !customized) {
        return customized;
    }

    if (auto checked = CheckContextValues(); !checked) {
        return checked;
    }

    if (auto pending = CheckPending(); !pending) {
        return pending;
    }

    if (auto cycle = CheckNormalCycle(); !cycle) {
        return cycle;
    }

    if (auto deferred = CheckDeferred(); !deferred) {
        return deferred;
    }

    if (failed_) {
        return Result<void>::Success();
    }

    if (auto built = BuildIrModule(builder_, results_.View(), out_.module); !built) {
        return built;
    }

    if (auto reported = ReportWholeResidentTextures(); !reported) {
        return reported;
    }

    if (auto collected = CollectExpandedSites(); !collected) {
        return collected;
    }

    out_.shadingModels = shadingModels_;
    out_.module.SetShadingModels(shadingModels_);
    out_.module.SetDecalWrites(out_.decalWrites);
    out_.module.SetLayeredSurface(layered_);
    // ClearCoat 아래 법선 설정이다(Renderer 32.4절 RS9a2 — UE CLEAR_COAT_BOTTOM_NORMAL은 모든
    // 셰이더 키에 들어가지만, Rocks는 ClearCoat를 내는 번역만 설정을 읽어 다른 머티리얼이 갈리지
    // 않는다). 엔진 셰이더 기본은 0이다(Shading/ClearCoatBottomNormal.rsh).
    if (((shadingModels_ | out_.surfaceLayout.layeredShadingModels) &
         (1u << static_cast<uint32>(ShadingModel::ClearCoat))) != 0) {
        out_.clearCoatBottomNormal =
            Target(MaterialTargetField::ClearCoatBottomNormal).clearCoatBottomNormal;
        if (auto added = defines_.TryPushBack(
                IrDefine{"CLEAR_COAT_BOTTOM_NORMAL", out_.clearCoatBottomNormal ? 1u : 0u});
            !added) {
            return added;
        }
    }

    // Eye 홍채 법선 설정이다(Renderer 32.10.4절 RS9b5b — ClearCoat와 같은 규칙: Eye를 내는 번역만
    // 읽는다). 엔진 셰이더 기본은 0이다(Shading/IrisNormal.rsh).
    if ((shadingModels_ & (1u << static_cast<uint32>(ShadingModel::Eye))) != 0) {
        out_.irisNormal = Target(MaterialTargetField::IrisNormal).irisNormal;
        if (auto added = defines_.TryPushBack(IrDefine{"IRIS_NORMAL", out_.irisNormal ? 1u : 0u});
            !added) {
            return added;
        }
    }

    // Forward+ screen-space 반사 설정이다(Renderer 34.2절 RS10d — UE MOBILE_USE_SSR =
    // MOBILE_SSR_ENABLED ∧ !MATERIAL_FULLY_ROUGH ∧ 불투명, MobileLightingCommon.ush:18–31). Surface
    // 불투명·masked이고 fully rough가 아니며 Unlit 밖 모델을 내는 번역만 읽는다(다른 머티리얼은
    // 설정으로 갈리지 않는다). 엔진 셰이더 기본은 0이다.
    {
        const MaterialTraitsDesc& traits = input_.traits;
        const uint32 litModels = shadingModels_ & ~(1u << static_cast<uint32>(ShadingModel::Unlit));
        if (traits.domain == MaterialDomain::Surface && !IsTranslucent(traits.blendMode) &&
            !traits.fullyRough && litModels != 0) {
            const bool enabled = Target(MaterialTargetField::ForwardScreenSpaceReflections)
                                     .forwardScreenSpaceReflections;
            out_.forwardScreenSpaceReflections = enabled ? ForwardScreenSpaceReflectionUse::On
                                                         : ForwardScreenSpaceReflectionUse::Off;
            if (auto added = defines_.TryPushBack(
                    IrDefine{"FORWARD_SCREEN_SPACE_REFLECTIONS", enabled ? 1u : 0u});
                !added) {
                return added;
            }
        }
    }

    // 표면 뒤의 빛을 색으로 통과시키는 합성이다(LayeredSurface 10.3절). 쓰는 반투명만 정의한다(엔진
    // 셰이더 기본 0).
    if (out_.composesTransmittance) {
        if (auto added = defines_.TryPushBack(IrDefine{"MATERIAL_COMPOSES_TRANSMITTANCE", 1u});
            !added) {
            return added;
        }
    }

    // dual-source 블렌드 형식 사실이다(Renderer 32.12절 RS9d2 — UE
    // DUAL_SOURCE_COLOR_BLENDING_ENABLED = IsDualBlendingEnabled: (ThinTranslucent ∨ 색 투과
    // 블렌드) ∧ 형식 지원). 그 둘만 읽는다.
    const bool thinTranslucent =
        (shadingModels_ & (1u << static_cast<uint32>(ShadingModel::ThinTranslucent))) != 0;
    const bool coloredTransmittance =
        out_.composesTransmittance &&
        input_.traits.blendMode == BlendMode::TranslucentColoredTransmittance;
    if (thinTranslucent || coloredTransmittance) {
        const bool dual = Target(MaterialTargetField::DualSourceBlending).dualSourceBlending;
        if (auto added = defines_.TryPushBack(
                IrDefine{"DUAL_SOURCE_COLOR_BLENDING_ENABLED", dual ? 1u : 0u});
            !added) {
            return added;
        }
    }

    // 반투명 contact shadow다(Renderer 34.2절 RS10f — UE MATERIAL_CONTACT_SHADOWS =
    // bContactShadows ∧ IsTranslucentBlendMode, MaterialShared.cpp:2886). 켠 반투명만 정의한다(엔진
    // 셰이더 기본 0 — 다른 머티리얼 원문·쿠킹 키는 그대로).
    if (input_.traits.contactShadows && IsTranslucent(input_.traits.blendMode)) {
        out_.contactShadows = true;
        if (auto added = defines_.TryPushBack(IrDefine{"MATERIAL_CONTACT_SHADOWS", 1u}); !added) {
            return added;
        }
    }

    // 반투명 위 구름이다(Renderer 44.5f절 VC6h2 — UE MATERIAL_ENABLE_TRANSLUCENCY_CLOUD_FOGGING =
    // bApplyCloudFogging, MaterialIRToHLSLTranslator.cpp:2607). 반투명 pass만 읽으므로 켠 반투명만
    // 정의한다(엔진 셰이더 기본 0 — 다른 머티리얼 원문·쿠킹 키는 그대로).
    if (input_.traits.applyCloudFogging && IsTranslucent(input_.traits.blendMode)) {
        out_.cloudFogging = true;
        if (auto added = defines_.TryPushBack(IrDefine{"MATERIAL_CLOUD_FOGGING", 1u}); !added) {
            return added;
        }
    }

    // 물체별 반투명 그림자 깊이의 밀도 배율·시작 offset(Renderer 52.12절 TLV6c2 — UE
    // GetTranslucentShadowDensityScale·GetTranslucentShadowStartOffset)과 self-shadow 값(TLV6c3 —
    // UE GetMaterialTranslucentSelfShadowDensityScale·…SecondDensityScale·…SecondOpacity·
    // GetMaterialTranslucentBackscatteringExponent·
    // GetMaterialTranslucentMultipleScatteringExtinction)이다. 반투명 blend 번역만 float bit 값으로
    // 낸다(조명 모델과 무관 — 깊이 pass는 opacity만, self-shadow는 볼륨 조명 갈래만 읽는다).
    if (IsTranslucent(input_.traits.blendMode)) {
        const auto& translucency = input_.traits.translucency;
        const float values[] = {translucency.shadowDensityScale,
                                translucency.shadowStartOffset,
                                translucency.selfShadowDensityScale,
                                translucency.selfShadowSecondDensityScale,
                                translucency.selfShadowSecondOpacity,
                                translucency.backscatteringExponent,
                                translucency.multipleScatteringExtinction.r,
                                translucency.multipleScatteringExtinction.g,
                                translucency.multipleScatteringExtinction.b};
        const char* names[] = {"MATERIAL_TRANSLUCENT_SHADOW_DENSITY_SCALE_BITS",
                               "MATERIAL_TRANSLUCENT_SHADOW_START_OFFSET_BITS",
                               "MATERIAL_TRANSLUCENT_SELF_SHADOW_DENSITY_SCALE_BITS",
                               "MATERIAL_TRANSLUCENT_SELF_SHADOW_SECOND_DENSITY_SCALE_BITS",
                               "MATERIAL_TRANSLUCENT_SELF_SHADOW_SECOND_OPACITY_BITS",
                               "MATERIAL_TRANSLUCENT_BACKSCATTERING_EXPONENT_BITS",
                               "MATERIAL_TRANSLUCENT_MULTIPLE_SCATTERING_EXTINCTION_R_BITS",
                               "MATERIAL_TRANSLUCENT_MULTIPLE_SCATTERING_EXTINCTION_G_BITS",
                               "MATERIAL_TRANSLUCENT_MULTIPLE_SCATTERING_EXTINCTION_B_BITS"};
        static_assert(sizeof(values) / sizeof(values[0]) == sizeof(names) / sizeof(names[0]));
        for (usize index = 0; index < sizeof(values) / sizeof(values[0]); ++index) {
            uint32 bits = 0;
            platform::MemoryCopy(&bits, &values[index], sizeof(bits));
            if (auto added = defines_.TryPushBack(IrDefine{names[index], bits}); !added) {
                return added;
            }
        }
    }

    // 반투명 조명 방식이다(Renderer 52.12절 TLV6a — UE TRANSLUCENCY_LIGHTING_* 정의,
    // MaterialShared.cpp:2923–2938). 반투명 blend ∧ Unlit 밖 모델을 내는 번역만 값(0–5)을 내고
    // 반투명 pass 원문이 UE 이름의 Bool 정의를 만든다. Directional·Surface는 방향 세기(UE
    // GetMaterialTranslucencyDirectionalLightingIntensity)를 float bit 값으로 낸다(정의는 uint —
    // 셰이더가 asfloat로 읽는다).
    {
        const MaterialTraitsDesc& traits = input_.traits;
        const uint32 litModels = shadingModels_ & ~(1u << static_cast<uint32>(ShadingModel::Unlit));
        if (IsTranslucent(traits.blendMode) && litModels != 0) {
            const TranslucencyLightingMode mode = traits.translucency.lightingMode;
            out_.translucencyLightingMode = mode;
            if (auto added = defines_.TryPushBack(
                    IrDefine{"TRANSLUCENCY_LIGHTING_MODE", static_cast<uint32>(mode)});
                !added) {
                return added;
            }

            if (mode == TranslucencyLightingMode::VolumetricDirectional ||
                mode == TranslucencyLightingMode::VolumetricPerVertexDirectional ||
                mode == TranslucencyLightingMode::Surface) {
                uint32 bits = 0;
                const float intensity = traits.translucency.directionalLightingIntensity;
                platform::MemoryCopy(&bits, &intensity, sizeof(bits));
                if (auto added = defines_.TryPushBack(IrDefine{
                        "MATERIAL_TRANSLUCENCY_DIRECTIONAL_LIGHTING_INTENSITY_BITS", bits});
                    !added) {
                    return added;
                }
            }
        }
    }

    if (auto defined = out_.module.AddDefines(defines_.View()); !defined) {
        return defined;
    }

    if (auto recorded = RecordCustomOutputs(); !recorded) {
        return recorded;
    }

    // 규칙은 Surface 영역 고전 모델의 것이다(decal 등 다른 영역은 shading model과 무관하다 — UE도
    // decal은 DefaultLit 고정). Substrate thin slab(traits thinSurface — UE SSM_ThinTranslucent)은
    // 고전 ThinTranslucent 규칙 밖이다.
    const bool surfaceDomain = input_.traits.domain == MaterialDomain::Surface;
    if (surfaceDomain && thinTranslucent && !input_.traits.thinSurface) {
        if (auto checked = CheckThinTranslucentRules(); !checked) {
            return checked;
        }
    }

    if (surfaceDomain &&
        (shadingModels_ & (1u << static_cast<uint32>(ShadingModel::SingleLayerWater))) != 0) {
        if (auto checked = CheckSingleLayerWaterRules(); !checked) {
            return checked;
        }
    }

    if (surfaceDomain && input_.traits.blendMode == BlendMode::AlphaHoldout) {
        if (auto checked = CheckAlphaHoldoutRules(); !checked) {
            return checked;
        }
    }

    if (auto checked = CheckMaterialSettings(); !checked) {
        return checked;
    }

    if (auto budget = CheckInterpolantBudget(); !budget) {
        return budget;
    }

    if (auto checked = CheckPreviewShown(); !checked) {
        return checked;
    }

    if (failed_) {
        return Result<void>::Success();
    }

    out_.samplers = samplerCount_;
    out_.succeeded = true;
    return Result<void>::Success();
}

Result<void> Translator::CheckSingleLayerWaterRules() noexcept {
    // UE MaterialShared.cpp:6433–6448의 오류 가운데 둘이다(Renderer 32.13절 RS9d3a). 출력 노드
    // 규칙은 ThinTranslucent와 같은 이유로 두지 않는다(Rocks preset이 물 핀을 가진다).
    const MaterialTraitsDesc& traits = input_.traits;
    const auto fail = [this](const char* message) noexcept {
        return Report(nodegraph::GraphDiagnosticSeverity::Error,
                      MaterialDiagnosticCode::ShadingModelRule, outputNode_->id, Name(), message);
    };
    if (traits.blendMode != BlendMode::Opaque && traits.blendMode != BlendMode::Masked) {
        if (auto reported = fail("SingleLayerWater materials must be opaque or masked");
            !reported) {
            return reported;
        }
    }

    if (shadingModels_ != (1u << static_cast<uint32>(ShadingModel::SingleLayerWater))) {
        if (auto reported = fail("SingleLayerWater materials cannot be combined with other shading "
                                 "models");
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

Result<void> Translator::CheckAlphaHoldoutRules() noexcept {
    // UE MaterialShared.cpp:6378–6396의 오류 둘이다(Renderer 46.7절 HO4 — 후처리 영역은 Rocks에서
    // 블렌드 모드를 쓰지 않아 Surface만 본다). 출력 노드 위치에 낸다.
    const MaterialTraitsDesc& traits = input_.traits;
    const auto fail = [this](const char* message) noexcept {
        return Report(nodegraph::GraphDiagnosticSeverity::Error,
                      MaterialDiagnosticCode::ShadingModelRule, outputNode_->id, Name(), message);
    };
    if (shadingModels_ != (1u << static_cast<uint32>(ShadingModel::Unlit))) {
        if (auto reported = fail("Alpha Holdout blend mode must use unlit shading model");
            !reported) {
            return reported;
        }
    }

    // 장면 색 alpha를 BeforeDOF에서 써야 뒤의 반투명이 그 alpha를 받는다(UE 주석).
    if (traits.translucency.pass != TranslucencyPass::BeforeDepthOfField) {
        if (auto reported = fail("Alpha Holdout blend mode must use the Before DOF translucency "
                                 "pass");
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

Result<void> Translator::CheckThinTranslucentRules() noexcept {
    // UE MaterialShared.cpp:6451–6475의 오류 가운데 넷이다(Renderer 32.12절 RS9d2). 출력 노드
    // 위치에 낸다.
    const MaterialTraitsDesc& traits = input_.traits;
    const auto fail = [this](const char* message) noexcept {
        return Report(nodegraph::GraphDiagnosticSeverity::Error,
                      MaterialDiagnosticCode::ShadingModelRule, outputNode_->id, Name(), message);
    };
    if (traits.blendMode == BlendMode::Opaque || traits.blendMode == BlendMode::Masked) {
        if (auto reported = fail("ThinTranslucent materials must be translucent"); !reported) {
            return reported;
        }
    }

    if (traits.translucency.lightingMode != TranslucencyLightingMode::SurfacePerPixelLighting) {
        if (auto reported = fail("ThinTranslucent materials must use Surface ForwardShading "
                                 "translucency lighting");
            !reported) {
            return reported;
        }
    }

    if (shadingModels_ != (1u << static_cast<uint32>(ShadingModel::ThinTranslucent))) {
        if (auto reported = fail("ThinTranslucent materials cannot be combined with other shading "
                                 "models");
            !reported) {
            return reported;
        }
    }

    // UE의 "ThinTranslucentMaterial 출력 노드 필요"는 두지 않는다: Rocks 고전 preset이
    // 투과색·coverage 핀을 가지고(UE CompileCommon 기본 0.5·1) 출력 노드가 없으면 그 값으로 출력을
    // 채운다 (SurfaceCustomOutputs).
    if (traits.translucency.pass == TranslucencyPass::AfterMotionBlur) {
        if (auto reported = fail("ThinTranslucent materials are not supported in the After Motion "
                                 "Blur translucency pass");
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

namespace {

MaterialDiagnosticCode CodeOf(nodegraph::FlattenProblemKind kind) noexcept {
    switch (kind) {
    case nodegraph::FlattenProblemKind::TooDeep:
        return MaterialDiagnosticCode::GraphTooDeep;
    case nodegraph::FlattenProblemKind::Loop:
        return MaterialDiagnosticCode::Cycle;
    case nodegraph::FlattenProblemKind::Disabled:
    case nodegraph::FlattenProblemKind::MultipleEdges:
    case nodegraph::FlattenProblemKind::None:
        break;
    }

    return MaterialDiagnosticCode::InvalidProperty;
}

} // namespace

Result<void> Translator::ReportSnapshotProblems(Guid call, uint32 snapshot) noexcept {
    const MaterialGraphSnapshot& source = *snapshots_[snapshot];
    for (SnapshotProblem& item : snapshotProblems_) {
        if (item.document != source.document) {
            continue;
        }

        item.isReported = true;

        const nodegraph::FlattenProblem& problem = item.problem;
        if (problem.kind == nodegraph::FlattenProblemKind::Loop) {
            const Guid parts[] = {call, problem.node};
            if (auto added = reportedLoops_.Add(DeriveExpandedGuid(parts)); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        SystemAllocator scratch;
        String text(scratch);
        Guid outer = call;
        if (auto moved = DescribeOrigin(call, snapshot, outer, text); !moved) {
            return Result<void>::Failure(moved.Error());
        }

        if (auto built = text.TryAppend(nodegraph::FlattenProblemMessage(problem.kind)); !built) {
            return built;
        }

        if (auto reported =
                ReportAt(nodegraph::GraphDiagnosticSeverity::Error, CodeOf(problem.kind), outer,
                         Name(), text.View(), MaterialInnerSite{GraphOwner(source), problem.node});
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

void Translator::NoteProblemCall(Guid call) noexcept {
    for (SnapshotProblem& item : snapshotProblems_) {
        if (item.call == Guid{}) {
            item.call = call;
        }
    }
}

Result<void> Translator::ReportUnexpandedProblems() noexcept {
    for (const SnapshotProblem& item : snapshotProblems_) {
        for (usize at = 0; !item.isReported && at < snapshots_.Size(); ++at) {
            if (snapshots_[at]->document != item.document) {
                continue;
            }

            if (auto reported = ReportSnapshotProblems(item.call, static_cast<uint32>(at));
                !reported) {
                return reported;
            }
        }
    }

    return Result<void>::Success();
}

bool Translator::IsReportedCollapsed(Guid node) const noexcept {
    const nodegraph::GraphNode* found = FindNode(node);
    const auto collapsed = input_.names.TryFind(nodegraph::CollapsedNodeTypeName);
    if (found == nullptr || !collapsed || !(found->type == collapsed.Value())) {
        return false;
    }

    const ExpandedOrigin* origin = origins_.Find(node);
    if (origin == nullptr) {
        return hasReportedMainProblem_;
    }

    for (const SnapshotProblem& item : snapshotProblems_) {
        if (item.isReported && item.document == snapshots_[origin->snapshot]->document) {
            return true;
        }
    }

    return false;
}

Result<void>
Translator::ReportFlattenProblems(Span<const nodegraph::FlattenProblem> problems) noexcept {
    for (const nodegraph::FlattenProblem& problem : problems) {
        if (auto reported =
                Report(nodegraph::GraphDiagnosticSeverity::Error, CodeOf(problem.kind),
                       problem.node, Name(), nodegraph::FlattenProblemMessage(problem.kind));
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::material::detail

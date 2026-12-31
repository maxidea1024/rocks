#include <Core/Algorithms.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialCompiler/MaterialLoweringContext.h>
#include <MaterialCompiler/MaterialLoweringTable.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <MaterialSchema/MaterialAssetReferencePath.h>
#include <MaterialSchema/MaterialPrerequisite.h>
#include <MaterialSchema/MaterialSchemaModule.h>
#include <MaterialSchema/MaterialVirtualTextureOutput.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <RenderData/MaterialEnums.h>

#include "LoweringContext.h"
#include "Translator.h"

// custom 출력 번역이다(Docs/Design/MaterialSystem 6.11절 MS2d3). 출력 노드 번역 뒤에 custom 출력
// 노드마다 그 입력을 빈도의 문맥에서 번역하고, 노드가 없는 종류는 뿌리 표면이 준다.
// 모듈이 등록한 종류(Docs/Design/Terrain 14.6.1절)는 노드만 준다.
namespace rocks::material::detail {

namespace {

constexpr StringView CustomOutputVirtualTexture = "VirtualTextureOutput";
constexpr StringView CustomOutputNeuralInput = "NeuralInput";
// UE ENeuralIndexType::NIT_TextureIndex의 batch 번호(−1)와 BufferIndex(0)다.
constexpr float CustomOutputTextureBatch = -1.0f;
constexpr int64 CustomOutputTextureIndexType = 0;
// RVT 출력 노드의 입력 순서로 늘어놓은 비트다. Opacity는 비트가 없다.
constexpr uint8 CustomOutputVirtualTextureBits[] = {
    VirtualTextureOutputBit(MaterialVirtualTextureOutput::BaseColor),
    VirtualTextureOutputBit(MaterialVirtualTextureOutput::Specular),
    VirtualTextureOutputBit(MaterialVirtualTextureOutput::Roughness),
    VirtualTextureOutputBit(MaterialVirtualTextureOutput::Normal),
    VirtualTextureOutputBit(MaterialVirtualTextureOutput::WorldHeight),
    0,
    VirtualTextureOutputBit(MaterialVirtualTextureOutput::Mask),
    VirtualTextureOutputBit(MaterialVirtualTextureOutput::Displacement),
    VirtualTextureOutputBit(MaterialVirtualTextureOutput::Mask4)};

// kind의 결과 진입점이다.
IrEntry CustomOutputEntry(const MaterialCustomOutputKind& kind,
                          EvaluationContext context) noexcept {
    if (kind.frequency == MaterialCustomOutputFrequency::Pixel) {
        return IrEntry::CustomOutput;
    }

    return context == EvaluationContext::VertexPrevious ? IrEntry::CustomOutputVertexPrevious
                                                        : IrEntry::CustomOutputVertex;
}

bool IsCustomOutputEntry(IrEntry entry) noexcept {
    return entry == IrEntry::CustomOutput || entry == IrEntry::CustomOutputVertex ||
           entry == IrEntry::CustomOutputVertexPrevious;
}

// slot이 "<name><번호>"이고 번호가 count보다 작은가다. 이름은 숫자로 끝나지 않는다(등록 검사).
bool IsCustomOutputSlot(StringView slot, StringView name, uint32 count) noexcept {
    constexpr uint64 DecimalBase = 10;
    if (slot.ByteCount() <= name.ByteCount() || StringView(slot.Data(), name.ByteCount()) != name) {
        return false;
    }

    uint64 index = 0;
    for (usize at = name.ByteCount(); at < slot.ByteCount(); ++at) {
        const char digit = slot.Data()[at];
        if (digit < '0' || digit > '9') {
            return false;
        }

        index = index * DecimalBase + static_cast<uint64>(digit - '0');
        if (index >= count) {
            return false;
        }
    }

    return true;
}

// 등록한 종류 type의 속성 검사 함수다(없으면 null).
MaterialLoweringFn FindOutputCheck(const MaterialLoweringTable* table, StringView type) noexcept {
    if (table == nullptr) {
        return nullptr;
    }

    for (const MaterialOutputCheck& check : table->outputChecks) {
        if (EqualsIgnoringAsciiCase(check.type, type)) {
            return check.fn;
        }
    }

    return nullptr;
}

// UE NeuralNetworkInput 출력 0(MaterialExpressions.cpp:22466–22485)이다.
Result<IrValueId> NeuralCoordinates(LoweringContext& context, bool connected) noexcept {
    int64 type = CustomOutputTextureIndexType;
    auto read = context.ReadInteger("neuralIndexType", type, type);
    if (!read || !read.Value()) {
        return read ? Result<IrValueId>::Success(NoIrValue)
                    : Result<IrValueId>::Failure(read.Error());
    }

    const bool texture = type == CustomOutputTextureIndexType;
    if (connected) {
        auto input = context.Input("Coordinates");
        if (!input || input.Value() == NoIrValue) {
            return input;
        }

        auto coordinates = context.CoerceToWidth(input.Value(), 4, "Coordinates");
        if (!coordinates || coordinates.Value() == NoIrValue || !texture) {
            return coordinates;
        }

        // TextureIndex는 batch를 −1로 바꾼다(AppendVector(−1, yzw)).
        const uint8 tail[] = {1, 2, 3};
        auto rest = context.Swizzle(coordinates.Value(), tail);
        auto batch = context.FloatScalar(CustomOutputTextureBatch);
        if (!rest || !batch) {
            return !rest ? Move(rest) : Move(batch);
        }

        return context.Append(batch.Value(), rest.Value());
    }

    // (batch, 0, ViewportUv)다.
    const float head[] = {texture ? CustomOutputTextureBatch : 0.0f, 0.0f};
    auto prefix = context.FloatConstant(head, StringView());
    auto viewport = context.ContextValue("ViewportUv");
    if (!prefix || !viewport) {
        return !prefix ? Move(prefix) : Move(viewport);
    }

    return context.Append(prefix.Value(), viewport.Value());
}

} // namespace

Result<void> Translator::PrepareCustomOutputs() noexcept {
    customOutputs_.Clear();
    slotTexts_.Clear();
    for (const MaterialCustomOutputKind& kind : BuiltinMaterialCustomOutputs()) {
        CustomOutputState state;
        state.kind = &kind;
        if (auto added = customOutputs_.TryPushBack(state); !added) {
            return added;
        }
    }

    const usize builtinCount = customOutputs_.Size();
    if (input_.nodes != nullptr) {
        for (const MaterialNodeGroup& group : input_.nodes->RegisteredGroups()) {
            for (const MaterialCustomOutputKind& kind : group.customOutputs) {
                CustomOutputState state;
                state.kind = &kind;
                state.check = FindOutputCheck(group.lowerings, kind.type);
                state.registered = true;
                if (auto added = customOutputs_.TryPushBack(state); !added) {
                    return added;
                }
            }
        }
    }

    // 모듈을 올린 순서가 생성 원문에 나타나지 않게 한다.
    algo::Sort(customOutputs_.View().Mid(builtinCount),
               [](const CustomOutputState& left, const CustomOutputState& right) noexcept {
                   return CompareIgnoringAsciiCase(left.kind->type, right.kind->type) < 0;
               });
    for (CustomOutputState& state : customOutputs_) {
        auto type = input_.names.TryFind(state.kind->type);
        if (!type && type.Error() != ErrorCode::NotFound) {
            return Result<void>::Failure(type.Error());
        }

        // 문서에 없는 종류 이름은 pool에도 없다.
        state.type = type ? type.Value() : Name();
        state.count = static_cast<uint32>(state.kind->inputs.Size());
    }

    return Result<void>::Success();
}

Result<StringView> Translator::CustomOutputSlot(const CustomOutputState& state,
                                                usize index) noexcept {
    SystemAllocator scratch;
    StringBuilder<> slot(scratch);
    slot << state.kind->name << static_cast<uint32>(index);
    if (auto status = slot.Status(); !status) {
        return Result<StringView>::Failure(status.Error());
    }

    return slotTexts_.Store(slot.View());
}

Result<void> Translator::AddCustomOutput(const CustomOutputState& state, usize index,
                                         IrValueId value, Guid node) noexcept {
    builder_.SetSite(IrSite{node, StringView()});
    // 결과는 float4다(짧으면 0을 붙인다 — 7.3절).
    const uint8 width = builder_.Value(value).type.components;
    if (width < MaxMaterialCustomOutputWidth) {
        const float zeros[MaxMaterialCustomOutputWidth] = {};
        auto padding =
            builder_.FloatConstant(Span<const float>(zeros, MaxMaterialCustomOutputWidth - width));
        if (!padding) {
            return Result<void>::Failure(padding.Error());
        }

        auto padded = builder_.Append(value, padding.Value());
        if (!padded) {
            return Result<void>::Failure(padded.Error());
        }

        value = padded.Value();
    }

    auto slot = CustomOutputSlot(state, index);
    if (!slot) {
        return Result<void>::Failure(slot.Error());
    }

    return results_.TryPushBack(
        IrResult{CustomOutputEntry(*state.kind, context_), slot.Value(), value});
}

Result<void> Translator::RecordCustomOutputs() noexcept {
    SystemAllocator scratch;
    Array<IrCustomOutput> used(scratch);
    for (const CustomOutputState& state : customOutputs_) {
        bool any = false;
        for (const IrResult& result : out_.module.Results()) {
            any = any || (IsCustomOutputEntry(result.entry) &&
                          IsCustomOutputSlot(result.slot, state.kind->name, state.count));
        }

        if (!any) {
            continue;
        }

        if (auto added = used.TryPushBack(IrCustomOutput{state.kind->name, state.kind->defineName,
                                                         state.kind->frequency, state.count,
                                                         state.registered});
            !added) {
            return added;
        }
    }

    return out_.module.SetCustomOutputs(used.View());
}

Result<void> Translator::ReportMissingOutput(Guid node,
                                             MaterialPrerequisite prerequisite) noexcept {
    SystemAllocator scratch;
    String message(scratch);
    const StringView parts[] = {"Node is not translated until prerequisite ",
                                MaterialPrerequisiteId(prerequisite), " exists"};
    for (StringView part : parts) {
        if (auto appended = message.TryAppend(part); !appended) {
            return appended;
        }
    }

    return Report(nodegraph::GraphDiagnosticSeverity::Error,
                  MaterialDiagnosticCode::PrerequisiteMissing, node, Name(), message.View());
}

bool Translator::NamesRegisteredOutput(StringView name) const noexcept {
    for (const CustomOutputState& candidate : customOutputs_) {
        if (candidate.registered && EqualsIgnoringAsciiCase(candidate.kind->name, name)) {
            return true;
        }
    }

    return false;
}

Result<void> Translator::WarnUnknownEndNode(const nodegraph::GraphNode& node) noexcept {
    if (input_.catalog.Find(node.type) != nullptr) {
        return Result<void>::Success();
    }

    for (const nodegraph::GraphEdge& edge : graph_->edges) {
        if (edge.fromNode == node.id) {
            return Result<void>::Success();
        }
    }

    auto type = input_.names.Acquire(node.type);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (type.Value().View().StartsWith(nodegraph::CommonNodeTypePrefix)) {
        return Result<void>::Success();
    }

    SystemAllocator scratch;
    StringBuilder<> message(scratch);
    message << "Node type '" << type.Value().View()
            << "' is not registered and nothing reads the node. If it is an output node, its "
               "output is missing from the material; load the module that registers it";
    if (auto status = message.Status(); !status) {
        return status;
    }

    return Report(nodegraph::GraphDiagnosticSeverity::Warning, MaterialDiagnosticCode::UnknownNode,
                  node.id, Name(), message.View());
}

Result<void> Translator::TranslateDynamicOutputs(LoweringContext& context,
                                                 CustomOutputState& state) noexcept {
    const MaterialCustomOutputKind& kind = *state.kind;
    auto pins = context.DynamicPins();
    if (!pins) {
        return Result<void>::Failure(pins.Error());
    }

    state.count = 0;
    for (const nodegraph::PinDescriptor& pin : pins.Value()) {
        if (pin.direction != nodegraph::PinDirection::Input) {
            continue;
        }

        // 결과가 없는 핀도 번호를 차지한다.
        const usize index = state.count++;
        IrValueId value = NoIrValue;
        if (context.HasConnection(pin.key)) {
            // 연결이 있는데 값이 없으면 위쪽이 이미 진단했다.
            auto read = context.RawInput(pin.key);
            if (!read) {
                return Result<void>::Failure(read.Error());
            }

            if (read.Value() != NoIrValue) {
                auto key = context.Names().Acquire(pin.key);
                if (!key) {
                    return Result<void>::Failure(key.Error());
                }

                auto coerced =
                    context.CoerceToWidth(read.Value(), kind.dynamicWidth, key.Value().View());
                if (!coerced) {
                    return Result<void>::Failure(coerced.Error());
                }

                value = coerced.Value();
            }
        } else if (kind.dynamicMissing == MaterialCustomOutputMissing::Zero) {
            const float zeros[MaxMaterialCustomOutputWidth] = {};
            auto constant =
                context.FloatConstant(Span<const float>(zeros, kind.dynamicWidth), StringView());
            if (!constant) {
                return Result<void>::Failure(constant.Error());
            }

            value = constant.Value();
        } else if (kind.dynamicMissing == MaterialCustomOutputMissing::Error) {
            if (auto reported = context.ReportAt(nodegraph::GraphDiagnosticSeverity::Error,
                                                 MaterialDiagnosticCode::MissingInput, pin.key,
                                                 "Input missing");
                !reported) {
                return reported;
            }
        }

        if (value == NoIrValue) {
            continue;
        }

        if (auto added = AddCustomOutput(state, index, value, context.Node().id); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> Translator::GatherPhysicalMaterials(LoweringContext& context,
                                                 const CustomOutputState& state) noexcept {
    out_.physicalMaterialOutputs.Clear();
    const MaterialNodeDefinition& definition = context.Definition();
    const MaterialAssetReferenceField* declared = nullptr;
    for (const MaterialAssetReferenceField& reference : definition.assetReferences) {
        declared = reference.field == state.kind->assetField ? &reference : declared;
    }

    // 등록 검사를 지난 종류라 선언과 배열 경로가 늘 있다.
    const Optional<MaterialAssetReferencePath> path =
        declared != nullptr
            ? ResolveMaterialAssetReference(definition.propertiesSchema(), *declared)
            : Optional<MaterialAssetReferencePath>();
    if (!path || path->list.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (state.count > MaxPhysicalMaterialOutputs) {
        SystemAllocator scratch;
        StringBuilder<> message(scratch);
        message << "Physical material output has " << state.count << " inputs, the maximum is "
                << MaxPhysicalMaterialOutputs;
        if (auto status = message.Status(); !status) {
            return status;
        }

        return context.Error(MaterialDiagnosticCode::BudgetExceeded, StringView(), message.View());
    }

    auto properties = context.Properties();
    auto pins = context.DynamicPins();
    if (!properties || !pins) {
        return Result<void>::Failure(!properties ? properties.Error() : pins.Error());
    }

    // 읽지 못한 속성은 이미 진단했다.
    if (properties.Value() == nullptr) {
        return Result<void>::Success();
    }

    const auto unreadable = [&context](ErrorCode error) noexcept {
        return error == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(error)
                   : context.Error(MaterialDiagnosticCode::InvalidProperty, StringView(),
                                   "Node properties cannot be read");
    };

    auto list = properties.Value()->OpenStructArray(path->list, declared->elementSchema());
    if (!list) {
        return unreadable(list.Error());
    }

    if (list.Value().Count() != state.count) {
        // 핀을 계산하지 못했으면 이미 진단했다. 아니면 노드 모듈의 핀 함수가 배열과 다르다.
        return failed_ ? Result<void>::Success()
                       : context.Error(MaterialDiagnosticCode::InvalidProperty, StringView(),
                                       "Physical material output must have one input per element");
    }

    usize index = 0;
    for (const nodegraph::PinDescriptor& pin : pins.Value()) {
        if (pin.direction != nodegraph::PinDirection::Input) {
            continue;
        }

        auto element = list.Value().Element(index++);
        if (!element) {
            return unreadable(element.Error());
        }

        auto reference = element.Value().OpenStruct(
            path->field, GeneratedType<MaterialAssetReference>::Schema());
        auto asset = reference ? reference.Value().ReadGuid("assetId", Guid{})
                               : Result<Guid>::Failure(reference.Error());
        if (!asset) {
            return unreadable(asset.Error());
        }

        const bool isSet = !(asset.Value() == Guid{});
        const MaterialSourceProvider* sources = context.Sources();
        if (!isSet || (sources != nullptr && !sources->HasPhysicalMaterial(asset.Value()))) {
            const StringView message =
                isSet ? "Physical material is missing or is not a PhysicalMaterial asset"
                      : "Physical material not set.";
            if (auto reported =
                    context.ReportAt(nodegraph::GraphDiagnosticSeverity::Error,
                                     MaterialDiagnosticCode::InvalidProperty, pin.key, message);
                !reported) {
                return reported;
            }
        }

        if (auto added = out_.physicalMaterialOutputs.TryPushBack(asset.Value()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> Translator::TranslateStaticOutputs(LoweringContext& context,
                                                const CustomOutputState& state) noexcept {
    const MaterialCustomOutputKind& kind = *state.kind;
    for (usize index = 0; index < kind.inputs.Size(); ++index) {
        const MaterialCustomOutputInput& input = kind.inputs[index];
        auto connected = context.IsConnected(input.key);
        if (!connected) {
            return Result<void>::Failure(connected.Error());
        }

        IrValueId value = NoIrValue;
        if (kind.name == CustomOutputNeuralInput && index == 0) {
            auto coordinates = NeuralCoordinates(context, connected.Value());
            if (!coordinates) {
                return Result<void>::Failure(coordinates.Error());
            }

            value = coordinates.Value();
        } else {
            // 연결 → 핀 사용자 값 → 정의 기본값(Input), 그것도 없으면 테이블 기본값이다(UE
            // Const* 속성 — 6.11절 MS2d3). 연결이 있는데 값이 없으면 위쪽 오류다.
            auto read = context.Input(input.key);
            if (!read) {
                return Result<void>::Failure(read.Error());
            }

            IrValueId raw = read.Value();
            if (raw == NoIrValue && !connected.Value() && input.hasDefault) {
                auto constant = context.FloatConstant(
                    Span<const float>(input.fallback, input.width), input.key);
                if (!constant) {
                    return Result<void>::Failure(constant.Error());
                }

                raw = constant.Value();
            } else if (raw == NoIrValue && !connected.Value() && input.required) {
                // UE MaterialExpressions.cpp:20262–20344.
                if (auto reported = context.Error(MaterialDiagnosticCode::MissingInput, input.key,
                                                  "Input missing");
                    !reported) {
                    return reported;
                }
            }

            if (raw != NoIrValue) {
                auto coerced = context.CoerceToWidth(raw, input.width, input.key);
                if (!coerced) {
                    return Result<void>::Failure(coerced.Error());
                }

                value = coerced.Value();
            }

            // RVT 속성 마스크는 연결된 입력만이다(UE OutputAttributeMask —
            // MaterialExpressions.cpp: 3054–3115).
            if (connected.Value() && kind.name == CustomOutputVirtualTexture &&
                index < sizeof(CustomOutputVirtualTextureBits) /
                            sizeof(CustomOutputVirtualTextureBits[0])) {
                out_.virtualTextureOutputMask |= CustomOutputVirtualTextureBits[index];
            }
        }

        if (value == NoIrValue) {
            continue;
        }

        if (auto added = AddCustomOutput(state, index, value, context.Node().id); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> Translator::TranslateCustomOutput(const nodegraph::GraphNode& node,
                                               CustomOutputState& state) noexcept {
    const MaterialCustomOutputKind& kind = *state.kind;
    const MaterialNodeDefinition* definition = input_.catalog.Find(node.type);
    if (definition == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const EvaluationContext pixel[] = {EvaluationContext::Pixel};
    const EvaluationContext vertex[] = {EvaluationContext::Vertex,
                                        EvaluationContext::VertexPrevious};
    const Span<const EvaluationContext> contexts =
        kind.frequency == MaterialCustomOutputFrequency::Pixel
            ? Span<const EvaluationContext>(pixel)
            : Span<const EvaluationContext>(vertex);
    SystemAllocator scratch;
    Array<usize> starts(scratch);
    Array<usize> order(scratch);
    for (EvaluationContext evaluation : contexts) {
        context_ = evaluation;
        // RVT 출력 입력은 따로 캐시한 범위에서 번역한다(UE PushRuntimeVirtualTextureOutput).
        virtualTextureScope_ = kind.name == CustomOutputVirtualTexture;
        starts.Clear();
        for (const nodegraph::GraphEdge& edge : graph_->edges) {
            if (!(edge.toNode == node.id)) {
                continue;
            }

            if (const usize* source = ResolveSource(edge)) {
                if (auto added = starts.TryPushBack(*source); !added) {
                    return added;
                }
            }
        }

        order.Clear();
        if (auto planned = PlanOrder(starts.View(), order); !planned) {
            return planned;
        }

        if (auto lowered = LowerPlanned(order.View()); !lowered) {
            return lowered;
        }

        if (auto marked = States().InsertOrAssign(node.id, NodeState::Visiting); !marked) {
            return Result<void>::Failure(marked.Error());
        }

        LoweringContext context(*this, node, *definition);
        if (state.check != nullptr && evaluation == contexts[0]) {
            MaterialLoweringContext registered(context);
            if (auto checked = state.check(registered); !checked) {
                return checked;
            }
        }

        if (auto translated = kind.dynamicInputs ? TranslateDynamicOutputs(context, state)
                                                 : TranslateStaticOutputs(context, state);
            !translated) {
            return translated;
        }

        if (!kind.assetField.IsEmpty() && evaluation == contexts[0]) {
            if (auto gathered = GatherPhysicalMaterials(context, state); !gathered) {
                return gathered;
            }
        }

        if (auto marked = States().InsertOrAssign(node.id, NodeState::Done); !marked) {
            return Result<void>::Failure(marked.Error());
        }
    }

    virtualTextureScope_ = false;
    context_ = EvaluationContext::Pixel;
    return Result<void>::Success();
}

Result<void> Translator::CustomOutputDefines(const nodegraph::GraphNode& node,
                                             const MaterialCustomOutputKind& kind) noexcept {
    // 두 정의는 Volume 영역에서만 낸다(UE HT:14963).
    if (input_.traits.domain != MaterialDomain::Volume) {
        return Result<void>::Success();
    }

    if (kind.name == StringView("VolumetricCloudEmptySpaceSkippingOutput")) {
        return defines_.TryPushBack(
            IrDefine{"MATERIAL_VOLUMETRIC_CLOUD_EMPTY_SPACE_SKIPPING_OUTPUT", 1});
    }

    if (kind.name != StringView("VolumetricAdvancedMaterialOutput")) {
        return Result<void>::Success();
    }

    // UE HT:2542–2561, 14965–14985.
    const MaterialNodeDefinition* definition = input_.catalog.Find(node.type);
    if (definition == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    LoweringContext context(*this, node, *definition);
    struct Flag {
        StringView field;
        bool fallback;
        bool value;
    };

    Flag flags[] = {{"perSamplePhaseEvaluation", false, false},
                    {"groundContribution", false, false},
                    {"grayScaleMaterial", false, false},
                    {"rayMarchVolumeShadow", true, true},
                    {"clampMultiScatteringContribution", true, true}};
    for (Flag& flag : flags) {
        auto read = context.ReadBool(flag.field, flag.fallback, flag.value);
        if (!read || !read.Value()) {
            return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
        }
    }

    int64 octaves = 0;
    auto octaveRead = context.ReadInteger("multiScatteringApproximationOctaveCount", 0, octaves);
    if (!octaveRead || !octaveRead.Value()) {
        return octaveRead ? Result<void>::Success() : Result<void>::Failure(octaveRead.Error());
    }

    bool phaseConnected = false;
    const StringView phases[] = {"PhaseG", "PhaseG2", "PhaseBlend"};
    for (StringView key : phases) {
        auto connected = context.IsConnected(key);
        if (!connected) {
            return Result<void>::Failure(connected.Error());
        }

        phaseConnected = phaseConnected || connected.Value();
    }

    auto density = context.IsConnected("ConservativeDensity");
    if (!density) {
        return Result<void>::Failure(density.Error());
    }

    // 출력 노드 AO 연결 또는 표면 AO(VolumetricFogCloud)다.
    bool occlusion = exportedSurface_.kind == SurfaceKind::VolumetricFogCloud &&
                     exportedSurface_.writesOcclusion;
    auto aoPin = input_.names.TryFind("AmbientOcclusion");
    if (aoPin && outputNode_ != nullptr) {
        for (const nodegraph::GraphEdge& edge : graph_->edges) {
            occlusion =
                occlusion || (edge.toNode == outputNode_->id && edge.toPin == aoPin.Value());
        }
    }

    const bool perSample = flags[0].value && phaseConnected;
    const IrDefine defines[] = {
        {"MATERIAL_VOLUMETRIC_ADVANCED", 1},
        {perSample ? StringView("MATERIAL_VOLUMETRIC_ADVANCED_PHASE_PERSAMPLE")
                   : StringView("MATERIAL_VOLUMETRIC_ADVANCED_PHASE_PERPIXEL"),
         1},
        {"MATERIAL_VOLUMETRIC_ADVANCED_GRAYSCALE_MATERIAL", flags[2].value ? 1u : 0u},
        {"MATERIAL_VOLUMETRIC_ADVANCED_RAYMARCH_VOLUME_SHADOW", flags[3].value ? 1u : 0u},
        {"MATERIAL_VOLUMETRIC_ADVANCED_CLAMP_MULTISCATTERING_CONTRIBUTION",
         flags[4].value ? 1u : 0u},
        {"MATERIAL_VOLUMETRIC_ADVANCED_MULTISCATTERING_OCTAVE_COUNT", static_cast<uint32>(octaves)},
        {"MATERIAL_VOLUMETRIC_ADVANCED_CONSERVATIVE_DENSITY", density.Value() ? 1u : 0u},
        {"MATERIAL_VOLUMETRIC_ADVANCED_OVERRIDE_AMBIENT_OCCLUSION", occlusion ? 1u : 0u},
        {"MATERIAL_VOLUMETRIC_ADVANCED_GROUND_CONTRIBUTION", flags[1].value ? 1u : 0u},
    };
    for (const IrDefine& define : defines) {
        if (auto added = defines_.TryPushBack(define); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> Translator::AttributeCustomOutputs() noexcept {
    // 출력 노드 속성 집합의 custom 속성 칸은 custom 출력이다(UE
    // CompileMaterialAttributesCustomOutputs — 같은 종류의 노드가 있으면 노드가 이긴다, 6.12절
    // MS2e1). 정점 빈도 칸은 정점·이전 정점 문맥의 기록에서 읽는다.
    if (!input_.traits.useMaterialAttributes || outputNode_ == nullptr) {
        return Result<void>::Success();
    }

    const MaterialNodeDefinition* definition = input_.catalog.Find(outputNode_->type);
    if (definition == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SystemAllocator scratch;
    Array<MaterialAttributeEntry> entries(scratch);
    const EvaluationContext contexts[] = {EvaluationContext::Pixel, EvaluationContext::Vertex,
                                          EvaluationContext::VertexPrevious};
    for (EvaluationContext evaluation : contexts) {
        context_ = evaluation;
        LoweringContext context(*this, *outputNode_, *definition);
        if (auto read = AttributesFromOutput(context, entries); !read) {
            return read;
        }

        for (const MaterialAttributeEntry& entry : entries) {
            const MaterialAttributeDefinition* attribute = FindAttribute(entry.id);
            if (attribute == nullptr || attribute->customOutput.IsEmpty() ||
                entry.value == NoIrValue) {
                continue;
            }

            const bool vertex = attribute->frequency == MaterialVertexStage;
            if (vertex != (evaluation != EvaluationContext::Pixel)) {
                continue;
            }

            const CustomOutputState* state = nullptr;
            for (const CustomOutputState& candidate : customOutputs_) {
                if (!candidate.registered && candidate.kind->name == attribute->customOutput) {
                    state = &candidate;
                }
            }

            // 등록한 출력은 자기 노드만 준다(지형 14.6.1절). 선행 작업을 기다리는 것이 아니다.
            if (state == nullptr && NamesRegisteredOutput(attribute->customOutput)) {
                if (evaluation == EvaluationContext::Pixel) {
                    if (auto reported = Report(
                            nodegraph::GraphDiagnosticSeverity::Error,
                            MaterialDiagnosticCode::UnsupportedCapability, outputNode_->id, Name(),
                            "A material attribute cannot feed an output that a module registered; "
                            "use the output node");
                        !reported) {
                        return reported;
                    }
                }

                continue;
            }

            if (state == nullptr) {
                // TODO(MPQ-VirtualTexture): 머티리얼 캐시 custom 출력이 생기면 그 칸을 낸다.
                if (evaluation == EvaluationContext::Pixel) {
                    if (auto reported = ReportMissingOutput(outputNode_->id,
                                                            MaterialPrerequisite::VirtualTexture);
                        !reported) {
                        return reported;
                    }
                }

                continue;
            }

            if (state->present || attribute->customOutputIndex >= state->count) {
                continue;
            }

            if (auto added = AddCustomOutput(*state, attribute->customOutputIndex, entry.value,
                                             outputNode_->id);
                !added) {
                return added;
            }
        }
    }

    context_ = EvaluationContext::Pixel;
    return Result<void>::Success();
}

Result<void> Translator::SurfaceCustomOutputs() noexcept {
    const Guid node = outputNode_ != nullptr ? outputNode_->id : Guid{};
    const SurfaceRecord& surface = exportedSurface_;
    const auto shadingModel = [this](ShadingModel model) noexcept {
        return (shadingModels_ & (1u << static_cast<uint32>(model))) != 0;
    };

    for (const CustomOutputState& state : customOutputs_) {
        if (state.present || state.registered) {
            continue;
        }

        const MaterialCustomOutputKind& kind = *state.kind;
        IrValueId values[4] = {NoIrValue, NoIrValue, NoIrValue, NoIrValue};
        if (kind.name == StringView("ClearCoatBottomNormal")) {
            values[0] = surface.secondNormal;
        } else if (kind.name == StringView("TangentOutput")) {
            values[0] = surface.customTangent;
        } else if (kind.name == StringView("ThinTranslucentMaterialOutput") &&
                   shadingModel(ShadingModel::ThinTranslucent)) {
            values[0] = surface.thinTransmittance;
            values[1] = surface.thinCoverage;
        } else if (kind.name == StringView("SingleLayerWaterMaterialOutput") &&
                   shadingModel(ShadingModel::SingleLayerWater)) {
            for (usize item = 0; item < 4; ++item) {
                values[item] = surface.water[item];
            }
        }

        for (usize item = 0; item < kind.inputs.Size() && item < 4; ++item) {
            const IrValueId value = values[item];
            if (value == NoIrValue) {
                continue;
            }

            auto slot = CustomOutputSlot(state, item);
            if (!slot) {
                return Result<void>::Failure(slot.Error());
            }

            // 속성 집합이 이미 준 번호는 그대로 둔다(속성 칸이 표면보다 앞선다).
            bool given = false;
            for (const IrResult& result : results_) {
                given =
                    given || (result.entry == IrEntry::CustomOutput && result.slot == slot.Value());
            }

            if (given) {
                continue;
            }

            if (auto added = AddCustomOutput(state, item, value, node); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> Translator::TranslateCustomOutputs() noexcept {
    if (auto prepared = PrepareCustomOutputs(); !prepared) {
        return prepared;
    }

    auto cacheType = input_.names.TryFind(CustomOutputCacheType);
    for (const nodegraph::GraphNode& node : graph_->nodes) {
        // MaterialSample 사본의 custom 출력은 이 머티리얼의 출력이 아니다(함수 사본 안의 것은
        // UE처럼 출력이다 — 6.12절 MS2e2).
        if (node.enableState == nodegraph::NodeEnableState::Disabled || IsSampledCopy(node.id)) {
            continue;
        }

        // TODO(MPQ-VirtualTexture): 머티리얼 캐시 출력은 가상 텍스처 경로가 생기면 번역한다.
        if (cacheType && node.type == cacheType.Value()) {
            if (auto reported = ReportMissingOutput(node.id, MaterialPrerequisite::VirtualTexture);
                !reported) {
                return reported;
            }

            continue;
        }

        CustomOutputState* state = nullptr;
        for (CustomOutputState& candidate : customOutputs_) {
            if (candidate.type.IsValid() && node.type == candidate.type) {
                state = &candidate;
            }
        }

        if (state == nullptr) {
            if (auto warned = WarnUnknownEndNode(node); !warned) {
                return warned;
            }

            continue;
        }

        const MaterialNodeDefinition* definition = input_.catalog.Find(node.type);
        if (definition == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 모듈이 아직 구현하지 않은 출력 노드다. 이 상태의 엔진 노드 가운데 번역하는 것이 있으므로
        // 등록한 종류만 본다.
        if (state->registered && definition->status == MaterialNodeStatus::PrerequisiteMissing) {
            if (auto reported = ReportMissingOutput(node.id, definition->prerequisite); !reported) {
                return reported;
            }

            continue;
        }

        // 같은 종류는 하나만이다(UE HT:876–961 — MaterialCache만 여럿).
        if (state->present) {
            SystemAllocator scratch;
            String message(scratch);
            const StringView parts[] = {"The material can contain only one ",
                                        definition->menu.displayName, " node"};
            for (StringView part : parts) {
                if (auto appended = message.TryAppend(part); !appended) {
                    return appended;
                }
            }

            if (auto reported = Report(nodegraph::GraphDiagnosticSeverity::Error,
                                       MaterialDiagnosticCode::UnsupportedCapability, node.id,
                                       Name(), message.View());
                !reported) {
                return reported;
            }

            continue;
        }

        state->present = true;
        if (auto translated = TranslateCustomOutput(node, *state); !translated) {
            return translated;
        }

        if (auto defined = CustomOutputDefines(node, *state->kind); !defined) {
            return defined;
        }
    }

    if (auto attributes = AttributeCustomOutputs(); !attributes) {
        return attributes;
    }

    return SurfaceCustomOutputs();
}

} // namespace rocks::material::detail

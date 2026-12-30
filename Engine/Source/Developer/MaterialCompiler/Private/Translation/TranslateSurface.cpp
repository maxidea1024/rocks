#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <MaterialSchema/MaterialShaderTraitsFixed.h>

#include "ClassicSurface.h"
#include "LoweringContext.h"
#include "SurfaceBudget.h"
#include "SurfaceExporter.h"
#include "SurfaceShadingModels.h"
#include "Translator.h"

// 출력 노드 Surface 핀의 접기·내보내기와 대표 노멀 순환 검사다(Docs/Design/MaterialSystem 6.11절
// MS2d1). 표면 기록 트리를 closure 하나로 접어 SurfaceAttributes 칸(진입점 Surface)과 대표 노멀
// (진입점 Normal)으로 낸다.
namespace rocks::material::detail {

namespace {

// 칸마다의 Surface 진입점 결과 slot이다(SurfaceField 순서 — 생성 원문이 칸 이름으로 바꾼다).
// opacity는 Opacity 진입점과 다른 slot이다(SSS 칸 — 6.11절).
constexpr StringView SurfaceSlotNames[SurfaceFieldCount] = {
    "BaseColor",   "Metallic",       "Specular",     "Roughness",        "Anisotropy",
    "Emissive",    "Normal",         "Tangent",      "SubsurfaceColor",  "CustomData0",
    "CustomData1", "SurfaceOpacity", "ShadingModel", "AmbientOcclusion", "SubsurfaceProfile"};

// saturate하는 칸이다(UE MaterialTemplate 고전 속성 — MT:3778–4146).
bool SaturatedField(SurfaceField field) noexcept {
    switch (field) {
    case SurfaceField::BaseColor:
    case SurfaceField::Metallic:
    case SurfaceField::Specular:
    case SurfaceField::Roughness:
    case SurfaceField::SubsurfaceColor:
    case SurfaceField::Opacity:
    case SurfaceField::AmbientOcclusion:
        return true;
    default:
        return false;
    }
}

// 표면 쓰임이 영역에 맞는가(고전 preset은 모든 영역 — UE 고전 컴파일).
bool UsageFitsDomain(const SurfaceRecord& record, MaterialDomain domain) noexcept {
    if (record.kind == SurfaceKind::Classic) {
        return true;
    }

    switch (record.usage) {
    case SurfaceUsage::Surface:
        return domain == MaterialDomain::Surface || domain == MaterialDomain::DeferredDecal;
    case SurfaceUsage::LightFunction:
        return domain == MaterialDomain::LightFunction;
    case SurfaceUsage::PostProcess:
        return domain == MaterialDomain::PostProcess;
    case SurfaceUsage::UserInterface:
        return domain == MaterialDomain::UserInterface;
    case SurfaceUsage::Decal:
        return domain == MaterialDomain::DeferredDecal;
    case SurfaceUsage::Volume:
        return domain == MaterialDomain::Volume;
    }

    return false;
}

// Surface 미연결 숨은 변환의 고전 핀이다(5.6.1절 MS11 — UE 결과 노드 고전 속성).
constexpr StringView ClassicPinKeys[] = {
    "BaseColor", "Metallic", "Specular",        "Roughness",   "Anisotropy",  "EmissiveColor",
    "Normal",    "Tangent",  "SubsurfaceColor", "CustomData0", "CustomData1", "ShadingModel"};
// subsurface profile 칸을 읽는 shading model이다(Renderer 32.6.5절 — UE bSupportDefaultSSSProfile).
// Toon은 같은 칸에 toon profile 값을 둔다(ToonShading 4.2절).
constexpr uint32 ProfileShadingModelBits =
    (1u << static_cast<uint32>(rocks::ShadingModel::SubsurfaceProfile)) |
    (1u << static_cast<uint32>(rocks::ShadingModel::Eye)) |
    (1u << static_cast<uint32>(rocks::ShadingModel::Toon));

bool IsSurfaceTranslucent(BlendMode mode) noexcept {
    return mode != BlendMode::Opaque && mode != BlendMode::Masked;
}

} // namespace

Result<IrValueId> Translator::AddSurface(const SurfaceRecord& record) noexcept {
    // UE 한도 셈(6.11절 LS1a): 자식 기록이 있으면 연산이다(연산 노드만 자식으로 내려가며 push한다).
    SurfaceRecord counted = record;
    uint32 sum = 0;
    uint32 deepest = 0;
    bool operation = false;
    for (const IrValueId child : record.children) {
        const SurfaceRecord* inner = FindSurface(child);
        if (inner == nullptr) {
            continue;
        }

        // 기능·예산 종류는 자식 합이고 Weight는 아래로 전한다(6.11절 LS-G3).
        counted.features = static_cast<uint16>(counted.features | inner->features);
        counted.connected = static_cast<uint16>(counted.connected | inner->connected);
        counted.budgetFlow = static_cast<uint16>(counted.budgetFlow | inner->budgetFlow);
        counted.weightBelow =
            counted.weightBelow || inner->weightBelow ||
            (inner->kind == SurfaceKind::Operator && inner->op == SurfaceOperator::Weight);
        operation = true;
        sum = SaturatingSurfaceTally(sum, inner->operatorCount);
        deepest = inner->operatorDepth > deepest ? inner->operatorDepth : deepest;
    }

    if (!operation && counted.budgetFlow == 0) {
        counted.budgetFlow = record.flow;
    }

    counted.operatorCount =
        operation && !record.parameterBlending ? SaturatingSurfaceTally(sum, 1) : 1;
    counted.operatorDepth = operation ? SaturatingSurfaceTally(deepest, 1) : 0;
    const uint32 index = static_cast<uint32>(surfaces_.Size());
    if (auto added = surfaces_.TryPushBack(counted); !added) {
        return Result<IrValueId>::Failure(added.Error());
    }

    return builder_.SurfaceRef(index);
}

const SurfaceRecord* Translator::FindSurface(IrValueId value) const noexcept {
    if (value == NoIrValue || value >= builder_.Count()) {
        return nullptr;
    }

    const IrValue& reference = builder_.Value(value);
    if (reference.op != IrOp::SurfaceRef || reference.immediate[0] >= surfaces_.Size()) {
        return nullptr;
    }

    return &surfaces_[static_cast<usize>(reference.immediate[0])];
}

Result<void> Translator::TranslateSurface(LoweringContext& context) noexcept {
    surfacePending_ = false;
    auto connected = context.IsConnected("Surface");
    if (!connected) {
        return Result<void>::Failure(connected.Error());
    }

    SurfaceRecord exported;
    IrValueId surface = NoIrValue;
    // 예산 루프의 뿌리다(6.11절 LS-G3 — 표면 기록이 없으면 기본 slab으로 센다).
    IrValueId budgetRoot = NoIrValue;
    if (connected.Value()) {
        // Surface 핀이 이긴다(속성 집합이어도 — UE CompilePropertyEx는 FrontMaterial을 루트 핀에서
        // 읽는다, 5.6.1절 MS11).
        auto input = context.Input("Surface");
        if (!input) {
            return Result<void>::Failure(input.Error());
        }

        if (input.Value() == NoIrValue) {
            // 위쪽 오류가 이미 진단했다.
            return Result<void>::Success();
        }

        surface = input.Value();
        // 고전 핀은 쓰지 않는다(V5 — 속성 집합이면 Translator가 이미 남겼다).
        for (StringView key : ClassicPinKeys) {
            if (input_.traits.useMaterialAttributes) {
                break;
            }

            auto classic = context.IsConnected(key);
            if (!classic) {
                return Result<void>::Failure(classic.Error());
            }

            if (classic.Value()) {
                if (auto reported = context.Warning(
                        MaterialDiagnosticCode::InactiveOutput, key,
                        "Output pin is not used when the Surface input is connected; it is "
                        "ignored");
                    !reported) {
                    return reported;
                }
            }
        }
    } else if (input_.traits.useMaterialAttributes) {
        // FrontMaterial 칸이 있으면 그 표면, 없으면 고전 변환이다(6.12절 MS2e1 — UE 숨은 변환,
        // FrontMaterial 칸은 Rocks 편차 — 5.6.1절).
        const MaterialAttributeDefinition* front = FindAttributeByName("FrontMaterial");
        for (const MaterialAttributeEntry& entry : attributeOutputs_) {
            if (front != nullptr && entry.id == front->id) {
                surface = entry.value;
            }
        }

        if (surface == NoIrValue) {
            auto converted = ClassicSurfaceFromAttributes(context, attributeOutputs_.View(),
                                                          input_.traits.shadingModel);
            if (!converted) {
                return Result<void>::Failure(converted.Error());
            }

            if (converted.Value() == NoIrValue) {
                return Result<void>::Success();
            }

            surface = converted.Value();
        }
    } else {
        // 결과 노드 고전 핀의 숨은 변환이다(5.6.1절 MS11). 비활성 핀 연결은 V5 경고다.
        MaterialShadingModelSet models;
        auto converted = ClassicSurfaceFromOutputPins(context, models);
        if (!converted) {
            return Result<void>::Failure(converted.Error());
        }

        for (StringView key : ClassicPinKeys) {
            const Optional<MaterialOutputPin> pin = FindMaterialOutputPin(key);
            if (!pin || IsMaterialOutputPinActive(
                            pin.Value(), MaterialOutputPinState{input_.traits, false, models})) {
                continue;
            }

            auto classic = context.IsConnected(key);
            if (!classic) {
                return Result<void>::Failure(classic.Error());
            }

            if (classic.Value()) {
                if (auto reported = context.Warning(
                        MaterialDiagnosticCode::InactiveOutput, key,
                        "Output pin is not used by this domain, blend mode and shading model; it "
                        "is ignored");
                    !reported) {
                    return reported;
                }
            }
        }

        if (converted.Value() == NoIrValue) {
            return Result<void>::Success();
        }

        surface = converted.Value();
    }

    // 늦은 진단 자리 값(TODO 표면 노드)이면 그 자리를 baseColor로 내보낸다(결과에 닿으므로
    // CheckPending이 그 노드를 진단한다 — 6.10절 MS2c1).
    if (surface != NoIrValue && builder_.Value(surface).op == IrOp::Pending) {
        const IrValue pending = builder_.Value(surface);
        auto placeholder =
            builder_.Pending(IrFloat(3), static_cast<IrPendingKind>(pending.immediate[0]),
                             static_cast<uint8>(pending.immediate[1]),
                             Guid{pending.immediate[2], pending.immediate[3]});
        if (!placeholder) {
            return Result<void>::Failure(placeholder.Error());
        }

        exported.Field(SurfaceField::BaseColor) = placeholder.Value();
    } else if (surface != NoIrValue) {
        const SurfaceRecord* record = FindSurface(surface);
        if (record == nullptr) {
            return context.Error(MaterialDiagnosticCode::TypeMismatch, "Surface",
                                 "Surface input requires a surface value");
        }

        if (!UsageFitsDomain(*record, input_.traits.domain)) {
            return Report(nodegraph::GraphDiagnosticSeverity::Error,
                          MaterialDiagnosticCode::UnsupportedCapability, record->node, Name(),
                          "Surface node is not valid for the material domain");
        }

        // UE 한도(6.11절 LS1a): 깊이부터 본다(UE는 트리 생성 뒤 깊이, 파생 자료에서 연산 수). UE
        // 스택은 뿌리 sentinel로 시작하므로(STC:279) 겹친 연산 N개는 단계 N + 1이다.
        const uint32 levels = SaturatingSurfaceTally(record->operatorDepth, 1);
        if (levels > SurfaceTreeMaxDepth || record->operatorCount > SurfaceMaxOperatorCount) {
            StringBuilder<> message(allocator_);
            if (levels > SurfaceTreeMaxDepth) {
                message << "Surface operator tree is too deep: " << levels << " / "
                        << SurfaceTreeMaxDepth << " levels.";
            } else {
                message << "Material has too many surface operators: " << record->operatorCount
                        << " / " << SurfaceMaxOperatorCount
                        << ". Please note that BSDFs also count as an operator. Use parameter "
                           "blending to workaround that limitation.";
            }

            if (auto status = message.Status(); !status) {
                return status;
            }

            return Report(nodegraph::GraphDiagnosticSeverity::Error,
                          MaterialDiagnosticCode::BudgetExceeded, record->node, Name(),
                          message.View());
        }

        budgetRoot = surface;
        // 트리를 closure 하나로 접어 고전 칸으로 내보낸다(6.11절 MS2d2).
        SurfaceExporter exporter(*this, context);
        auto done = exporter.Export(surface, exported);
        if (!done || !done.Value()) {
            return done ? Result<void>::Success() : Result<void>::Failure(done.Error());
        }
    }

    // 저장 배치(6.11절 LS-G3 — UE 예산 루프, 배치는 LayeredSurface LS0 = UE 5.8)다.
    // 읽은 예산 칸을 consultedTarget에 남긴다(대상 사이 번역 공유 판정 — 6.9절 MS2b3).
    const MaterialTranslationTarget& budgetTarget = Target(MaterialTargetField::SurfaceStorage);
    if (budgetTarget.surfaceStorage == MaterialSurfaceStorage::Adaptive) {
        (void)Target(MaterialTargetField::SurfaceBytesPerPixel);
        (void)Target(MaterialTargetField::SurfaceClosuresPerPixel);
    }

    SurfaceClosurePlan plan;
    auto budget = AnalyzeSurfaceBudget(*this, budgetRoot, budgetTarget, input_.traits.domain,
                                       out_.surfaceLayout, plan);
    if (!budget) {
        return Result<void>::Failure(budget.Error());
    }

    if (budget.Value() != SurfaceBudgetStatus::Fits) {
        const SurfaceRecord* root = FindSurface(budgetRoot);
        return Report(nodegraph::GraphDiagnosticSeverity::Error,
                      MaterialDiagnosticCode::BudgetExceeded, root != nullptr ? root->node : Guid{},
                      Name(),
                      budget.Value() == SurfaceBudgetStatus::CannotSimplify
                          ? StringView("Material could not be simplified to fit in surface per "
                                       "pixel budget.")
                          : StringView("Unknown surface material simplification status."));
    }

    // 다층 저장이면 closure 여럿으로도 내보낸다(LayeredSurface 8.9절).
    if (auto layered = TranslateLayeredSurface(context, budgetRoot, budgetTarget, plan); !layered) {
        return layered;
    }

    // DeferredDecal이 쓰는 속성이다(Renderer 30.5절 개정 133 — UE ComputeDecalBlendDesc Substrate
    // 갈래, DRC:104–131: 표면 트리의 연결 속성과 출력 노드 AO 핀).
    if (input_.traits.domain == MaterialDomain::DeferredDecal) {
        const SurfaceRecord* root = FindSurface(budgetRoot);
        const uint16 connected = root != nullptr ? root->connected : uint16{0};
        const auto has = [connected](SurfaceProperty property) noexcept {
            return (connected & SurfacePropertyBit(property)) != 0;
        };
        const bool albedoOrF0 = has(SurfaceProperty::DiffuseAlbedo) || has(SurfaceProperty::F0);
        bool occlusion = false;
        if (input_.traits.useMaterialAttributes) {
            const MaterialAttributeDefinition* definition = FindAttributeByName("AmbientOcclusion");
            for (const MaterialAttributeEntry& entry : attributeOutputs_) {
                occlusion = occlusion || (definition != nullptr && entry.id == definition->id);
            }
        } else {
            auto aoConnected = context.IsConnected("AmbientOcclusion");
            if (!aoConnected) {
                return Result<void>::Failure(aoConnected.Error());
            }

            occlusion = aoConnected.Value();
        }

        uint32 writes = 0;
        if (has(SurfaceProperty::BaseColor) || albedoOrF0) {
            writes |= MaterialDecalWriteBaseColor;
        }

        if (has(SurfaceProperty::Normal)) {
            writes |= MaterialDecalWriteNormal;
        }

        if (albedoOrF0 || has(SurfaceProperty::Metallic) || has(SurfaceProperty::Specular) ||
            has(SurfaceProperty::Roughness)) {
            writes |= MaterialDecalWriteRoughness;
        }

        if (has(SurfaceProperty::Emissive)) {
            writes |= MaterialDecalWriteEmissive;
        }

        if (occlusion) {
            writes |= MaterialDecalWriteAmbientOcclusion;
        }

        out_.decalWrites = static_cast<uint8>(writes);
    }

    // 추가 칸은 custom 출력이 쓴다(6.11절 MS2d3).
    exportedSurface_ = exported;

    // 정해지지 않은 기저·shading model 칸을 채운다(연결이 없으면 정점 기저 — lightBake면 캔버스
    // 기저, 6.9절 "표면 노멀 입력" 개정 149 — DefaultLit).
    if (exported.Field(SurfaceField::Normal) == NoIrValue) {
        auto normal = context.SurfaceVertexBasis(SurfaceBasisVector::Normal);
        if (!normal) {
            return Result<void>::Failure(normal.Error());
        }

        exported.Field(SurfaceField::Normal) = normal.Value();
    }

    if (exported.Field(SurfaceField::Tangent) == NoIrValue) {
        auto tangent = context.SurfaceVertexBasis(SurfaceBasisVector::Tangent);
        if (!tangent) {
            return Result<void>::Failure(tangent.Error());
        }

        exported.Field(SurfaceField::Tangent) = tangent.Value();
    }

    if (exported.Field(SurfaceField::ShadingModel) == NoIrValue) {
        const uint32 number = static_cast<uint32>(rocks::ShadingModel::DefaultLit);
        auto model = builder_.UIntConstant(Span<const uint32>(&number, 1));
        if (!model) {
            return Result<void>::Failure(model.Error());
        }

        exported.Field(SurfaceField::ShadingModel) = model.Value();
    }

    // 칸 값을 고전 범위로 맞춘다(UE MaterialTemplate).
    for (usize index = 0; index < SurfaceFieldCount; ++index) {
        const SurfaceField field = static_cast<SurfaceField>(index);
        IrValueId& value = exported.Field(field);
        if (value == NoIrValue) {
            continue;
        }

        // VolumetricFogCloud(Volume 영역 고전 핀 숨은 변환 포함 — 5.6.1절 MS11)의 subsurfaceColor는
        // Extinction(1/m)이라 원값이다(UE 볼륨 경로 GetMaterialSubsurfaceDataRaw — MT:4102).
        const bool extinction = field == SurfaceField::SubsurfaceColor &&
                                exported.kind == SurfaceKind::VolumetricFogCloud;
        if (SaturatedField(field) && !extinction) {
            auto saturated = context.Unary(IrOp::Saturate, value, NumberRule::FloatOnly);
            if (!saturated) {
                return Result<void>::Failure(saturated.Error());
            }

            value = saturated.Value();
        } else if (field == SurfaceField::Anisotropy) {
            auto low = context.FloatScalar(-1.0f);
            auto high = context.FloatScalar(1.0f);
            if (!low || !high) {
                return Result<void>::Failure(!low ? low.Error() : high.Error());
            }

            auto clamped = context.Ternary(IrOp::Clamp, value, low.Value(), high.Value(),
                                           NumberRule::FloatOnly);
            if (!clamped) {
                return Result<void>::Failure(clamped.Error());
            }

            value = clamped.Value();
        }
    }

    // shading model 집합(UE ShadingModelsFromCompilation): static으로 닿는 상수의 합집합이다.
    auto reached = ReachableShadingModels(builder_, exported.Field(SurfaceField::ShadingModel));
    if (!reached) {
        return Result<void>::Failure(reached.Error());
    }

    shadingModels_ = reached.Value();

    // profile을 읽는 모델에 닿는데 profile 칸이 없으면(속성이 빈 고전·Eye) 머티리얼 기본
    // profile이다(UE bSupportDefaultSSSProfile). 닿지 않으면 칸을 내지 않는다(읽는 모델이 없는
    // 상수를 만들지 않는다).
    if ((shadingModels_ & ProfileShadingModelBits) == 0) {
        exported.Field(SurfaceField::SubsurfaceProfile) = NoIrValue;
    } else if (exported.Field(SurfaceField::SubsurfaceProfile) == NoIrValue) {
        auto profile = builder_.SubsurfaceProfile(Guid{});
        if (!profile) {
            return Result<void>::Failure(profile.Error());
        }

        exported.Field(SurfaceField::SubsurfaceProfile) = profile.Value();
    }

    if (auto composed = ComposeTransmittance(context, exported); !composed) {
        return composed;
    }

    pendingSurface_ = exported;
    surfacePending_ = true;
    return Result<void>::Success();
}

Result<void> Translator::ComposeTransmittance(LoweringContext& context,
                                              const SurfaceRecord& exported) noexcept {
    // LayeredSurface 10.3절의 합성을 쓰는 머티리얼이다: closure를 낸 반투명, 투과 색이 있는
    // 표면(Unlit 노드), 블렌드 모드가 색 투과인 것. 얇은 투과 모델과 holdout은 제 식이 있다.
    const BlendMode blend = input_.traits.blendMode;
    const uint32 thin = 1u << static_cast<uint32>(rocks::ShadingModel::ThinTranslucent);
    if (input_.traits.domain != MaterialDomain::Surface || !IsSurfaceTranslucent(blend) ||
        blend == BlendMode::AlphaHoldout || (shadingModels_ & thin) != 0) {
        return Result<void>::Success();
    }

    const bool closures = layered_.closureCount != 0;
    out_.composesTransmittance = closures || exported.transmittance != NoIrValue ||
                                 blend == BlendMode::TranslucentColoredTransmittance;
    // AlphaComposite는 Opacity 핀만큼 가린다(투과 0 — UE SUBSTRATE_USE_PREMULTALPHA_OVERRIDE).
    if (closures || exported.transmittance == NoIrValue || blend == BlendMode::AlphaComposite) {
        return Result<void>::Success();
    }

    auto clamped = context.Unary(IrOp::Saturate, exported.transmittance, NumberRule::FloatOnly);
    if (!clamped) {
        return Result<void>::Failure(clamped.Error());
    }

    return results_.TryPushBack(IrResult{IrEntry::Transmittance, "Transmittance", clamped.Value()});
}

Result<void> Translator::FinishSurface(LoweringContext& context) noexcept {
    if (!surfacePending_) {
        return Result<void>::Success();
    }

    surfacePending_ = false;
    SurfaceRecord exported = pendingSurface_;
    // 표면 AO(VolumetricFogCloud)는 출력 노드 AO 결과를 대신한다.
    const bool surfaceOcclusion = exported.Field(SurfaceField::AmbientOcclusion) != NoIrValue;
    for (usize index = 0; index < results_.Size(); ++index) {
        if (surfaceOcclusion && results_[index].entry == IrEntry::Surface &&
            results_[index].slot == StringView("AmbientOcclusion")) {
            results_[index].value = exported.Field(SurfaceField::AmbientOcclusion);
            exported.Field(SurfaceField::AmbientOcclusion) = NoIrValue;
        }
    }

    for (usize index = 0; index < SurfaceFieldCount; ++index) {
        const IrValueId value = exported.fields[index];
        if (value == NoIrValue) {
            continue;
        }

        if (auto added =
                results_.TryPushBack(IrResult{IrEntry::Surface, SurfaceSlotNames[index], value});
            !added) {
            return added;
        }
    }

    if (auto added = results_.TryPushBack(
            IrResult{IrEntry::Normal, "Normal", exported.Field(SurfaceField::Normal)});
        !added) {
        return added;
    }

    // 반투명에서 Opacity 출력 핀이 쓰이지 않으면(AlphaComposite 밖) 표면 opacity가 Opacity
    // 진입점이다 (UE Substrate는 coverage — 6.11절).
    bool hasOpacity = false;
    for (const IrResult& result : results_) {
        hasOpacity = hasOpacity || result.entry == IrEntry::Opacity;
    }

    // 내보낸 coverage(slab·연산 — UE Substrate coverage)가 있으면 그것, 없으면 opacity 칸이다.
    // opacity 칸은 위에서 이미 saturate했다.
    IrValueId coverage = exported.Field(SurfaceField::Opacity);
    if (exported.coverage != NoIrValue) {
        auto clamped = context.Unary(IrOp::Saturate, exported.coverage, NumberRule::FloatOnly);
        if (!clamped) {
            return Result<void>::Failure(clamped.Error());
        }

        coverage = clamped.Value();
    }

    if (!hasOpacity && IsSurfaceTranslucent(input_.traits.blendMode) && coverage != NoIrValue) {
        if (auto added = results_.TryPushBack(IrResult{IrEntry::Opacity, "Opacity", coverage});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> Translator::CheckNormalCycle() noexcept {
    // 대표 노멀(Normal 진입점)에서 PixelNormal·ReflectionVector(c.pixelNormal을 읽는 값)가 닿으면
    // 순환이다(UE HT:11784–11787 "Invalid node PixelNormalWS used for Normal input.").
    const Span<const IrValue> values = builder_.Values();
    const MaterialContextValue* pixelNormal = FindMaterialContextValue("PixelNormal");
    const MaterialContextValue* reflection = FindMaterialContextValue("ReflectionVector");
    const Span<const MaterialContextValue> table = MaterialContextValues();
    const uint64 pixelIndex =
        pixelNormal == nullptr ? table.Size() : static_cast<uint64>(pixelNormal - table.Data());
    const uint64 reflectionIndex =
        reflection == nullptr ? table.Size() : static_cast<uint64>(reflection - table.Data());
    SystemAllocator scratch;
    Array<bool> reached(scratch);
    if (auto sized = reached.TryResize(values.Size()); !sized) {
        return sized;
    }

    for (bool& item : reached) {
        item = false;
    }

    // 노멀 계열 custom 출력(ClearCoatBottomNormal·TangentOutput·BentNormal — 19.3.3절)도 뿌리다.
    Array<StringView> roots(scratch);
    for (const CustomOutputState& state : customOutputs_) {
        if (!state.kind->normalRoot) {
            continue;
        }

        auto slot = CustomOutputSlot(state, 0);
        if (!slot) {
            return Result<void>::Failure(slot.Error());
        }

        if (auto added = roots.TryPushBack(slot.Value()); !added) {
            return added;
        }
    }

    bool any = false;
    for (const IrResult& result : results_) {
        bool root = result.entry == IrEntry::Normal;
        for (StringView slot : roots) {
            root = root || (result.entry == IrEntry::CustomOutput && slot == result.slot);
        }

        if (root) {
            reached[result.value] = true;
            any = true;
        }
    }

    if (!any) {
        return Result<void>::Success();
    }

    for (usize index = values.Size(); index > 0; --index) {
        if (!reached[index - 1]) {
            continue;
        }

        const IrValue& value = values[index - 1];
        if (value.op == IrOp::Extern &&
            (value.immediate[0] == pixelIndex || value.immediate[0] == reflectionIndex)) {
            if (auto reported = Report(nodegraph::GraphDiagnosticSeverity::Error,
                                       MaterialDiagnosticCode::Cycle, value.site.node, Name(),
                                       "Invalid node PixelNormalWS used for Normal input.");
                !reported) {
                return reported;
            }
        }

        for (uint8 operand = 0; operand < value.operandCount; ++operand) {
            reached[value.operands[operand]] = true;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::material::detail

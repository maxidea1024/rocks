#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <MaterialCompiler/MaterialShaderTraitsBuilder.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>

#include "IrResultQueries.h"
#include "PixelShapeQueries.h"

// 셰이더 특성 유도다(Docs/Design/MaterialSystem 8.3절 "유도 규칙").
namespace rocks::material {

namespace {

// 정점 문맥 진입점이다(나머지는 픽셀 문맥).
bool IsVertexEntry(IrEntry entry) noexcept {
    return entry == IrEntry::Vertex || entry == IrEntry::VertexPrevious ||
           entry == IrEntry::CustomOutputVertex || entry == IrEntry::CustomOutputVertexPrevious;
}

bool IsTranslucentBlend(BlendMode mode) noexcept {
    return mode != BlendMode::Opaque && mode != BlendMode::Masked;
}

// UE IsTranslucentOnlyBlendMode(Translucent·색 투과 — Rocks에 회색 투과 모드는 없다).
bool IsTranslucentOnlyBlend(BlendMode mode) noexcept {
    return mode == BlendMode::Translucent || mode == BlendMode::TranslucentColoredTransmittance;
}

// SingleLayerWater shading model 비트다(Renderer 14.2절 번호 — RenderData ShadingModel).
constexpr uint32 SingleLayerWaterModels = 1u << static_cast<uint32>(ShadingModel::SingleLayerWater);
// first person custom 출력 이름이다(6.11절 MS2d3 테이블 — UE HasFirstPersonOutput).
constexpr StringView FirstPersonOutputName = "FirstPersonOutput";
constexpr StringView TemporalResponsivenessOutputName = "TemporalResponsivenessOutput";
// 지형 머티리얼 모듈(TerrainMaterialNodes)이 등록하는 이름이다.
constexpr StringView TerrainGrassOutputName = "GrassWeight";
constexpr StringView TerrainPhysicalMaterialOutputName = "PhysicalMaterial";
// RenderTrace 플러그인(RenderTraceMaterialNodes)이 등록하는 이름이다.
constexpr StringView SurfaceTraceOutputName = "RenderTracePhysicalMaterial";
constexpr StringView MotionVectorOffsetOutputName = "MotionVectorWorldOffsetOutput";
// usedSceneTextures 비트 수다(UE UsedSceneTextures u32 — 그 위 id는 사용자 scene texture).
constexpr uint64 SceneTextureMaskBits = 32;

// 문맥 값 테이블 번호다(Extern 즉시값 [0]). 없으면 어떤 번호와도 맞지 않는 값이다.
uint64 ContextValueIndex(StringView name) noexcept {
    const MaterialContextValue* value = FindMaterialContextValue(name);
    return value == nullptr ? NumericLimits<uint64>::Max()
                            : static_cast<uint64>(value - MaterialContextValues().Data());
}

constexpr uint32 SceneTextureBit(SceneTextureId id) noexcept {
    return 1u << static_cast<uint32>(id);
}

// 결과에서 닿는 문맥 값으로 scene texture 사용 집합과 DBuffer 조회 여부를 정한다(8.3절 버전 6 —
// UE SetIsSceneTextureUsed·bUsesSceneDepth·SetIsDBufferTextureLookupUsed). 모듈은 닿는 값만
// 담는다(DCE). 오류: SceneTextureLookup id가 상수가 아님 InvalidArgument(번역 계약 위반).
Result<void> CollectSceneUse(const IrModule& module, MaterialShaderTraits& out) noexcept {
    const uint64 lookupIndex = ContextValueIndex("SceneTextureLookup");
    const uint64 colorIndex = ContextValueIndex("SceneColorAt");
    const uint64 depthIndex = ContextValueIndex("SceneDepthAt");
    const uint64 particleIndex = ContextValueIndex("SphericalParticleOpacity");
    const uint64 dbufferIndex = ContextValueIndex("DBufferTextureLookup");
    // SceneTextureLookup(uv, id, filtered)의 id 피연산자 번호다.
    constexpr uint32 LookupIdOperand = 1;
    out.usedSceneTextures = 0;
    out.usesDBufferLookup = false;
    const Span<const IrValue> values = module.Values();
    for (const IrValue& value : values) {
        if (value.op != IrOp::Extern) {
            continue;
        }

        const uint64 index = value.immediate[0];
        if (index == lookupIndex) {
            if (value.operandCount <= LookupIdOperand ||
                value.operands[LookupIdOperand] >= values.Size() ||
                values[value.operands[LookupIdOperand]].op != IrOp::Constant) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            const uint64 id = values[value.operands[LookupIdOperand]].immediate[0];
            if (id < SceneTextureMaskBits) {
                out.usedSceneTextures |= 1u << static_cast<uint32>(id);
            }
        } else if (index == colorIndex) {
            out.usedSceneTextures |= SceneTextureBit(SceneTextureId::SceneColor);
        } else if (index == depthIndex || index == particleIndex) {
            out.usedSceneTextures |= SceneTextureBit(SceneTextureId::SceneDepth);
        } else if (index == dbufferIndex) {
            out.usesDBufferLookup = true;
        }
    }

    return Result<void>::Success();
}

// 결과에서 닿는 월드 위치 문맥 값이 있는가다(UE WorldPosition의 bUsesVertexPosition —
// HLSLMaterialTranslator.cpp:6278, 광원 함수 atlas 호환 판정).
bool UsesWorldPosition(const IrModule& module) noexcept {
    const uint64 names[] = {ContextValueIndex("WorldPosition"),
                            ContextValueIndex("WorldPositionNoShaderOffsets"),
                            ContextValueIndex("TranslatedWorldPosition"),
                            ContextValueIndex("TranslatedWorldPositionNoShaderOffsets")};
    for (const IrValue& value : module.Values()) {
        if (value.op != IrOp::Extern) {
            continue;
        }

        for (const uint64 name : names) {
            if (value.immediate[0] == name) {
                return true;
            }
        }
    }

    return false;
}

} // namespace

Result<void> MakeMaterialShaderTraits(const MaterialTranslation& translation,
                                      const MaterialTraitsDesc& desc, MaterialQualityLevel quality,
                                      MaterialShaderTraits& out) noexcept {
    if (!translation.succeeded) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const IrModule& module = translation.module;
    const bool translucent = IsTranslucentBlend(desc.blendMode);
    out.domain = desc.domain;
    out.blendMode = desc.blendMode;
    out.twoSided = desc.twoSided;
    out.shadingModels = translation.shadingModels;
    out.surface = translation.surfaceLayout;
    out.translucencyPass =
        translucent ? desc.translucency.pass : TranslucencyPass::AfterDepthOfField;
    out.usesWpo = !detail::IsZeroIrResult(
        module, detail::FindIrResult(module, IrEntry::Vertex, "WorldPositionOffset"));
    out.usesPreviousWpo = !detail::IsZeroIrResult(
        module, detail::FindIrResult(module, IrEntry::VertexPrevious, "WorldPositionOffset"));
    out.usesPdo = !detail::IsZeroIrResult(
        module, detail::FindIrResult(module, IrEntry::PixelDepthOffset, "PixelDepthOffset"));
    out.usesDisplacement =
        detail::FindIrResult(module, IrEntry::Displacement, "Displacement") != nullptr;
    out.usesOpacityMask = desc.blendMode == BlendMode::Masked;
    auto shapeChanges =
        detail::PixelShapeChanges(module, out.usesOpacityMask, out.customOutputs.GetAllocator());
    if (!shapeChanges) {
        return Result<void>::Failure(shapeChanges.Error());
    }

    out.animatesPixelShape = shapeChanges.Value();
    out.usesDistortion = UsesDistortion(desc);
    // 메시 위치를 바꿀 수 있는가다(UE MaterialMayModifyMeshPosition — WPO·PDO·first person 출력).
    // displacement는 Polyte 정점 입력만 움직이므로 셰이더 타입의 조건이 따로
    // 본다(Docs/Design/Polyte 9.6절).
    bool firstPerson = false;
    out.usesTemporalResponsiveness = false;
    out.usesMotionVectorOffset = false;
    // 지형 충돌은 WPO만 있는 머티리얼도 읽는다(높이를 굽는 지형).
    out.usesTerrainGrass = out.usesWpo;
    out.usesSurfaceMaterialTrace = false;
    for (const IrCustomOutput& output : module.CustomOutputs()) {
        firstPerson = firstPerson || output.name == FirstPersonOutputName;
        out.usesTemporalResponsiveness =
            out.usesTemporalResponsiveness || output.name == TemporalResponsivenessOutputName;
        out.usesMotionVectorOffset =
            out.usesMotionVectorOffset || output.name == MotionVectorOffsetOutputName;
        out.usesTerrainGrass = out.usesTerrainGrass || output.name == TerrainGrassOutputName ||
                               output.name == TerrainPhysicalMaterialOutputName;
        out.usesSurfaceMaterialTrace =
            out.usesSurfaceMaterialTrace ||
            (desc.domain == MaterialDomain::Surface && output.name == SurfaceTraceOutputName);
    }

    out.virtualTextureOutputs = translation.virtualTextureOutputMask;
    out.usesVirtualTexture = false;
    for (const IrTexture& texture : module.Textures()) {
        out.usesVirtualTexture =
            out.usesVirtualTexture || texture.kind == IrTextureKind::RuntimeVirtualTexture;
    }

    const bool movesMesh = out.usesWpo || out.usesPdo || firstPerson;
    out.writesVelocity = translucent
                             ? desc.outputTranslucentVelocity
                             : movesMesh || desc.hasPixelAnimation ||
                                   out.usesTemporalResponsiveness || out.usesMotionVectorOffset;
    out.velocityFromDepth = translucent && out.writesVelocity && desc.translucencyVelocityFromDepth;
    // UE ShouldCastDynamicShadows다.
    out.castsShadow = translation.shadingModels != SingleLayerWaterModels &&
                      (!translucent ||
                       (IsTranslucentOnlyBlend(desc.blendMode) && desc.castDynamicShadowAsMasked));
    out.castsRayTracedShadow = desc.domain != MaterialDomain::Surface || desc.castRayTracedShadows;
    out.vertexFeatures = NoMaterialContextFeatures;
    out.pixelFeatures = NoMaterialContextFeatures;
    for (uint32 entry = 0; entry < IrEntryCount; ++entry) {
        const IrEntry item = static_cast<IrEntry>(entry);
        MaterialContextFeatureMask& target =
            IsVertexEntry(item) ? out.vertexFeatures : out.pixelFeatures;
        target |= module.EntryFeatures(item);
    }

    out.minimumTier = module.RequiredTier();
    out.engineDefaultMaterial = desc.engineDefaultMaterial;
    // decal 칸은 쓰는 영역에서만 값이 있다(8.3절 버전 4 — Renderer 30.5절 개정 133).
    out.decalWrites =
        desc.domain == MaterialDomain::DeferredDecal ? translation.decalWrites : uint8{0};
    out.decalResponse =
        desc.domain == MaterialDomain::Surface ? desc.decalResponse : DecalResponse::None;
    out.isSky = desc.domain == MaterialDomain::Surface && desc.isSky;
    out.alwaysEvaluatesWpo = out.usesWpo && desc.alwaysEvaluateWorldPositionOffset;
    out.clearCoatBottomNormal = translation.clearCoatBottomNormal;
    out.irisNormal = translation.irisNormal;
    out.forwardScreenSpaceReflections = translation.forwardScreenSpaceReflections;
    out.contactShadows = translation.contactShadows;
    out.composesTransmittance = translation.composesTransmittance;
    out.translucencyLightingMode = translation.translucencyLightingMode;
    // UE FMaterialResource::IsTranslucencyWritingCustomDepth다.
    out.translucentCustomDepthWrites = translucent && desc.translucentCustomDepthWrites;
    out.responsiveAntialiasing = translucent && desc.responsiveAntialiasing;
    out.frontLayerTranslucency = translucent && desc.frontLayerTranslucency;
    out.hasPixelAnimation =
        desc.domain == MaterialDomain::Surface && !translucent && desc.hasPixelAnimation;
    // UE PostProcessMaterialShaders.usf: tone map 뒤 자리와 tone map 대체의 출력은 장치 색이다.
    const BlendableLocation location = desc.postProcess.location;
    out.postPreExposedOutput = desc.domain == MaterialDomain::PostProcess &&
                               location != BlendableLocation::SceneColorAfterTonemapping &&
                               location != BlendableLocation::ReplacingTonemapper &&
                               desc.blendMode != BlendMode::Modulate &&
                               !desc.postProcess.disablePreExposureScale;
    if (auto collected = CollectSceneUse(module, out); !collected) {
        return collected;
    }

    // 광원 함수 atlas 호환(UE HLSLMaterialTranslator.cpp:1769 — 장면 깊이는 usedSceneTextures의
    // SceneDepth 비트, 장면 텍스처는 나머지 비트, Renderer 32.14.7절 RS9e4)은 LightFunction
    // 영역에서만 값이 있다(8.3절 버전 8).
    out.lightFunctionAtlasCompatible =
        desc.domain == MaterialDomain::LightFunction &&
        (desc.lightFunctionAtlasCompatible ||
         (!UsesWorldPosition(module) && out.usedSceneTextures == 0 &&
          translation.userSceneTextures.IsEmpty() && !translation.manipulatesTexCoords));

    // 품질 칸을 읽지 않은 번역은 수준마다 같은 결과다(8.3절 — 셰이더 집합 id 공유).
    out.quality = (translation.consultedTarget & ToMask(MaterialTargetField::Quality)) != 0
                      ? quality
                      : MaterialQualityLevel::None;
    out.customOutputs.Clear();
    for (const IrCustomOutput& output : module.CustomOutputs()) {
        String text(out.customOutputs.GetAllocator());
        if (auto assigned = text.TryAssign(output.name); !assigned) {
            return assigned;
        }

        if (auto pushed = out.customOutputs.TryPushBack(Move(text)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::material

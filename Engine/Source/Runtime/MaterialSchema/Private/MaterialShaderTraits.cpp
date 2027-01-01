#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Move.h>
#include <Base/NumericLimits.h>
#include <MaterialSchema/MaterialShaderTraits.h>

// 머티리얼 셰이더 특성의 정규 바이트다(Docs/Design/MaterialSystem 8.3절 "정규 바이트").
namespace rocks::material {

namespace {

// 열거 값의 상한(마지막 값)이다 — 해석이 범위 밖 값을 손상으로 본다.
constexpr uint8 LastDomain = static_cast<uint8>(MaterialDomain::UserInterface);
constexpr uint8 LastBlendMode = static_cast<uint8>(BlendMode::TranslucentColoredTransmittance);
constexpr uint8 LastTranslucencyPass = static_cast<uint8>(TranslucencyPass::AfterMotionBlur);
constexpr uint8 LastQuality = static_cast<uint8>(MaterialQualityLevel::None);
constexpr uint8 LastTier = static_cast<uint8>(MaterialCapabilityTier::Sm6);
constexpr uint8 LastSurfaceType = static_cast<uint8>(SurfaceMaterialType::MultipleBsdfs);
constexpr uint8 LastComplexity = static_cast<uint8>(SurfaceComplexity::ComplexSpecial);
constexpr uint8 LastDecalResponse = static_cast<uint8>(DecalResponse::Roughness);
// 이름 하나의 최소 byte(길이 u32)다(원소 수 상한 — 손상된 수가 큰 할당을 일으키지 않게).
constexpr usize NameLengthBytes = sizeof(uint32);

} // namespace

Result<void> WriteMaterialShaderTraits(const MaterialShaderTraits& traits,
                                       Array<uint8>& out) noexcept {
    ByteWriter writer(out);
    writer.WriteLittleEndian<uint32>(MaterialShaderTraitsVersion);
    writer.WriteU8(static_cast<uint8>(traits.domain));
    writer.WriteU8(static_cast<uint8>(traits.blendMode));
    writer.WriteU8(static_cast<uint8>(traits.translucencyPass));
    writer.WriteU8(static_cast<uint8>(traits.quality));
    writer.WriteU8(static_cast<uint8>(traits.minimumTier));
    const bool flags[] = {
        traits.twoSided,        traits.writesVelocity,        traits.castsShadow,
        traits.usesWpo,         traits.usesPreviousWpo,       traits.usesPdo,
        traits.usesOpacityMask, traits.engineDefaultMaterial, traits.usesDistortion};
    for (bool flag : flags) {
        writer.WriteU8(flag ? 1 : 0);
    }

    writer.WriteLittleEndian<uint32>(traits.shadingModels);
    writer.WriteLittleEndian<uint32>(traits.vertexFeatures);
    writer.WriteLittleEndian<uint32>(traits.pixelFeatures);
    writer.WriteU8(static_cast<uint8>(traits.surface.materialType));
    writer.WriteU8(static_cast<uint8>(traits.surface.complexity));
    writer.WriteU8(traits.surface.closureCount);
    writer.WriteU8(traits.surface.uintPerPixel);
    writer.WriteLittleEndian<uint16>(traits.surface.features);
    writer.WriteU8(traits.surface.simplified ? 1 : 0);
    writer.WriteLittleEndian<uint32>(traits.surface.layeredShadingModels);
    writer.WriteU8(traits.decalWrites);
    writer.WriteU8(static_cast<uint8>(traits.decalResponse));
    writer.WriteU8(traits.clearCoatBottomNormal ? 1 : 0);
    writer.WriteU8(traits.irisNormal ? 1 : 0);
    writer.WriteLittleEndian<uint32>(traits.usedSceneTextures);
    writer.WriteU8(traits.usesDBufferLookup ? 1 : 0);
    writer.WriteU8(traits.lightFunctionAtlasCompatible ? 1 : 0);
    writer.WriteU8(static_cast<uint8>(traits.forwardScreenSpaceReflections));
    writer.WriteU8(traits.contactShadows ? 1 : 0);
    writer.WriteU8(static_cast<uint8>(traits.translucencyLightingMode));
    writer.WriteU8(traits.translucentCustomDepthWrites ? 1 : 0);
    writer.WriteU8(traits.postPreExposedOutput ? 1 : 0);
    writer.WriteU8(traits.isSky ? 1 : 0);
    writer.WriteU8(traits.alwaysEvaluatesWpo ? 1 : 0);
    writer.WriteU8(traits.responsiveAntialiasing ? 1 : 0);
    writer.WriteU8(traits.hasPixelAnimation ? 1 : 0);
    writer.WriteU8(traits.velocityFromDepth ? 1 : 0);
    writer.WriteU8(traits.usesTemporalResponsiveness ? 1 : 0);
    writer.WriteU8(traits.usesMotionVectorOffset ? 1 : 0);
    writer.WriteU8(traits.frontLayerTranslucency ? 1 : 0);
    writer.WriteU8(traits.composesTransmittance ? 1 : 0);
    writer.WriteU8(traits.usesTerrainGrass ? 1 : 0);
    writer.WriteU8(traits.usesDisplacement ? 1 : 0);
    writer.WriteU8(traits.castsRayTracedShadow ? 1 : 0);
    writer.WriteU8(traits.virtualTextureOutputs);
    writer.WriteU8(traits.usesVirtualTexture ? 1 : 0);
    writer.WriteU8(traits.usesSurfaceMaterialTrace ? 1 : 0);
    writer.WriteU8(traits.animatesPixelShape ? 1 : 0);
    if (traits.customOutputs.Size() > NumericLimits<uint32>::Max()) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    writer.WriteLittleEndian<uint32>(static_cast<uint32>(traits.customOutputs.Size()));
    for (const String& name : traits.customOutputs) {
        if (name.ByteCount() > NumericLimits<uint32>::Max()) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        writer.WriteLittleEndian<uint32>(static_cast<uint32>(name.ByteCount()));
        writer.WriteBytes(
            Span<const uint8>(reinterpret_cast<const uint8*>(name.Data()), name.ByteCount()));
    }

    return writer.Status();
}

namespace {

// 고정 부분(이름 수까지)을 읽는다. 위반이면 false다(할당하지 않는다).
bool ReadFixedHead(ByteReader& reader, MaterialShaderTraitsFixed& out) noexcept {
    const uint32 version = reader.ReadLittleEndian<uint32>();
    const uint8 domain = reader.ReadU8();
    const uint8 blend = reader.ReadU8();
    const uint8 pass = reader.ReadU8();
    const uint8 quality = reader.ReadU8();
    const uint8 tier = reader.ReadU8();
    bool* const flags[] = {&out.twoSided,        &out.writesVelocity,        &out.castsShadow,
                           &out.usesWpo,         &out.usesPreviousWpo,       &out.usesPdo,
                           &out.usesOpacityMask, &out.engineDefaultMaterial, &out.usesDistortion};
    for (bool* flag : flags) {
        const uint8 value = reader.ReadU8();
        if (value > 1) {
            return false;
        }

        *flag = value == 1;
    }

    out.shadingModels = reader.ReadLittleEndian<uint32>();
    out.vertexFeatures = reader.ReadLittleEndian<uint32>();
    out.pixelFeatures = reader.ReadLittleEndian<uint32>();
    const uint8 surfaceType = reader.ReadU8();
    const uint8 complexity = reader.ReadU8();
    out.surface.closureCount = reader.ReadU8();
    out.surface.uintPerPixel = reader.ReadU8();
    out.surface.features = reader.ReadLittleEndian<uint16>();
    const uint8 simplified = reader.ReadU8();
    out.surface.layeredShadingModels = reader.ReadLittleEndian<uint32>();
    out.decalWrites = reader.ReadU8();
    const uint8 decalResponse = reader.ReadU8();
    const uint8 clearCoatBottomNormal = reader.ReadU8();
    const uint8 irisNormal = reader.ReadU8();
    out.usedSceneTextures = reader.ReadLittleEndian<uint32>();
    const uint8 usesDBufferLookup = reader.ReadU8();
    const uint8 lightFunctionAtlasCompatible = reader.ReadU8();
    const uint8 forwardScreenSpaceReflections = reader.ReadU8();
    const uint8 contactShadows = reader.ReadU8();
    const uint8 translucencyLightingMode = reader.ReadU8();
    const uint8 translucentCustomDepthWrites = reader.ReadU8();
    const uint8 postPreExposedOutput = reader.ReadU8();
    const uint8 isSky = reader.ReadU8();
    const uint8 alwaysEvaluatesWpo = reader.ReadU8();
    const uint8 responsiveAntialiasing = reader.ReadU8();
    const uint8 hasPixelAnimation = reader.ReadU8();
    const uint8 velocityFromDepth = reader.ReadU8();
    const uint8 usesTemporalResponsiveness = reader.ReadU8();
    const uint8 usesMotionVectorOffset = reader.ReadU8();
    const uint8 frontLayerTranslucency = reader.ReadU8();
    const uint8 composesTransmittance = reader.ReadU8();
    const uint8 usesTerrainGrass = reader.ReadU8();
    const uint8 usesDisplacement = reader.ReadU8();
    const uint8 castsRayTracedShadow = reader.ReadU8();
    out.virtualTextureOutputs = reader.ReadU8();
    const uint8 usesVirtualTexture = reader.ReadU8();
    const uint8 usesSurfaceMaterialTrace = reader.ReadU8();
    const uint8 animatesPixelShape = reader.ReadU8();
    out.customOutputCount = reader.ReadLittleEndian<uint32>();
    if (reader.Failed() || version != MaterialShaderTraitsVersion || domain > LastDomain ||
        blend > LastBlendMode || pass > LastTranslucencyPass || quality > LastQuality ||
        tier > LastTier || surfaceType > LastSurfaceType || complexity > LastComplexity ||
        out.surface.closureCount == 0 || (out.surface.features & ~SurfaceFeatureMask) != 0 ||
        simplified > 1 || out.surface.layeredShadingModels >= (1u << MaxShadingModelCount) ||
        (out.decalWrites & ~MaterialDecalWriteMask) != 0 || decalResponse > LastDecalResponse ||
        clearCoatBottomNormal > 1 || irisNormal > 1 || usesDBufferLookup > 1 ||
        lightFunctionAtlasCompatible > 1 ||
        forwardScreenSpaceReflections > LastForwardScreenSpaceReflectionUse || contactShadows > 1 ||
        translucencyLightingMode > LastTranslucencyLightingMode ||
        translucentCustomDepthWrites > 1 || postPreExposedOutput > 1 || isSky > 1 ||
        alwaysEvaluatesWpo > 1 || responsiveAntialiasing > 1 || hasPixelAnimation > 1 ||
        velocityFromDepth > 1 || usesTemporalResponsiveness > 1 || usesMotionVectorOffset > 1 ||
        frontLayerTranslucency > 1 || composesTransmittance > 1 || usesTerrainGrass > 1 ||
        usesDisplacement > 1 || castsRayTracedShadow > 1 || usesVirtualTexture > 1 ||
        usesSurfaceMaterialTrace > 1 || animatesPixelShape > 1 ||
        out.customOutputCount > reader.Remaining() / NameLengthBytes) {
        return false;
    }

    out.decalResponse = static_cast<DecalResponse>(decalResponse);
    out.clearCoatBottomNormal = clearCoatBottomNormal == 1;
    out.irisNormal = irisNormal == 1;
    out.usesDBufferLookup = usesDBufferLookup == 1;
    out.lightFunctionAtlasCompatible = lightFunctionAtlasCompatible == 1;
    out.forwardScreenSpaceReflections =
        static_cast<ForwardScreenSpaceReflectionUse>(forwardScreenSpaceReflections);
    out.contactShadows = contactShadows == 1;
    out.translucencyLightingMode = static_cast<TranslucencyLightingMode>(translucencyLightingMode);
    out.translucentCustomDepthWrites = translucentCustomDepthWrites == 1;
    out.postPreExposedOutput = postPreExposedOutput == 1;
    out.isSky = isSky == 1;
    out.alwaysEvaluatesWpo = alwaysEvaluatesWpo == 1;
    out.responsiveAntialiasing = responsiveAntialiasing == 1;
    out.hasPixelAnimation = hasPixelAnimation == 1;
    out.velocityFromDepth = velocityFromDepth == 1;
    out.usesTemporalResponsiveness = usesTemporalResponsiveness == 1;
    out.usesMotionVectorOffset = usesMotionVectorOffset == 1;
    out.frontLayerTranslucency = frontLayerTranslucency == 1;
    out.composesTransmittance = composesTransmittance == 1;
    out.usesTerrainGrass = usesTerrainGrass == 1;
    out.usesDisplacement = usesDisplacement == 1;
    out.castsRayTracedShadow = castsRayTracedShadow == 1;
    out.usesVirtualTexture = usesVirtualTexture == 1;
    out.usesSurfaceMaterialTrace = usesSurfaceMaterialTrace == 1;
    out.animatesPixelShape = animatesPixelShape == 1;
    out.surface.materialType = static_cast<SurfaceMaterialType>(surfaceType);
    out.surface.complexity = static_cast<SurfaceComplexity>(complexity);
    out.surface.simplified = simplified == 1;

    out.domain = static_cast<MaterialDomain>(domain);
    out.blendMode = static_cast<BlendMode>(blend);
    out.translucencyPass = static_cast<TranslucencyPass>(pass);
    out.quality = static_cast<MaterialQualityLevel>(quality);
    out.minimumTier = static_cast<MaterialCapabilityTier>(tier);
    return true;
}

} // namespace

Result<void> ReadMaterialShaderTraitsFixed(Span<const uint8> bytes, MaterialShaderTraitsFixed& out,
                                           usize& consumed) noexcept {
    ByteReader reader(bytes);
    if (!ReadFixedHead(reader, out)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    // 이름은 길이만 검사하고 건너뛴다(할당 없음).
    for (uint32 index = 0; index < out.customOutputCount; ++index) {
        const uint32 length = reader.ReadLittleEndian<uint32>();
        (void)reader.Take(length);
        if (reader.Failed()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    consumed = reader.Position();
    return Result<void>::Success();
}

Result<void> ReadMaterialShaderTraits(Span<const uint8> bytes, MaterialShaderTraits& out,
                                      usize& consumed) noexcept {
    ByteReader reader(bytes);
    MaterialShaderTraitsFixed fixed;
    if (!ReadFixedHead(reader, fixed)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    out.domain = fixed.domain;
    out.blendMode = fixed.blendMode;
    out.twoSided = fixed.twoSided;
    out.shadingModels = fixed.shadingModels;
    out.translucencyPass = fixed.translucencyPass;
    out.writesVelocity = fixed.writesVelocity;
    out.castsShadow = fixed.castsShadow;
    out.usesWpo = fixed.usesWpo;
    out.usesPreviousWpo = fixed.usesPreviousWpo;
    out.usesPdo = fixed.usesPdo;
    out.usesOpacityMask = fixed.usesOpacityMask;
    out.usesDistortion = fixed.usesDistortion;
    out.vertexFeatures = fixed.vertexFeatures;
    out.pixelFeatures = fixed.pixelFeatures;
    out.minimumTier = fixed.minimumTier;
    out.engineDefaultMaterial = fixed.engineDefaultMaterial;
    out.quality = fixed.quality;
    out.surface = fixed.surface;
    out.decalWrites = fixed.decalWrites;
    out.decalResponse = fixed.decalResponse;
    out.clearCoatBottomNormal = fixed.clearCoatBottomNormal;
    out.irisNormal = fixed.irisNormal;
    out.usedSceneTextures = fixed.usedSceneTextures;
    out.usesDBufferLookup = fixed.usesDBufferLookup;
    out.lightFunctionAtlasCompatible = fixed.lightFunctionAtlasCompatible;
    out.forwardScreenSpaceReflections = fixed.forwardScreenSpaceReflections;
    out.contactShadows = fixed.contactShadows;
    out.translucencyLightingMode = fixed.translucencyLightingMode;
    out.translucentCustomDepthWrites = fixed.translucentCustomDepthWrites;
    out.postPreExposedOutput = fixed.postPreExposedOutput;
    out.isSky = fixed.isSky;
    out.alwaysEvaluatesWpo = fixed.alwaysEvaluatesWpo;
    out.responsiveAntialiasing = fixed.responsiveAntialiasing;
    out.hasPixelAnimation = fixed.hasPixelAnimation;
    out.velocityFromDepth = fixed.velocityFromDepth;
    out.usesTemporalResponsiveness = fixed.usesTemporalResponsiveness;
    out.usesMotionVectorOffset = fixed.usesMotionVectorOffset;
    out.frontLayerTranslucency = fixed.frontLayerTranslucency;
    out.composesTransmittance = fixed.composesTransmittance;
    out.usesTerrainGrass = fixed.usesTerrainGrass;
    out.usesDisplacement = fixed.usesDisplacement;
    out.castsRayTracedShadow = fixed.castsRayTracedShadow;
    out.virtualTextureOutputs = fixed.virtualTextureOutputs;
    out.usesVirtualTexture = fixed.usesVirtualTexture;
    out.usesSurfaceMaterialTrace = fixed.usesSurfaceMaterialTrace;
    out.animatesPixelShape = fixed.animatesPixelShape;
    out.customOutputs.Clear();
    for (uint32 index = 0; index < fixed.customOutputCount; ++index) {
        const uint32 length = reader.ReadLittleEndian<uint32>();
        const Span<const uint8> text = reader.Take(length);
        if (reader.Failed()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        String name(out.customOutputs.GetAllocator());
        if (auto assigned =
                name.TryAssign(StringView(reinterpret_cast<const char*>(text.Data()), text.Size()));
            !assigned) {
            return assigned;
        }

        if (auto pushed = out.customOutputs.TryPushBack(Move(name)); !pushed) {
            return pushed;
        }
    }

    consumed = reader.Position();
    return Result<void>::Success();
}

} // namespace rocks::material

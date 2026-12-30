#include <Renderer/SceneSupply.h>

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>
#include <Platform/PlatformMath.h>
#include <Shared/ShadingModelDefinitions.h>
#include <Shared/SceneSupplyLayout.h>

// 반투명 pass scene 공급의 CPU 기준이다(Docs/Design/Renderer 28.7절 RS5f).
namespace rocks::render {

static_assert(SceneTextureIdSceneDepth == static_cast<uint32>(material::SceneTextureId::SceneDepth),
              "shader scene depth id matches the material schema");
static_assert(SceneTextureIdSeparateTranslucency ==
                  static_cast<uint32>(material::SceneTextureId::SeparateTranslucency),
              "shader separate translucency id matches the material schema");
static_assert(SceneTextureIdCustomDepth ==
                  static_cast<uint32>(material::SceneTextureId::CustomDepth),
              "shader custom depth id matches the material schema");
static_assert(SceneTextureIdAmbientOcclusion ==
                  static_cast<uint32>(material::SceneTextureId::AmbientOcclusion),
              "shader ambient occlusion id matches the material schema");
static_assert(SceneTextureIdCustomStencil ==
                  static_cast<uint32>(material::SceneTextureId::CustomStencil),
              "shader custom stencil id matches the material schema");
static_assert(SceneTextureIdDiffuseColor ==
                  static_cast<uint32>(material::SceneTextureId::DiffuseColor),
              "shader scene texture id matches the material schema");
static_assert(SceneTextureIdSpecularColor ==
                  static_cast<uint32>(material::SceneTextureId::SpecularColor),
              "shader scene texture id matches the material schema");
static_assert(SceneTextureIdSubsurfaceColor ==
                  static_cast<uint32>(material::SceneTextureId::SubsurfaceColor),
              "shader scene texture id matches the material schema");
static_assert(SceneTextureIdBaseColor == static_cast<uint32>(material::SceneTextureId::BaseColor),
              "shader scene texture id matches the material schema");
static_assert(SceneTextureIdSpecular == static_cast<uint32>(material::SceneTextureId::Specular),
              "shader scene texture id matches the material schema");
static_assert(SceneTextureIdMetallic == static_cast<uint32>(material::SceneTextureId::Metallic),
              "shader scene texture id matches the material schema");
static_assert(SceneTextureIdWorldNormal ==
                  static_cast<uint32>(material::SceneTextureId::WorldNormal),
              "shader scene texture id matches the material schema");
static_assert(SceneTextureIdOpacity == static_cast<uint32>(material::SceneTextureId::Opacity),
              "shader scene texture id matches the material schema");
static_assert(SceneTextureIdRoughness == static_cast<uint32>(material::SceneTextureId::Roughness),
              "shader scene texture id matches the material schema");
static_assert(SceneTextureIdMaterialAO == static_cast<uint32>(material::SceneTextureId::MaterialAO),
              "shader scene texture id matches the material schema");
static_assert(SceneTextureIdDecalMask == static_cast<uint32>(material::SceneTextureId::DecalMask),
              "shader scene texture id matches the material schema");
static_assert(SceneTextureIdShadingModelColor ==
                  static_cast<uint32>(material::SceneTextureId::ShadingModelColor),
              "shader scene texture id matches the material schema");
static_assert(SceneTextureIdShadingModelId ==
                  static_cast<uint32>(material::SceneTextureId::ShadingModelID),
              "shader scene texture id matches the material schema");
static_assert(SceneTextureIdStoredBaseColor ==
                  static_cast<uint32>(material::SceneTextureId::StoredBaseColor),
              "shader scene texture id matches the material schema");
static_assert(SceneTextureIdStoredSpecular ==
                  static_cast<uint32>(material::SceneTextureId::StoredSpecular),
              "shader scene texture id matches the material schema");
static_assert(SceneTextureIdVelocity == static_cast<uint32>(material::SceneTextureId::Velocity),
              "shader scene texture id matches the material schema");
static_assert(SceneTextureIdWorldTangent ==
                  static_cast<uint32>(material::SceneTextureId::WorldTangent),
              "shader scene texture id matches the material schema");
static_assert(SceneTextureIdAnisotropy == static_cast<uint32>(material::SceneTextureId::Anisotropy),
              "shader scene texture id matches the material schema");
static_assert(SceneTextureIdIsFirstPerson ==
                  static_cast<uint32>(material::SceneTextureId::IsFirstPerson),
              "shader scene texture id matches the material schema");

namespace {

double SceneSupplySaturate(double value) noexcept {
    return math::Clamp(value, 0.0, 1.0);
}

double SceneSupplyEncodeChannel(double value) noexcept {
    const double scaled =
        (value > 0.0 ? value : 0.0) * static_cast<double>(SceneColorCopyEncodeScale);
    return SceneSupplySaturate(
        platform::PlatformMath::Pow(scaled, static_cast<double>(SceneColorCopyEncodeExponent)));
}

double SceneSupplyDecodeChannel(double value, double oneOverPreExposure) noexcept {
    return platform::PlatformMath::Pow(value, static_cast<double>(SceneColorCopyDecodeExponent)) *
           static_cast<double>(SceneColorCopyDecodeScale) * oneOverPreExposure;
}

// GBuffer 렌더 타깃 단계의 최댓값이다(RGB10A2 rgb·alpha, RGBA8).
constexpr double SceneGBufferUnorm10Max = 1023.0;
constexpr double SceneGBufferUnorm2Max = 3.0;
constexpr double SceneGBufferUnorm8Max = 255.0;
constexpr uint32 SceneGBufferGreenShift = 10;
constexpr uint32 SceneGBufferBlueShift = 20;
constexpr uint32 SceneGBufferAlphaShift = 30;
constexpr uint32 SceneGBufferUnorm10Mask = 0x3FFu;
// B.a의 shading model 배율과 mask다(셰이더 GBufferShadingModelScale·Mask — UE
// DecodeShadingModelId).
constexpr double SceneGBufferShadingModelScale = 255.0;
constexpr uint32 SceneGBufferShadingModelMask = 0xFu;
// DBuffer 조회 색인(UE DBufferTextureIndex — 노드 DecalBufferTextureId A·B·C)과 B 법선 해독(UE
// DecodeDBufferData — 128/255가 0)이다.
constexpr uint32 SceneDBufferIndexColor = 0;
constexpr uint32 SceneDBufferIndexNormal = 1;
constexpr uint32 SceneDBufferIndexRoughness = 2;
constexpr double SceneDBufferNormalScale = 2.0;
constexpr double SceneDBufferNormalBias = 256.0 / 255.0;

Vec4d SceneSupplySplat(double value) noexcept {
    return Vec4d(value, value, value, value);
}

bool SceneSupplyInMask(uint32 mask, uint32 bit) noexcept {
    return bit < 32u && (mask & (1u << bit)) != 0u;
}

} // namespace

Vec4d EncodeSceneColorCopy(const Vec4d& sceneColor) noexcept {
    return Vec4d(SceneSupplyEncodeChannel(sceneColor.x), SceneSupplyEncodeChannel(sceneColor.y),
                 SceneSupplyEncodeChannel(sceneColor.z), SceneSupplySaturate(sceneColor.w));
}

Vec4d DecodeSceneColorCopy(const Vec4d& encoded, double oneOverPreExposure) noexcept {
    return Vec4d(SceneSupplyDecodeChannel(encoded.x, oneOverPreExposure),
                 SceneSupplyDecodeChannel(encoded.y, oneOverPreExposure),
                 SceneSupplyDecodeChannel(encoded.z, oneOverPreExposure), encoded.w);
}

Vec4d SceneScreenPositionScaleBias(const SceneSupplyView& view) noexcept {
    return Vec4d(view.renderSize.x / view.bufferSize.x * 0.5,
                 -view.renderSize.y / view.bufferSize.y * 0.5,
                 (view.renderSize.y * 0.5 + view.viewRectMin.y) / view.bufferSize.y,
                 (view.renderSize.x * 0.5 + view.viewRectMin.x) / view.bufferSize.x);
}

Vec4d SceneBufferBilinearUvMinMax(const SceneSupplyView& view) noexcept {
    return Vec4d((view.viewRectMin.x + 0.5) / view.bufferSize.x,
                 (view.viewRectMin.y + 0.5) / view.bufferSize.y,
                 (view.viewRectMin.x + view.renderSize.x - 0.5) / view.bufferSize.x,
                 (view.viewRectMin.y + view.renderSize.y - 0.5) / view.bufferSize.y);
}

Vec2d SceneScreenAlignedUv(const Vec4d& clipPosition, const SceneSupplyView& view) noexcept {
    const Vec4d scaleBias = SceneScreenPositionScaleBias(view);
    return Vec2d(clipPosition.x / clipPosition.w * scaleBias.x + scaleBias.w,
                 clipPosition.y / clipPosition.w * scaleBias.y + scaleBias.z);
}

Vec2d SceneScreenUvFromOffsetFraction(const Vec4d& clipPosition, const Vec2d& offsetFraction,
                                      const SceneSupplyView& view) noexcept {
    const Vec4d scaleBias = SceneScreenPositionScaleBias(view);
    const double limit = static_cast<double>(SceneScreenUvOffsetNdcLimit);
    const double ndcX =
        math::Clamp(clipPosition.x / clipPosition.w +
                        offsetFraction.x * static_cast<double>(SceneScreenUvOffsetNdcScaleX),
                    -limit, limit);
    const double ndcY =
        math::Clamp(clipPosition.y / clipPosition.w +
                        offsetFraction.y * static_cast<double>(SceneScreenUvOffsetNdcScaleY),
                    -limit, limit);
    return Vec2d(ndcX * scaleBias.x + scaleBias.w, ndcY * scaleBias.y + scaleBias.z);
}

Vec2d SceneViewportUvToBufferUv(const Vec2d& viewportUv, const SceneSupplyView& view) noexcept {
    return Vec2d((viewportUv.x * view.renderSize.x + view.viewRectMin.x) / view.bufferSize.x,
                 (viewportUv.y * view.renderSize.y + view.viewRectMin.y) / view.bufferSize.y);
}

Vec2d SceneClampToBufferBilinear(const Vec2d& bufferUv, const SceneSupplyView& view) noexcept {
    const Vec4d bounds = SceneBufferBilinearUvMinMax(view);
    return Vec2d(math::Clamp(bufferUv.x, bounds.x, bounds.z),
                 math::Clamp(bufferUv.y, bounds.y, bounds.w));
}

Vec2d SceneSvPositionToBufferUv(const Vec2d& svPosition, const SceneSupplyView& view) noexcept {
    return Vec2d(svPosition.x / view.bufferSize.x, svPosition.y / view.bufferSize.y);
}

IntVec2 ScenePointTexel(const Vec2d& bufferUv, IntVec2 size) noexcept {
    const auto axis = [](double uv, int32 extent) noexcept {
        const double texel = math::Floor(uv * static_cast<double>(extent));
        return static_cast<int32>(math::Clamp(texel, 0.0, static_cast<double>(extent - 1)));
    };
    return IntVec2(axis(bufferUv.x, size.x), axis(bufferUv.y, size.y));
}

SceneGBufferSample SceneGBufferSampleOf(const GBufferTexels& texels, bool bakedLighting) noexcept {
    SceneGBufferSample sample;
    sample.bakedLighting = bakedLighting;
    sample.a =
        Vec4d(static_cast<double>(texels.a & SceneGBufferUnorm10Mask) / SceneGBufferUnorm10Max,
              static_cast<double>((texels.a >> SceneGBufferGreenShift) & SceneGBufferUnorm10Mask) /
                  SceneGBufferUnorm10Max,
              static_cast<double>((texels.a >> SceneGBufferBlueShift) & SceneGBufferUnorm10Mask) /
                  SceneGBufferUnorm10Max,
              static_cast<double>(texels.a >> SceneGBufferAlphaShift) / SceneGBufferUnorm2Max);
    const auto bytes = [](const uint8(&channels)[4]) noexcept {
        return Vec4d(static_cast<double>(channels[0]) / SceneGBufferUnorm8Max,
                     static_cast<double>(channels[1]) / SceneGBufferUnorm8Max,
                     static_cast<double>(channels[2]) / SceneGBufferUnorm8Max,
                     static_cast<double>(channels[3]) / SceneGBufferUnorm8Max);
    };
    sample.b = bytes(texels.b);
    // C는 sRGB 형식이다: Load가 rgb를 선형으로 해독하고 alpha는 그대로다.
    const LinearColor color =
        LinearColor::FromSRGB(Color(texels.c[0], texels.c[1], texels.c[2], texels.c[3]));
    sample.c = Vec4d(static_cast<double>(color.r), static_cast<double>(color.g),
                     static_cast<double>(color.b),
                     static_cast<double>(texels.c[3]) / SceneGBufferUnorm8Max);
    sample.d = bytes(texels.d);
    return sample;
}

Vec3d SceneShadingModelColor(uint32 shadingModel) noexcept {
    if (shadingModel >= SceneShadingModelColorCount) {
        return Vec3d(1.0, 1.0, 1.0);
    }

    const float (&row)[3] = SceneShadingModelColors[shadingModel];
    return Vec3d(static_cast<double>(row[0]), static_cast<double>(row[1]),
                 static_cast<double>(row[2]));
}

bool SceneTextureIdReadsGBuffer(uint32 sceneTextureId) noexcept {
    return SceneSupplyInMask(SceneTextureGBufferMask, sceneTextureId);
}

bool SceneDepthReadNeedsCopy(graphics::Backend backend, bool sameTexture) noexcept {
    return sameTexture && backend == graphics::Backend::OpenGL;
}

Vec3d SceneGeometricNormal(const Vec2d& svPosition, const SceneDepthNeighborhood& depths,
                           const Mat4d& clipToTranslatedWorld,
                           const SceneSupplyView& view) noexcept {
    const auto worldAt = [&](double x, double y, double deviceZ) noexcept {
        const double u = (x - view.viewRectMin.x) / view.renderSize.x;
        const double v = (y - view.viewRectMin.y) / view.renderSize.y;
        const Vec4d world = clipToTranslatedWorld.TransformVector4(
            Vec4d(u * 2.0 - 1.0, 1.0 - v * 2.0, deviceZ, 1.0));
        return Vec3d(world.x / world.w, world.y / world.w, world.z / world.w);
    };
    const auto deltaOf = [&](double before, bool hasBefore, double after, bool hasAfter) noexcept {
        const double beforeDelta = depths.center - before;
        const double afterDelta = after - depths.center;
        const bool usesAfter =
            hasAfter && (!hasBefore || math::Abs(afterDelta) < math::Abs(beforeDelta));
        return usesAfter ? afterDelta : beforeDelta;
    };
    const Vec3d origin = worldAt(svPosition.x, svPosition.y, depths.center);
    const double rightZ =
        depths.center + deltaOf(depths.left, depths.hasLeft, depths.right, depths.hasRight);
    const double downZ =
        depths.center + deltaOf(depths.up, depths.hasUp, depths.down, depths.hasDown);
    const Vec3d right = worldAt(svPosition.x + 1.0, svPosition.y, rightZ) - origin;
    const Vec3d down = worldAt(svPosition.x, svPosition.y + 1.0, downZ) - origin;
    return Cross(right, down).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
}

bool SceneTexturesReadGBuffer(uint32 usedSceneTextures) noexcept {
    return (usedSceneTextures & SceneTextureGBufferMask) != 0u;
}

bool SceneTexturesReadAmbientOcclusion(uint32 usedSceneTextures) noexcept {
    return SceneSupplyInMask(usedSceneTextures, SceneTextureIdAmbientOcclusion);
}

bool SceneTexturesReadCustomDepth(uint32 usedSceneTextures) noexcept {
    return SceneSupplyInMask(usedSceneTextures, SceneTextureIdCustomDepth);
}

bool SceneTexturesReadCustomStencil(uint32 usedSceneTextures) noexcept {
    return SceneSupplyInMask(usedSceneTextures, SceneTextureIdCustomStencil);
}

Vec4d SceneGBufferLookupValue(uint32 sceneTextureId, const SceneGBufferSample& sample) noexcept {
    const Vec3d normal(sample.a.x * 2.0 - 1.0, sample.a.y * 2.0 - 1.0, sample.a.z * 2.0 - 1.0);
    const uint32 shadingModel =
        static_cast<uint32>(math::Round(sample.b.w * SceneGBufferShadingModelScale)) &
        SceneGBufferShadingModelMask;
    const double storedSpecular = sample.b.y;
    const Vec3d baseColor(sample.c.x, sample.c.y, sample.c.z);
    // UE IsEyeModel이면 metallic 0이다(Stored 값은 그 전 — DeferredShadingCommon.ush:1127–1137).
    const double metallic = shadingModel == SHADINGMODEL_EYE ? 0.0 : sample.b.x;
    const double specular = storedSpecular;
    const double roughness = sample.b.z;
    const double gbufferAo = sample.bakedLighting ? 1.0 : sample.c.w;
    const Vec4d customData = SceneSupplyInMask(SHADINGMODEL_CUSTOM_DATA_MASK, shadingModel)
                                 ? sample.d
                                 : Vec4d(0.0, 0.0, 0.0, 0.0);
    const double dielectric = static_cast<double>(SceneGBufferDielectricF0Scale) * specular;
    const Vec3d specularColor(dielectric + (baseColor.x - dielectric) * metallic,
                              dielectric + (baseColor.y - dielectric) * metallic,
                              dielectric + (baseColor.z - dielectric) * metallic);
    const Vec3d diffuseColor(baseColor.x - baseColor.x * metallic,
                             baseColor.y - baseColor.y * metallic,
                             baseColor.z - baseColor.z * metallic);

    switch (sceneTextureId) {
    case SceneTextureIdDiffuseColor:
        return Vec4d(diffuseColor.x, diffuseColor.y, diffuseColor.z, 0.0);
    case SceneTextureIdSpecularColor:
        return Vec4d(specularColor.x, specularColor.y, specularColor.z, 0.0);
    case SceneTextureIdSubsurfaceColor:
        if (SceneSupplyInMask(SceneSubsurfaceModelMask, shadingModel)) {
            return Vec4d(customData.x * customData.x, customData.y * customData.y,
                         customData.z * customData.z, customData.w);
        }

        return customData;
    case SceneTextureIdBaseColor:
        return Vec4d(baseColor.x, baseColor.y, baseColor.z, 0.0);
    case SceneTextureIdSpecular:
        return SceneSupplySplat(specular);
    case SceneTextureIdMetallic:
        return SceneSupplySplat(metallic);
    case SceneTextureIdWorldNormal:
        return Vec4d(normal.x, normal.y, normal.z, 0.0);
    case SceneTextureIdOpacity:
        return SceneSupplySplat(customData.w);
    case SceneTextureIdRoughness:
        return SceneSupplySplat(roughness);
    case SceneTextureIdMaterialAO:
        return SceneSupplySplat(gbufferAo);
    case SceneTextureIdShadingModelColor: {
        const Vec3d color = SceneShadingModelColor(shadingModel);
        return Vec4d(color.x, color.y, color.z, 1.0);
    }
    case SceneTextureIdShadingModelId:
        return Vec4d(static_cast<double>(shadingModel), 0.0, 0.0, 0.0);
    case SceneTextureIdStoredBaseColor:
        return Vec4d(baseColor.x, baseColor.y, baseColor.z, 0.0);
    case SceneTextureIdStoredSpecular:
        return Vec4d(storedSpecular, storedSpecular, storedSpecular, 0.0);
    default:
        // WorldTangent·Anisotropy(GBuffer F 없음)·IsFirstPerson(선택 출력 mask
        // 없음)·DecalMask·Velocity는 0이다(28.7.1절).
        return Vec4d(0.0, 0.0, 0.0, 0.0);
    }
}

Vec4d SceneTextureLookupValue(uint32 sceneTextureId,
                              const SceneTextureLookupInputs& inputs) noexcept {
    if (sceneTextureId == SceneTextureIdSceneDepth) {
        return SceneSupplySplat(inputs.sceneDepth);
    }

    if (sceneTextureId == SceneTextureIdCustomDepth) {
        return SceneSupplySplat(inputs.customDepth);
    }

    if (sceneTextureId == SceneTextureIdCustomStencil) {
        return SceneSupplySplat(inputs.customStencil);
    }

    if (sceneTextureId == SceneTextureIdAmbientOcclusion) {
        return SceneSupplySplat(inputs.ambientOcclusion);
    }

    if (sceneTextureId == SceneTextureIdSeparateTranslucency) {
        return SceneSupplySplat(1.0);
    }

    if (SceneTextureIdReadsGBuffer(sceneTextureId)) {
        return SceneGBufferLookupValue(sceneTextureId, inputs.gbuffer);
    }

    return Vec4d(0.0, 0.0, 0.0, 0.0);
}

SceneDBufferSample SceneDBufferSampleOf(const SceneDBufferTexels& texels) noexcept {
    const auto bytes = [](const uint8(&channels)[4]) noexcept {
        return Vec4d(static_cast<double>(channels[0]) / SceneGBufferUnorm8Max,
                     static_cast<double>(channels[1]) / SceneGBufferUnorm8Max,
                     static_cast<double>(channels[2]) / SceneGBufferUnorm8Max,
                     static_cast<double>(channels[3]) / SceneGBufferUnorm8Max);
    };
    SceneDBufferSample sample;
    // A는 sRGB 형식이다: Load가 rgb를 선형으로 해독하고 alpha는 그대로다.
    const LinearColor color =
        LinearColor::FromSRGB(Color(texels.a[0], texels.a[1], texels.a[2], texels.a[3]));
    sample.a = Vec4d(static_cast<double>(color.r), static_cast<double>(color.g),
                     static_cast<double>(color.b),
                     static_cast<double>(texels.a[3]) / SceneGBufferUnorm8Max);
    sample.b = bytes(texels.b);
    sample.c = bytes(texels.c);
    return sample;
}

Vec4d SceneDBufferLookupValue(uint32 dbufferIndex, const SceneDBufferSample& sample,
                              bool receivesDecals) noexcept {
    const Vec4d none(0.0, 0.0, 0.0, 1.0);
    if (!receivesDecals) {
        return none;
    }

    if (dbufferIndex == SceneDBufferIndexColor) {
        return sample.a;
    }

    if (dbufferIndex == SceneDBufferIndexNormal) {
        return Vec4d(sample.b.x * SceneDBufferNormalScale - SceneDBufferNormalBias,
                     sample.b.y * SceneDBufferNormalScale - SceneDBufferNormalBias,
                     sample.b.z * SceneDBufferNormalScale - SceneDBufferNormalBias, sample.b.w);
    }

    if (dbufferIndex == SceneDBufferIndexRoughness) {
        return Vec4d(sample.c.z, sample.c.x, sample.c.y, sample.c.w);
    }

    return none;
}

} // namespace rocks::render

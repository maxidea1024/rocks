#include <Renderer/DecalRendering.h>

#include <Core/Math/IntersectionContainment.h>
#include <Core/Math/MathUtility.h>
#include <MaterialSchema/MaterialShaderTraitsFixed.h>
#include <Renderer/RenderView.h>
#include <Shared/DecalDefinitions.h>

// decal 그리기 규칙과 CPU 참조다(Docs/Design/Renderer 30.5절 — UE DRC·DRS·PDD·DBS·DD).
namespace rocks::render {

// 셰이더 공용 번호(Shared/DecalDefinitions.h — DecalCommon.rsh 전처리)와 같은 값이다.
static_assert(static_cast<uint32>(DecalRenderStage::None) == DECAL_RENDERSTAGE_NONE);
static_assert(static_cast<uint32>(DecalRenderStage::BeforeBasePass) ==
              DECAL_RENDERSTAGE_BEFOREBASEPASS);
static_assert(static_cast<uint32>(DecalRenderStage::BeforeLighting) ==
              DECAL_RENDERSTAGE_BEFORELIGHTING);
static_assert(static_cast<uint32>(DecalRenderStage::Emissive) == DECAL_RENDERSTAGE_EMISSIVE);
static_assert(static_cast<uint32>(DecalRenderStage::AmbientOcclusion) == DECAL_RENDERSTAGE_AO);
static_assert(static_cast<uint32>(DecalRenderTargetMode::DBuffer) ==
              DECAL_RENDERTARGETMODE_DBUFFER);
static_assert(static_cast<uint32>(DecalRenderTargetMode::SceneColorAndGBuffer) ==
              DECAL_RENDERTARGETMODE_GBUFFER);
static_assert(static_cast<uint32>(DecalRenderTargetMode::SceneColorAndGBufferNoNormal) ==
              DECAL_RENDERTARGETMODE_GBUFFER_NONORMAL);
static_assert(static_cast<uint32>(DecalRenderTargetMode::SceneColor) ==
              DECAL_RENDERTARGETMODE_SCENECOLOR);
static_assert(static_cast<uint32>(DecalRenderTargetMode::AmbientOcclusion) ==
              DECAL_RENDERTARGETMODE_AO);

namespace {

constexpr uint8 StageBit(DecalRenderStage stage) noexcept {
    return static_cast<uint8>(1u << static_cast<uint32>(stage));
}

// UE IsTranslucentOnlyBlendMode다.
bool IsTranslucentOnly(BlendMode mode) noexcept {
    return mode == BlendMode::Translucent || mode == BlendMode::TranslucentColoredTransmittance;
}

// 쓰지 않는 대상이다(UE CW_NONE, BO_Add, BF_Zero, BF_One, BO_Add, BF_Zero, BF_One).
graphics::ColorTargetBlend Untouched() noexcept {
    graphics::ColorTargetBlend blend;
    blend.enable = true;
    blend.sourceColor = graphics::BlendFactor::Zero;
    blend.destinationColor = graphics::BlendFactor::One;
    blend.sourceAlpha = graphics::BlendFactor::Zero;
    blend.destinationAlpha = graphics::BlendFactor::One;
    blend.writeMask = graphics::ColorWriteMask::None;
    return blend;
}

graphics::ColorTargetBlend Blend(graphics::ColorWriteMask mask, graphics::BlendFactor source,
                                 graphics::BlendFactor destination,
                                 graphics::BlendFactor sourceAlpha,
                                 graphics::BlendFactor destinationAlpha) noexcept {
    graphics::ColorTargetBlend blend;
    blend.enable = true;
    blend.sourceColor = source;
    blend.destinationColor = destination;
    blend.sourceAlpha = sourceAlpha;
    blend.destinationAlpha = destinationAlpha;
    blend.writeMask = mask;
    return blend;
}

constexpr graphics::ColorWriteMask WriteRgb = graphics::ColorWriteMask::Red |
                                              graphics::ColorWriteMask::Green |
                                              graphics::ColorWriteMask::Blue;

// GBuffer 계열 대상의 역할이다(UE 표의 주석 순서).
enum class GBufferRole : uint8 {
    Emissive,
    Normal,
    Roughness,
    BaseColor
};

} // namespace

uint32 PackDecalBlendDesc(const DecalBlendDesc& desc) noexcept {
    return static_cast<uint32>(desc.blendMode) | (static_cast<uint32>(desc.renderStageMask) << 8) |
           (desc.writeBaseColor ? 1u << 16 : 0u) | (desc.writeNormal ? 1u << 17 : 0u) |
           (desc.writeRoughness ? 1u << 18 : 0u) | (desc.writeEmissive ? 1u << 19 : 0u) |
           (desc.writeAmbientOcclusion ? 1u << 20 : 0u);
}

DecalBlendDesc ComputeDecalBlendDesc(BlendMode materialBlend, uint8 decalWrites,
                                     RenderPath path) noexcept {
    DecalBlendDesc desc;
    desc.blendMode = materialBlend;
    desc.writeBaseColor = (decalWrites & material::MaterialDecalWriteBaseColor) != 0;
    desc.writeNormal = (decalWrites & material::MaterialDecalWriteNormal) != 0;
    desc.writeRoughness = (decalWrites & material::MaterialDecalWriteRoughness) != 0;
    desc.writeEmissive = (decalWrites & material::MaterialDecalWriteEmissive) != 0;
    desc.writeAmbientOcclusion = (decalWrites & material::MaterialDecalWriteAmbientOcclusion) != 0;
    const bool dbuffer = path == RenderPath::ForwardPlus;
    // 블렌드 모드 제한(UE FinalizeBlendDesc).
    if (!IsTranslucentOnly(desc.blendMode) && desc.blendMode != BlendMode::AlphaComposite &&
        desc.blendMode != BlendMode::Modulate) {
        desc.blendMode = BlendMode::Translucent;
    }

    if (dbuffer && desc.blendMode == BlendMode::Modulate) {
        desc.blendMode = BlendMode::Translucent;
    }

    if (desc.blendMode == BlendMode::AlphaComposite) {
        desc.writeNormal = false;
    }

    // 기본 stage는 하나(또는 없음)다. UE와 같이 DBuffer 경로에서 emissive만 쓰는 decal도
    // BeforeLighting 비트를 갖는다(Forward+는 그 stage를 그리지 않는다 — 정렬 키만 같다).
    const bool surface = desc.writeBaseColor || desc.writeNormal || desc.writeRoughness;
    if (dbuffer && surface) {
        desc.renderStageMask |= StageBit(DecalRenderStage::BeforeBasePass);
    } else if (desc.writeEmissive || surface) {
        desc.renderStageMask |= StageBit(DecalRenderStage::BeforeLighting);
    }

    if (desc.writeEmissive && dbuffer) {
        desc.renderStageMask |= StageBit(DecalRenderStage::Emissive);
    }

    // AO 비트는 UE처럼 경로와 무관하다(Forward+는 AO stage를 그리지 않는다 — 30.5절 개정 132).
    if (desc.writeAmbientOcclusion) {
        desc.renderStageMask |= StageBit(DecalRenderStage::AmbientOcclusion);
    }

    return desc;
}

bool DecalStageCompatible(const DecalBlendDesc& desc, DecalRenderStage stage) noexcept {
    return stage != DecalRenderStage::None && (desc.renderStageMask & StageBit(stage)) != 0;
}

DecalRenderStage DecalBaseRenderStage(const DecalBlendDesc& desc) noexcept {
    if (DecalStageCompatible(desc, DecalRenderStage::BeforeBasePass)) {
        return DecalRenderStage::BeforeBasePass;
    }

    if (DecalStageCompatible(desc, DecalRenderStage::BeforeLighting)) {
        return DecalRenderStage::BeforeLighting;
    }

    return DecalRenderStage::None;
}

DecalRenderTargetMode DecalRenderTargetModeOf(const DecalBlendDesc& desc,
                                              DecalRenderStage stage) noexcept {
    switch (stage) {
    case DecalRenderStage::BeforeBasePass:
        return DecalRenderTargetMode::DBuffer;
    case DecalRenderStage::BeforeLighting:
        return desc.writeNormal ? DecalRenderTargetMode::SceneColorAndGBuffer
                                : DecalRenderTargetMode::SceneColorAndGBufferNoNormal;
    case DecalRenderStage::Emissive:
        return DecalRenderTargetMode::SceneColor;
    case DecalRenderStage::AmbientOcclusion:
        return DecalRenderTargetMode::AmbientOcclusion;
    case DecalRenderStage::None:
        break;
    }

    return DecalRenderTargetMode::None;
}

uint32 DecalRenderTargetCount(DecalRenderTargetMode mode) noexcept {
    switch (mode) {
    case DecalRenderTargetMode::DBuffer:
        return 3;
    case DecalRenderTargetMode::SceneColorAndGBuffer:
        return 4;
    case DecalRenderTargetMode::SceneColorAndGBufferNoNormal:
        return 3;
    case DecalRenderTargetMode::SceneColor:
    case DecalRenderTargetMode::AmbientOcclusion:
        return 1;
    case DecalRenderTargetMode::None:
        break;
    }

    return 0;
}

uint32 DecalRenderTargetWriteMask(const DecalBlendDesc& desc, DecalRenderStage,
                                  DecalRenderTargetMode mode) noexcept {
    switch (mode) {
    case DecalRenderTargetMode::DBuffer:
        return (desc.writeBaseColor ? 1u : 0u) + (desc.writeNormal ? 2u : 0u) +
               (desc.writeRoughness ? 4u : 0u);
    case DecalRenderTargetMode::SceneColorAndGBuffer:
        return (desc.writeEmissive ? 1u : 0u) + (desc.writeNormal ? 2u : 0u) +
               (desc.writeRoughness ? 4u : 0u) + (desc.writeBaseColor ? 8u : 0u);
    case DecalRenderTargetMode::SceneColorAndGBufferNoNormal:
        return (desc.writeEmissive ? 1u : 0u) + (desc.writeRoughness ? 2u : 0u) +
               (desc.writeBaseColor ? 4u : 0u);
    case DecalRenderTargetMode::SceneColor:
        return desc.writeEmissive ? 1u : 0u;
    case DecalRenderTargetMode::AmbientOcclusion:
        return desc.writeAmbientOcclusion ? 1u : 0u;
    case DecalRenderTargetMode::None:
        break;
    }

    return 0;
}

uint32 DecalBlendStates(const DecalBlendDesc& desc, DecalRenderStage stage,
                        DecalRenderTargetMode mode, Span<graphics::ColorTargetBlend> out) noexcept {
    using graphics::BlendFactor;
    const uint32 count = DecalRenderTargetCount(mode);
    const uint32 mask = DecalRenderTargetWriteMask(desc, stage, mode);
    const bool translucent = IsTranslucentOnly(desc.blendMode);
    const bool composite = desc.blendMode == BlendMode::AlphaComposite;
    const bool modulate = desc.blendMode == BlendMode::Modulate;
    if (count == 0 || mask == 0 || out.Size() < count) {
        return 0;
    }

    switch (mode) {
    case DecalRenderTargetMode::DBuffer: {
        // UE GetDecalBlendState_DBuffer(DRC:356–448): 알파는 Dst × (1 − α).
        if (!(translucent || composite) || (composite && (mask & 2u) != 0)) {
            return 0;
        }

        for (uint32 target = 0; target < count; ++target) {
            out[target] = (mask & (1u << target)) == 0
                              ? Untouched()
                              : Blend(graphics::ColorWriteMask::All,
                                      composite ? BlendFactor::One : BlendFactor::SourceAlpha,
                                      BlendFactor::InverseSourceAlpha, BlendFactor::Zero,
                                      BlendFactor::InverseSourceAlpha);
        }

        return count;
    }
    case DecalRenderTargetMode::SceneColorAndGBuffer:
    case DecalRenderTargetMode::SceneColorAndGBufferNoNormal: {
        // UE GetDecalBlendState_SceneColorAndGBuffer·NoNormal(DRC:450–889): 알파는 보존한다.
        if (!(translucent || composite || modulate)) {
            return 0;
        }

        const bool withNormal = mode == DecalRenderTargetMode::SceneColorAndGBuffer;
        if (composite && withNormal && (mask & 2u) != 0) {
            return 0;
        }

        const GBufferRole full[] = {GBufferRole::Emissive, GBufferRole::Normal,
                                    GBufferRole::Roughness, GBufferRole::BaseColor};
        const GBufferRole noNormal[] = {GBufferRole::Emissive, GBufferRole::Roughness,
                                        GBufferRole::BaseColor};
        for (uint32 target = 0; target < count; ++target) {
            if ((mask & (1u << target)) == 0) {
                out[target] = Untouched();
                continue;
            }

            const GBufferRole role = withNormal ? full[target] : noNormal[target];
            BlendFactor source = BlendFactor::SourceAlpha;
            BlendFactor destination = BlendFactor::InverseSourceAlpha;
            if (role == GBufferRole::Emissive) {
                destination = BlendFactor::One;
            } else if (composite && role != GBufferRole::Normal) {
                source = BlendFactor::One;
            } else if (modulate && role == GBufferRole::BaseColor) {
                source = BlendFactor::DestinationColor;
            }

            out[target] = Blend(WriteRgb, source, destination, BlendFactor::Zero, BlendFactor::One);
        }

        return count;
    }
    case DecalRenderTargetMode::SceneColor:
        // UE GetDecalBlendState_SceneColor(DRC:891–924 — 모바일 밖): RGB = Src × α + Dst.
        out[0] = Blend(WriteRgb, BlendFactor::SourceAlpha, BlendFactor::One, BlendFactor::One,
                       BlendFactor::Zero);
        return count;
    case DecalRenderTargetMode::AmbientOcclusion:
        // UE GetDecalBlendState_AmbientOcclusion(DRC:926–930): R = Dst × Src.
        out[0] = Blend(graphics::ColorWriteMask::Red, BlendFactor::DestinationColor,
                       BlendFactor::Zero, BlendFactor::One, BlendFactor::Zero);
        return count;
    case DecalRenderTargetMode::None:
        break;
    }

    return 0;
}

bool DecalSortsBefore(const DecalSortKey& a, const DecalSortKey& b) noexcept {
    if (a.sortOrder != b.sortOrder) {
        return a.sortOrder < b.sortOrder;
    }

    if (a.desc.writeNormal != b.desc.writeNormal) {
        return a.desc.writeNormal;
    }

    const uint32 packedA = PackDecalBlendDesc(a.desc);
    const uint32 packedB = PackDecalBlendDesc(b.desc);
    if (packedA != packedB) {
        return static_cast<int32>(packedB) < static_cast<int32>(packedA);
    }

    if (a.material != b.material) {
        return b.material < a.material;
    }

    return b.decal < a.decal;
}

float ComputeDecalFadeAlpha(float fadeScreenSize, const Mat4d& decalToWorld,
                            const Vec3d& viewOrigin, double viewToClip00, int32 viewWidth,
                            float multiplier) noexcept {
    // UE는 거리·반지름·FOV 계수를 float로 줄여 계산한다(DRS:438–455).
    const float distance =
        static_cast<float>((viewOrigin - decalToWorld.GetTranslation()).Length());
    double maxSquared = 0.0;
    for (int axis = 0; axis < 3; ++axis) {
        const double squared = decalToWorld.GetScaledAxis(axis).LengthSquared();
        maxSquared = squared > maxSquared ? squared : maxSquared;
    }

    const float radius = static_cast<float>(math::Sqrt(maxSquared));
    const float screenSize = (radius / distance) * multiplier;
    const float fovFactor = static_cast<float>(((2.0f / viewToClip00) / viewWidth) *
                                               static_cast<double>(DecalFadeCoefficientScale));
    const float coefficient = fadeScreenSize * fovFactor;
    const float range = coefficient * 0.5f;
    return math::Clamp((screenSize - coefficient) / range, 0.0f, 1.0f);
}

DecalVisibility ComputeDecalVisibility(const RenderDecalDesc& decal,
                                       const RenderView& view) noexcept {
    DecalVisibility result;
    if (!decal.visible) {
        return result;
    }

    double squared = 0.0;
    for (int axis = 0; axis < 3; ++axis) {
        squared += decal.decalToWorld.GetScaledAxis(axis).LengthSquared();
    }

    result.conservativeRadius = math::Sqrt(squared);
    // 구 판정은 translated world(카메라 상대 frustum)다.
    const Sphere<double> sphere(decal.decalToWorld.GetTranslation() - view.cameraLocation,
                                result.conservativeRadius);
    const Containment containment = ClassifyContainment(view.frustum, sphere);
    if (result.conservativeRadius < DecalSmallRadius ||
        (containment != Containment::Inside && containment != Containment::Intersecting)) {
        return result;
    }

    if (view.projection == ViewProjection::Perspective && decal.fadeScreenSize != 0.0f) {
        result.fadeAlpha = ComputeDecalFadeAlpha(decal.fadeScreenSize, decal.decalToWorld,
                                                 view.cameraLocation, view.viewToClip.m[0],
                                                 view.renderSize.x, DecalFadeScreenSizeMultiplier);
    }

    result.visible = result.fadeAlpha > 0.0f;
    return result;
}

DecalFadeParameters ComputeDecalFadeParameters(const RenderDecalDesc& decal) noexcept {
    // UE InitializeFadingParameters(DecalComponent.cpp:150–162) — fading이 거짓이면 기본값이다.
    DecalFadeParameters fade;
    if (!decal.fading) {
        return fade;
    }

    if (decal.fadeDuration > 0.0f) {
        fade.invFadeDuration = 1.0f / decal.fadeDuration;
        fade.fadeStartDelayNormalized =
            (decal.spawnTime + decal.fadeStartDelay + decal.fadeDuration) * fade.invFadeDuration;
    }

    if (decal.fadeInDuration > 0.0f) {
        fade.invFadeInDuration = 1.0f / decal.fadeInDuration;
        fade.fadeInStartDelayNormalized =
            (decal.spawnTime + decal.fadeInStartDelay) * -fade.invFadeInDuration;
    }

    return fade;
}

float ComputeDecalLifetimeAlpha(const DecalFadeParameters& fade, float time) noexcept {
    if (time == 0.0f) {
        return 1.0f;
    }

    // UE는 world 시간(double)으로 곱하고 고른 뒤 float로 자른다(DRS:309–313).
    const double seconds = time;
    const double fadeOut = seconds * -static_cast<double>(fade.invFadeDuration) +
                           static_cast<double>(fade.fadeStartDelayNormalized);
    const double fadeIn = seconds * static_cast<double>(fade.invFadeInDuration) +
                          static_cast<double>(fade.fadeInStartDelayNormalized);
    return static_cast<float>(math::Clamp(math::Min(fadeOut, fadeIn), 0.0, 1.0));
}

Result<DecalTransforms> ComputeDecalTransforms(const Mat4d& decalToWorld,
                                               const RenderView& view) noexcept {
    DecalTransforms out;
    out.decalToTranslatedWorld = decalToWorld;
    const Vec3d origin = decalToWorld.GetTranslation() - view.cameraLocation;
    out.decalToTranslatedWorld.m[12] = origin.x;
    out.decalToTranslatedWorld.m[13] = origin.y;
    out.decalToTranslatedWorld.m[14] = origin.z;
    auto inverse = out.decalToTranslatedWorld.TryInverse();
    if (!inverse || view.renderSize.x <= 0 || view.renderSize.y <= 0) {
        return Result<DecalTransforms>::Failure(ErrorCode::InvalidArgument);
    }

    out.decalToClip = out.decalToTranslatedWorld * view.translatedWorldToClip;
    // 화면 사각형 → ndc다(UE SvPositionToDecalBase — DRS:257–270).
    const double invWidth = 1.0 / view.renderSize.x;
    const double invHeight = 1.0 / view.renderSize.y;
    const Mat4d svPositionToClip =
        Mat4d::FromRows(Vec4d(2.0 * invWidth, 0.0, 0.0, 0.0),
                        Vec4d(0.0, -2.0 * invHeight, 0.0, 0.0), Vec4d(0.0, 0.0, 1.0, 0.0),
                        Vec4d(-1.0 - 2.0 * view.viewRectMin.x * invWidth,
                              1.0 + 2.0 * view.viewRectMin.y * invHeight, 0.0, 1.0));
    out.svPositionToDecal = svPositionToClip * view.clipToTranslatedWorld * inverse.Value();
    for (int axis = 0; axis < 3; ++axis) {
        const double length = decalToWorld.GetScaledAxis(axis).Length();
        (&out.invScale.x)[axis] = 1.0 / length;
    }

    const Vec3d xAxis = decalToWorld.GetScaledAxis(0);
    out.orientation = xAxis * (1.0 / xAxis.Length());
    return Result<DecalTransforms>::Success(out);
}

DecalRasterState ComputeDecalRasterState(const Mat4d& decalToWorld, double conservativeRadius,
                                         const RenderView& view, bool viewReverseCulling) noexcept {
    DecalRasterState state;
    const double reach = conservativeRadius * 1.05 + view.nearPlane * 2.0;
    state.inside =
        (view.cameraLocation - decalToWorld.GetTranslation()).LengthSquared() < reach * reach;
    // UE GetDecalRasterizerState(DRC:955–970): 시계 방향 제거(CM_CW = Back)는 안일 때다.
    bool clockwise = state.inside;
    if (viewReverseCulling) {
        clockwise = !clockwise;
    }

    // 음수 scale(행렬식 < 0)은 감김을 뒤집는다(UE bReverseHanded).
    if (decalToWorld.Determinant() < 0.0) {
        clockwise = !clockwise;
    }

    state.cull = clockwise ? graphics::CullMode::Back : graphics::CullMode::Front;
    state.depthTest = !state.inside;
    return state;
}

Vec3d SvPositionToDecalLocal(const Mat4d& svPositionToDecal, double x, double y,
                             double deviceZ) noexcept {
    const Vec4d decal = Vec4d(x, y, deviceZ, 1.0) * svPositionToDecal;
    return Vec3d(decal.x / decal.w, decal.y / decal.w, decal.z / decal.w);
}

DecalPixel ComputeDecalPixel(const Vec3d& decalLocal, float fadeAlpha) noexcept {
    // DD:150–185: DecalVector = local × 0.5 + 0.5, Swizzle = DecalVector.zyx.
    const float x = static_cast<float>(decalLocal.x) * 0.5f + 0.5f;
    const float y = static_cast<float>(decalLocal.y) * 0.5f + 0.5f;
    const float z = static_cast<float>(decalLocal.z) * 0.5f + 0.5f;
    DecalPixel pixel;
    pixel.u = z;
    pixel.v = y;
    pixel.fading = math::Clamp(4.0f - 4.0f * math::Abs(x * 2.0f - 1.0f), 0.0f, 1.0f) * fadeAlpha;
    return pixel;
}

Vec3d TransformDecalNormal(const Vec3d& normal, const Vec3d& invScale,
                           const Mat4d& decalToTranslatedWorld) noexcept {
    const Vec3d local(-normal.z * invScale.x, normal.y * invScale.y, normal.x * invScale.z);
    const Vec3d world = decalToTranslatedWorld.TransformVector(local);
    const double length = world.Length();
    return length > 0.0 ? world * (1.0 / length) : world;
}

DBufferTexels EncodeDBuffer(const Vec3& baseColor, const Vec3& worldNormal, float metallic,
                            float specular, float roughness, const Vec3& opacity) noexcept {
    // DBS:400–414 — B는 128/255가 0이다.
    constexpr float NormalBias = 128.0f / 255.0f;
    DBufferTexels texels;
    texels.a = Vec4(baseColor.x, baseColor.y, baseColor.z, opacity.x);
    texels.b = Vec4(worldNormal.x * 0.5f + NormalBias, worldNormal.y * 0.5f + NormalBias,
                    worldNormal.z * 0.5f + NormalBias, opacity.y);
    texels.c = Vec4(metallic, specular, roughness, opacity.z);
    return texels;
}

void ApplyDBuffer(const DBufferTexels& dbuffer, uint8 response, DBufferSurface& surface) noexcept {
    // DBS:417–440 디코드, 508–527 적용.
    constexpr float NormalBias = 256.0f / 255.0f;
    if ((response & material::MaterialDecalResponseColor) != 0) {
        const Vec3 color(dbuffer.a.x, dbuffer.a.y, dbuffer.a.z);
        surface.baseColor = surface.baseColor * dbuffer.a.w + color;
        surface.subsurfaceColor = surface.subsurfaceColor * dbuffer.a.w;
    }

    if ((response & material::MaterialDecalResponseNormal) != 0) {
        const Vec3 normal(dbuffer.b.x * 2.0f - NormalBias, dbuffer.b.y * 2.0f - NormalBias,
                          dbuffer.b.z * 2.0f - NormalBias);
        const Vec3 blended = surface.worldNormal * dbuffer.b.w + normal;
        const float length = blended.Length();
        surface.worldNormal = length > 0.0f ? blended * (1.0f / length) : blended;
    }

    if ((response & material::MaterialDecalResponseRoughness) != 0) {
        surface.roughness = surface.roughness * dbuffer.c.w + dbuffer.c.z;
        surface.metallic = surface.metallic * dbuffer.c.w + dbuffer.c.x;
        surface.specular = surface.specular * dbuffer.c.w + dbuffer.c.y;
    }
}

} // namespace rocks::render

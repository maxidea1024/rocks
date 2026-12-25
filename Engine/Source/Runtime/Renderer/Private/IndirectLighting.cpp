#include <Renderer/IndirectLighting.h>
#include <RendererShaders/RendererShaderParameters.h>

// 동적 GI·반사 방식 결정과 간접광 배율이다(Docs/Design/Renderer 35.2절 RS11a).
namespace rocks::render {

namespace {

// GI 낮춤 순서(계획 14.3절)다.
constexpr DynamicGiMethod IndirectGiOrder[] = {DynamicGiMethod::RayTraced, DynamicGiMethod::Radia,
                                               DynamicGiMethod::VoxelConeTracing,
                                               DynamicGiMethod::None};

// 방식을 쓸 수 없는 사유다(쓸 수 있으면 None). Radia는 방식 스펙 단계 전이고, VoxelConeTracing은
// 추적 단계(VC3) 전이거나 장치가 못 하면, RayTraced는 RayScene이 없거나(있어도 아직 구현 전) 쓸 수
// 없다.
IndirectLightingLowering IndirectGiLowering(DynamicGiMethod method,
                                            const IndirectLightingCaps& caps) noexcept {
    switch (method) {
    case DynamicGiMethod::None:
        return IndirectLightingLowering::None;
    case DynamicGiMethod::RayTraced:
        return caps.rayScene ? IndirectLightingLowering::NotImplemented
                             : IndirectLightingLowering::NoRayScene;
    case DynamicGiMethod::VoxelConeTracing:
        if (!caps.voxelConeTracingImplemented) {
            return IndirectLightingLowering::NotImplemented;
        }

        return caps.voxelConeTracingDevice ? IndirectLightingLowering::None
                                           : IndirectLightingLowering::NoDeviceSupport;
    case DynamicGiMethod::Radia:
        break;
    }

    return IndirectLightingLowering::NotImplemented;
}

IndirectLightingLowering IndirectReflectionLowering(ReflectionMethod method,
                                                    const IndirectLightingCaps& caps) noexcept {
    switch (method) {
    case ReflectionMethod::None:
    case ReflectionMethod::ScreenSpace:
        return IndirectLightingLowering::None;
    case ReflectionMethod::RayTraced:
        return caps.rayScene ? IndirectLightingLowering::NotImplemented
                             : IndirectLightingLowering::NoRayScene;
    case ReflectionMethod::Radia:
        break;
    }

    return IndirectLightingLowering::NotImplemented;
}

Vec3 IndirectScaleOf(const PostSettings& post) noexcept {
    // 음수·NaN 세기는 0이다(UE IndirectLightingIntensity 하한 0).
    const float intensity =
        post.indirectLightingIntensity > 0.0f ? post.indirectLightingIntensity : 0.0f;
    return Vec3(post.indirectLightingColor[0] * intensity,
                post.indirectLightingColor[1] * intensity,
                post.indirectLightingColor[2] * intensity);
}

} // namespace

IndirectLightingResolution
ResolveIndirectLightingMethods(const PostSettings& post,
                               const IndirectLightingCaps& caps) noexcept {
    IndirectLightingResolution out;
    out.requestedGi = post.dynamicGlobalIlluminationMethod;
    out.giLowering = IndirectGiLowering(out.requestedGi, caps);
    out.gi = out.requestedGi;
    if (out.giLowering != IndirectLightingLowering::None) {
        // 요청 다음 순서에서 쓸 수 있는 첫 방식이다(None은 늘 쓸 수 있다).
        bool after = false;
        for (const DynamicGiMethod method : IndirectGiOrder) {
            if (after && IndirectGiLowering(method, caps) == IndirectLightingLowering::None) {
                out.gi = method;
                break;
            }

            after = after || method == out.requestedGi;
        }
    }
    out.requestedReflection = post.reflectionMethod;
    out.reflectionLowering = IndirectReflectionLowering(out.requestedReflection, caps);
    out.reflection = out.reflectionLowering == IndirectLightingLowering::None
                         ? out.requestedReflection
                         : ReflectionMethod::ScreenSpace;
    return out;
}

bool DynamicGiReplacesBakedDiffuse(const IndirectLightingResolution& resolution) noexcept {
    return resolution.gi == DynamicGiMethod::Radia;
}

void TurnOffBakedDiffuse(ViewConstants& constants) noexcept {
    shader::ShaderFloat4& scale = constants.precomputedIndirectLightingColorScale;
    scale = {0.0f, 0.0f, 0.0f, scale.w};
}

RenderSkyLightDiffuse SkyLightDiffuseWithDynamicGi(RenderSkyLightDiffuse baked,
                                                   bool lightmapKeepsBaked) noexcept {
    const bool keeps = lightmapKeepsBaked && baked != RenderSkyLightDiffuse::Dynamic;
    return keeps ? RenderSkyLightDiffuse::BakedInLightmap : RenderSkyLightDiffuse::Dynamic;
}

IndirectLightingScales
ComputeIndirectLightingScales(const PostSettings& post,
                              const IndirectLightingResolution& resolution) noexcept {
    IndirectLightingScales out;
    out.indirect = IndirectScaleOf(post);
    // Radia가 GI·반사를 맡으면 라이트맵 GI·반사 capture를 끈다(UE R/SceneRendering.cpp:2052–2067).
    out.precomputedDiffuse =
        DynamicGiReplacesBakedDiffuse(resolution) ? Vec3(0.0f, 0.0f, 0.0f) : out.indirect;
    out.precomputedSpecular =
        resolution.reflection == ReflectionMethod::Radia ? Vec3(0.0f, 0.0f, 0.0f) : out.indirect;
    return out;
}

const char* IndirectLightingLoweringText(IndirectLightingLowering reason) noexcept {
    switch (reason) {
    case IndirectLightingLowering::None:
        return "none";
    case IndirectLightingLowering::NotImplemented:
        return "the method is not implemented yet";
    case IndirectLightingLowering::NoRayScene:
        return "no ray tracing scene is available";
    case IndirectLightingLowering::NoDeviceSupport:
        return "the device lacks compute or RGBA8 3D storage textures";
    }

    return "unknown";
}

} // namespace rocks::render

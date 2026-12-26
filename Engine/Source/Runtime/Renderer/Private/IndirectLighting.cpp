#include <Renderer/IndirectLighting.h>
#include <RendererShaders/RendererShaderParameters.h>

// 동적 GI·반사 방식 결정과 간접광 배율이다(Docs/Design/Renderer 35.2절 RS11a).
namespace rocks::render {

namespace {

// GI 낮춤 순서(계획 14.3절)다.
constexpr DynamicGiMethod IndirectGiOrder[] = {DynamicGiMethod::RayTraced, DynamicGiMethod::Radia,
                                               DynamicGiMethod::VoxelConeTracing,
                                               DynamicGiMethod::None};

// Radia를 쓸 수 없는 사유다(GI와 반사가 같다 — 구현 → 장치 → 거리장 순서, 37.5a절 RDD8).
IndirectLightingLowering RadiaLowering(const IndirectLightingCaps& caps) noexcept {
    if (!caps.radiaImplemented) {
        return IndirectLightingLowering::NotImplemented;
    }

    if (!caps.radiaDevice) {
        return IndirectLightingLowering::NoDeviceSupport;
    }

    if (!caps.meshDistanceFields) {
        return IndirectLightingLowering::NoMeshDistanceFields;
    }

    return caps.radiaEnabled ? IndirectLightingLowering::None : IndirectLightingLowering::TurnedOff;
}

// 광선 추적 GI를 쓸 수 없는 사유다(RayScene 9.3.1절).
IndirectLightingLowering RayTracedGiLowering(const IndirectLightingCaps& caps) noexcept {
    if (!caps.rayTracedGiImplemented) {
        return IndirectLightingLowering::NotImplemented;
    }

    if (!caps.rayScene) {
        return IndirectLightingLowering::NoRayScene;
    }

    if (!caps.hitMaterials) {
        return IndirectLightingLowering::NoHitMaterials;
    }

    return caps.rayTracedGiEnabled ? IndirectLightingLowering::None
                                   : IndirectLightingLowering::TurnedOff;
}

// 방식을 쓸 수 없는 사유다(쓸 수 있으면 None). VoxelConeTracing은 추적 단계(VC3) 전이거나 장치가
// 못 하면 쓸 수 없다.
IndirectLightingLowering IndirectGiLowering(DynamicGiMethod method,
                                            const IndirectLightingCaps& caps) noexcept {
    switch (method) {
    case DynamicGiMethod::None:
        return IndirectLightingLowering::None;
    case DynamicGiMethod::RayTraced:
        return RayTracedGiLowering(caps);
    case DynamicGiMethod::VoxelConeTracing:
        if (!caps.voxelConeTracingImplemented) {
            return IndirectLightingLowering::NotImplemented;
        }

        return caps.voxelConeTracingDevice ? IndirectLightingLowering::None
                                           : IndirectLightingLowering::NoDeviceSupport;
    case DynamicGiMethod::Radia:
        return RadiaLowering(caps);
    }

    return IndirectLightingLowering::NotImplemented;
}

// Radia 반사를 쓸 수 없는 사유다(37.5o절 6.4). 간접광과 같은 사유가 먼저다.
IndirectLightingLowering RadiaReflectionLowering(DynamicGiMethod gi, RenderPath path,
                                                 const IndirectLightingCaps& caps) noexcept {
    if (!caps.radiaReflectionsImplemented) {
        return IndirectLightingLowering::NotImplemented;
    }

    const IndirectLightingLowering radia = RadiaLowering(caps);
    if (radia != IndirectLightingLowering::None) {
        return radia;
    }

    if (!caps.radiaReflectionsEnabled) {
        return IndirectLightingLowering::TurnedOff;
    }

    if (gi != DynamicGiMethod::Radia) {
        return IndirectLightingLowering::NeedsRadiaGlobalIllumination;
    }

    return path == RenderPath::Deferred ? IndirectLightingLowering::None
                                        : IndirectLightingLowering::NeedsDeferredPath;
}

// 광선 추적 반사를 쓸 수 없는 사유다(RayScene 9.2.1절). 간접광의 방식은 보지 않는다.
IndirectLightingLowering RayTracedReflectionLowering(RenderPath path,
                                                     const IndirectLightingCaps& caps) noexcept {
    if (!caps.radiaReflectionsImplemented) {
        return IndirectLightingLowering::NotImplemented;
    }

    if (!caps.rayScene) {
        return IndirectLightingLowering::NoRayScene;
    }

    if (!caps.hitMaterials) {
        return IndirectLightingLowering::NoHitMaterials;
    }

    if (!caps.radiaReflectionsEnabled) {
        return IndirectLightingLowering::TurnedOff;
    }

    return path == RenderPath::Deferred ? IndirectLightingLowering::None
                                        : IndirectLightingLowering::NeedsDeferredPath;
}

// gi는 결정된 간접광 방식이다.
IndirectLightingLowering IndirectReflectionLowering(ReflectionMethod method, DynamicGiMethod gi,
                                                    RenderPath path,
                                                    const IndirectLightingCaps& caps) noexcept {
    switch (method) {
    case ReflectionMethod::None:
    case ReflectionMethod::ScreenSpace:
        return IndirectLightingLowering::None;
    case ReflectionMethod::RayTraced:
        return RayTracedReflectionLowering(path, caps);
    case ReflectionMethod::Radia:
        return RadiaReflectionLowering(gi, path, caps);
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
ResolveIndirectLightingMethods(const PostSettings& post, RenderPath path,
                               const IndirectLightingCaps& caps) noexcept {
    IndirectLightingResolution out;
    out.requestedGi = post.dynamicGlobalIlluminationMethod;
    out.giLowering = IndirectGiLowering(out.requestedGi, caps);
    out.gi = out.requestedGi;
    if (out.giLowering != IndirectLightingLowering::None) {
        // 요청 다음 순서에서 쓸 수 있는 첫 방식이다(None은 늘 쓸 수 있다). 설정으로 끈 방식에서
        // 멈춘다.
        out.gi = DynamicGiMethod::None;
        bool after = false;
        for (const DynamicGiMethod method : IndirectGiOrder) {
            after = after || method == out.requestedGi;
            const IndirectLightingLowering lowering = IndirectGiLowering(method, caps);
            if (after && lowering == IndirectLightingLowering::None) {
                out.gi = method;
                break;
            }

            if (after && lowering == IndirectLightingLowering::TurnedOff) {
                break;
            }
        }
    }

    out.requestedReflection = post.reflectionMethod;
    out.reflectionLowering =
        IndirectReflectionLowering(out.requestedReflection, out.gi, path, caps);
    out.reflection = out.requestedReflection;
    if (out.reflectionLowering != IndirectLightingLowering::None) {
        // 광선을 쏘지 못하는 view는 거리장을 추적하는 Radia 반사를 먼저 본다.
        const bool radia =
            out.requestedReflection == ReflectionMethod::RayTraced &&
            RadiaReflectionLowering(out.gi, path, caps) == IndirectLightingLowering::None;
        out.reflection = radia ? ReflectionMethod::Radia : ReflectionMethod::ScreenSpace;
    }

    return out;
}

bool DynamicGiReplacesBakedDiffuse(const IndirectLightingResolution& resolution) noexcept {
    return GathersIndirectDiffuse(resolution.gi);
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
    // 동적 GI가 확산을 맡으면 라이트맵 GI를 끈다(UE R/SceneRendering.cpp:2052–2067). 반사 capture는
    // 끄지 않는다(37.5o절 RDD134).
    out.precomputedDiffuse =
        DynamicGiReplacesBakedDiffuse(resolution) ? Vec3(0.0f, 0.0f, 0.0f) : out.indirect;
    out.precomputedSpecular = out.indirect;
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
        return "the device lacks the compute or storage texture features the method needs";
    case IndirectLightingLowering::NoMeshDistanceFields:
        return "the project was cooked without mesh distance fields, or they are turned off";
    case IndirectLightingLowering::NeedsRadiaGlobalIllumination:
        return "the global illumination method of the view is not Radia";
    case IndirectLightingLowering::NeedsDeferredPath:
        return "the view uses the Forward+ render path";
    case IndirectLightingLowering::TurnedOff:
        return "render.radia.enabled, render.radia.reflection.enabled or "
               "render.ray_traced_gi.enabled is off, see quality.global_illumination and "
               "quality.reflections";
    case IndirectLightingLowering::NoHitMaterials:
        return "the project shaders were cooked without shaderSettings.rayHitMaterials";
    }

    return "unknown";
}

} // namespace rocks::render

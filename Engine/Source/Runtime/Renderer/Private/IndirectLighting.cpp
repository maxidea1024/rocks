#include <Renderer/IndirectLighting.h>

// 동적 GI·반사 방식 결정과 간접광 배율이다(Docs/Design/Renderer 35.2절 RS11a).
namespace rocks::render {

namespace {

// 방식이 구현되어 쓸 수 있는가와 그렇지 않은 사유다. VoxelConeTracing·Radia는 방식 스펙 단계 전이고
// RayTraced는 RayScene이 있어야 한다(있어도 아직 구현 전).
IndirectLightingLowering IndirectGiLowering(DynamicGiMethod method,
                                            const IndirectLightingCaps& caps) noexcept {
    switch (method) {
    case DynamicGiMethod::None:
        return IndirectLightingLowering::None;
    case DynamicGiMethod::RayTraced:
        return caps.rayScene ? IndirectLightingLowering::NotImplemented
                             : IndirectLightingLowering::NoRayScene;
    case DynamicGiMethod::VoxelConeTracing:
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
    out.gi =
        out.giLowering == IndirectLightingLowering::None ? out.requestedGi : DynamicGiMethod::None;
    out.requestedReflection = post.reflectionMethod;
    out.reflectionLowering = IndirectReflectionLowering(out.requestedReflection, caps);
    out.reflection = out.reflectionLowering == IndirectLightingLowering::None
                         ? out.requestedReflection
                         : ReflectionMethod::ScreenSpace;
    return out;
}

IndirectLightingScales
ComputeIndirectLightingScales(const PostSettings& post,
                              const IndirectLightingResolution& resolution) noexcept {
    IndirectLightingScales out;
    out.indirect = IndirectScaleOf(post);
    // Radia가 GI·반사를 맡으면 라이트맵 GI·반사 capture를 끈다(UE R/SceneRendering.cpp:2052–2067).
    out.precomputedDiffuse =
        resolution.gi == DynamicGiMethod::Radia ? Vec3(0.0f, 0.0f, 0.0f) : out.indirect;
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
    }

    return "unknown";
}

} // namespace rocks::render

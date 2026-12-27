#pragma once

#include <Core/Error.h>
#include <Core/Result.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/RadiaRaySceneBinding.h>
#include <Renderer/RadiaRayTracingSettings.h>

// Radia의 기능들이 광선 추적 장면을 고르고 묶는 것이다(Renderer 내부, Docs/Design/RayScene 5장).
namespace rocks::render::radia_trace {

// 광선 추적을 쓰는가다. 거짓이면 거리장을 추적한다. feature는 그 기능의 설정이고, pass는 광선을
// 추적하는 CS다(닫혀 있으면 셰이더 집합이나 장치가 받지 않는 것이다).
inline bool TracesRays(const RadiaRayTracingSettings& settings, const RadiaRaySceneBinding& scene,
                       const PostShaderPass& pass, bool feature) noexcept {
    return settings.enabled && feature && pass.map != nullptr && !scene.binding.scene.IsNull();
}

// 광선을 추적하는 CS를 연 결과다. 셰이더 집합에 없거나 장치가 받지 않는 것은 오류가 아니다. 그
// CS를 닫힌 채 둔다.
inline Result<void> IgnoreMissingRayPass(const Result<void>& opened) noexcept {
    const bool missing = !opened && (opened.Error() == ErrorCode::NotFound ||
                                     opened.Error() == ErrorCode::Unsupported);
    return opened || missing ? Result<void>::Success() : Result<void>::Failure(opened.Error());
}

// 장면의 세 자원을 채운다(RayTracing/RaySceneCommon.rsh). 장면이 없으면 null 그대로다.
template <typename Parameters>
void FillRaySceneBinding(const RadiaRaySceneBinding& scene, Parameters& out) noexcept {
    out.rayScene.view = scene.binding.scene;
    out.rayGeometries.view = scene.binding.geometries;
    out.rayTriangles.view = scene.binding.triangles;
}

} // namespace rocks::render::radia_trace

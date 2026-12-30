#pragma once

#include <Base/Types.h>
#include <Collision/BodyMaterial.h>
#include <WorldIntegration/Rendering/SceneSurfaceMaterialTraceResult.h>

namespace rocks {

// RenderTraceSubsystem::TraceComponents 하나의 답이다. error, hit, physicalMaterial, component,
// section의 뜻은 SceneSurfaceMaterialTraceResult와 같다.
struct RenderTraceResult : SceneSurfaceMaterialTraceResult {
    // 물리 재질의 표면 종류다(PhysicalMaterial::surfaceType — HitResult::surfaceType과 같은 값).
    // 물리 재질이 없으면 기본 표면이다. 물리 재질을 읽지 못하면 Warning을 남기고 기본 표면이다.
    uint8 surfaceType = DefaultPhysicalSurface;
};

} // namespace rocks

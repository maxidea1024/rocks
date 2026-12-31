#pragma once

#include <Config/CVar.h>

// 렌더 LOD 공용 CVar다(Docs/Design/EngineRuntime 30.9절·38.12절). 정의·등록은
// WorldIntegrationSettings.cpp다.
namespace rocks::render_lod_settings {

// UE r.ForceLOD 기본값이다(−1이면 고정하지 않는다).
inline constexpr int32 DefaultForceLod = -1;

// UE r.StaticMeshLODDistanceScale 기본값이다. 정적 메시의 LOD 문턱에 곱한다.
inline constexpr float DefaultStaticMeshDistanceScale = 1.0f;
// UE r.SkeletalMeshLODRadiusScale 기본값이다. 스킨 메시의 화면 반지름에 곱한다.
inline constexpr float DefaultSkeletalMeshRadiusScale = 1.0f;

// UE r.LumenScene.SurfaceCache.MeshTargetScreenSize 기본값이다. 간접 메시의 LOD를 고른다.
inline constexpr float DefaultIndirectMeshTargetScreenSize = 0.15f;

extern CVar<int32> ForceLodVar;
extern CVar<float> StaticMeshDistanceScaleVar;
extern CVar<float> SkeletalMeshRadiusScaleVar;
extern CVar<float> IndirectMeshTargetScreenSizeVar;

// 지금 값이다. CVar는 설정 문맥이 묶인 스레드에서만 읽을 수 있으므로, 문맥 없이 장면을 만드는
// 호스트(시험·도구)에서는 기본값이다. ForcedLod는 음수를 모두 DefaultForceLod로 준다.
int32 ForcedLod() noexcept;
float StaticMeshDistanceScale() noexcept;
float SkeletalMeshRadiusScale() noexcept;
float IndirectMeshTargetScreenSize() noexcept;

} // namespace rocks::render_lod_settings

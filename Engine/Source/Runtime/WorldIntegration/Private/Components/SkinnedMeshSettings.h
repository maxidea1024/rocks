#pragma once

#include <Config/CVar.h>

// skinned 메시 CVar다(Docs/Design/EngineRuntime 38.7절). 정의·등록은
// WorldIntegrationSettings.cpp다.
namespace rocks::skinned_mesh_settings {

// UE r.SkeletalMeshLODBias 기본값이다.
inline constexpr int32 DefaultLodBias = 0;
// UE r.MorphTarget.MaxBlendWeight 기본값(URendererSettings::MorphTargetMaxBlendWeight)이다.
inline constexpr float DefaultMorphTargetMaxBlendWeight = 5.0f;

extern CVar<int32> LodBiasVar;
extern CVar<float> MorphTargetMaxBlendWeightVar;

// 지금 값이다. 설정 문맥 없이 장면을 만드는 호스트(시험·도구)에서는 기본값이다.
int32 LodBias() noexcept;

} // namespace rocks::skinned_mesh_settings

#pragma once

#include <Config/CVar.h>

// 래그돌 CVar다(Docs/Design/PhysicsModule 9.9.9절). 정의·등록은 WorldIntegrationSettings.cpp다.
namespace rocks::ragdoll_settings {

// UE p.RagdollPhysics 기본값(1 — physics asset body를 모두 만든다)이다.
inline constexpr bool DefaultRagdollEnabled = true;

// 거짓이면 SkeletalMeshComponent가 물리 상태를 만들 때 루트 body만 장면 body로 만든다. 만들 때만
// 읽으므로 바꿔도 있는 래그돌은 그대로다.
extern CVar<bool> RagdollEnabledVar;

} // namespace rocks::ragdoll_settings

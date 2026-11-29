#pragma once

#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <World/SceneComponent.h>

namespace rocks {

// StaticMeshComponent의 로드 사본이다(Docs/Design/EngineRuntime 30.3·33.5절). 메시 에셋에서 값만
// 복사하고 에셋 객체를 쥐지 않는다(Registry 수명이 다르다 — ERD61). 시스템마다 자기 몫 필드를
// 더한다(물리 충돌 — PhysicsModule PH6c2, 렌더 메시 데이터·섹션 머티리얼 — RenderBase RS0b).
//
// 사용 예(로드 통지 — 에셋 범위 안에서 채우고, 범위를 나와 컴포넌트에 넣는다):
//   StaticMeshLoadInfo info;
//   if (ReadStaticMeshLoadInfo(mesh, info)) { /* World::With 안에서 ApplyLoadedMeshInfo */ }
struct StaticMeshLoadInfo {
    // 메시 지역 공간의 확장 bounds다(UE GetBounds = ExtendedBounds — 원점·extent·반지름, cm).
    ComponentBounds bounds{};
    // 메시 머티리얼 슬롯 수다.
    usize materialSlotCount = 0;
};

// mesh에서 사본을 채운다(30.3절 — StaticMeshExtendedBounds와 슬롯 수). 에셋 Registry 접근 범위
// 안에서 부른다. 시스템별 채우기를 차례로 부르는 한 자리다(33.5절). 실패하면 out은 그대로다(지금은
// 실패가 없다 — 할당하는 필드가 더해지면 할당 실패).
ROCKS_WORLDINTEGRATION_API Result<void> ReadStaticMeshLoadInfo(const StaticMesh& mesh,
                                                               StaticMeshLoadInfo& out) noexcept;

} // namespace rocks

#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeMeshLodSelection.h>
#include <Plume/PlumeMeshPivotOffsetSpace.h>

namespace rocks {

// 메시 목록 풀이가 만든 그릴 메시 하나다(UE FNiagaraRenderableStaticMesh·FMeshData — Docs/Design/
// Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.6절).
// - sourceIndex: 설정 메시 원소 번호다(입자 MeshIndex·Emitter 메시 번호가 가리키는 번호).
// - mesh: 고른 정적 메시(User 객체가 먼저)다.
// - lodSelection·firstLod·lodCount: LOD 범위다. lodCount 0이면 그리지 않는다(렌더러는 남음).
// - perParticleOpenEnds: PerParticle이면 참이다(첫 LOD 위 경계·마지막 LOD 아래 경계 없음 — PU7e가
//   화면 크기에 반영).
// - lodDistanceFactor: Fixed가 아닐 때만 뜻이 있다.
// - screenSizes: LOD 구간 [firstLod, firstLod + lodCount)마다 화면 크기다(lodCount개).
// - materials: 메시 슬롯마다 머티리얼이다(덮어쓰기 적용 뒤 — 빈 handle은 기본 Surface 머티리얼).
// 나머지는 설정 원소의 같은 이름 필드다.
//
// 사용 예:
//   for (const PlumeMeshEntry& entry : entries) { draw(entry.mesh, entry.firstLod); }
//
// 수명: 배열은 allocator에서 빌린다.
struct PlumeMeshEntry {
    explicit PlumeMeshEntry(Allocator& allocator) noexcept
        : screenSizes(allocator), materials(allocator) {
    }

    int32 sourceIndex = 0;
    ObjectHandle mesh{};
    PlumeMeshLodSelection lodSelection = PlumeMeshLodSelection::Fixed;
    int32 firstLod = 0;
    int32 lodCount = 0;
    bool perParticleOpenEnds = false;
    float lodDistanceFactor = 1.0f;
    Vec3 scale = Vec3(1.0f, 1.0f, 1.0f);
    Quat rotation = Quat::Identity();
    Vec3 pivotOffset = Vec3(0.0f, 0.0f, 0.0f);
    PlumeMeshPivotOffsetSpace pivotOffsetSpace = PlumeMeshPivotOffsetSpace::Mesh;
    Array<float> screenSizes;
    Array<ObjectHandle> materials;
};

} // namespace rocks

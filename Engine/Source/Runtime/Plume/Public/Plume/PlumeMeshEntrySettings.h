#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeMeshLodMode.h>
#include <Plume/PlumeMeshPivotOffsetSpace.h>

namespace rocks {

// 실행 설정이 복사한 메시 원소 하나다(PlumeMeshRendererMesh 사본 — Docs/Design/Plume/10-Renderers/
// 10.17-Pu7dMeshPrep.ko.md 10.17.5절). 렌더러 객체를 프레임 사이에 빌리지 않으려고 값만 갖는다.
// - mesh: explicit 메시 handle이다(약한 참조 — 살아 있는지는 풀이가 찾기로 본다).
// - meshUser: 메시 binding을 푼 User 매개변수 이름이다(비면 없음).
// - rotation: UE FQuat4f(Rotation.Quaternion())다.
// 나머지는 PlumeMeshRendererMesh의 같은 이름 필드다(float로 좁힌 값).
//
// 사용 예:
//   const PlumeMeshEntrySettings& entry = settings.meshes[0];
//   if (!entry.meshUser.IsEmpty()) { /* User 객체가 explicit 메시보다 먼저다 */ }
//
// 수명: meshUser는 allocator에서 빌린다.
struct PlumeMeshEntrySettings {
    explicit PlumeMeshEntrySettings(Allocator& allocator) noexcept : meshUser(allocator) {
    }

    ObjectHandle mesh{};
    String meshUser;
    Vec3 scale = Vec3(1.0f, 1.0f, 1.0f);
    Quat rotation = Quat::Identity();
    Vec3 pivotOffset = Vec3(0.0f, 0.0f, 0.0f);
    PlumeMeshPivotOffsetSpace pivotOffsetSpace = PlumeMeshPivotOffsetSpace::Mesh;
    PlumeMeshLodMode lodMode = PlumeMeshLodMode::LodLevel;
    int32 lodLevel = 0;
    int32 lodBias = 0;
    float lodDistanceFactor = 1.0f;
    bool useLodRange = false;
    IntVec2 lodRange = IntVec2(0, 0);
};

} // namespace rocks

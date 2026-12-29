#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// SkeletalMeshPort의 이름·판이다(Docs/Design/Plume/09-DataPorts/09.21-Pu8g4SkeletalMeshPort.ko.md
// 9.21.3절 — UE NDISkeletalMesh_*.cpp 앞머리 FSkeletalMeshInterfaceHelper 이름의 문자열 그대로).
// 서술 테이블과 실행 객체가 같이 쓴다.
namespace rocks::skeletal_mesh_port {

inline constexpr StringView Type = "SkeletalMeshPort";
inline constexpr StringView MemberPin = "SkeletalMesh";

// 함수 판이다(UE FNiagaraSkelMeshDIFunctionVersion::LatestVersion = AddBoneScale).
inline constexpr uint32 FunctionVersion = 11;
// 판 올리기의 이름 단계다(UE InitialVersion·LargeWorldCoordinates 앞 단계 — 9.21.3절 1–3).
inline constexpr uint32 RandomInfoVersion = 1;
inline constexpr uint32 FilteredVertexVersion = 2;
inline constexpr uint32 FilteredSocketVersion = 3;

// VM slot 수다(타입마다 float·int 성분 수 — 9.8절).
inline constexpr uint32 Vec3Slots = 3;
inline constexpr uint32 QuatSlots = 4;
inline constexpr uint32 RandInfoSlots = 3;
// GetSkinnedBoneData 출력: Position·Rotation·Scale·Velocity.
inline constexpr uint32 BoneDataSlots = 3 * Vec3Slots + QuatSlots;
// GetFilteredSocketTransform 출력: Translation·Rotation·Scale.
inline constexpr uint32 SocketTransformSlots = 2 * Vec3Slots + QuatSlots;
// GetPreSkinnedLocalBounds 출력: Center·ExtentsMin·ExtentsMax·Extents·Half Extents.
inline constexpr uint32 LocalBoundsSlots = 5 * Vec3Slots;
// PlumeMeshTriCoordinate(컴파일러 성분 차례 — BaryCoord xyz 다음 Tri)다.
inline constexpr uint32 TriCoordSlots = Vec3Slots + 1;
inline constexpr uint32 ColorSlots = 4;
inline constexpr uint32 Vec2Slots = 2;
// GetTriangleData·GetVertexData 출력: Position·Normal·Binormal·Tangent.
inline constexpr uint32 BindPoseSlots = 4 * Vec3Slots;
// Skinned 출력: Position·Velocity·Normal·Binormal·Tangent.
inline constexpr uint32 SurfaceSlots = 5 * Vec3Slots;
// GetSkinnedTriangleVertexData 출력: 꼭짓점 셋 × Skinned 출력.
inline constexpr uint32 TriangleVertexSlots = 3 * SurfaceSlots;

// 기타
inline constexpr StringView GetPreSkinnedLocalBounds = "GetPreSkinnedLocalBounds";

// 삼각형
inline constexpr StringView RandomTriCoord = "RandomTriCoord";
inline constexpr StringView IsValidTriCoord = "IsValidTriCoord";
inline constexpr StringView GetTriangleData = "GetTriangleData";
inline constexpr StringView GetTriangleIndices = "GetTriangleIndices";
inline constexpr StringView GetSkinnedTriangleData = "GetSkinnedTriangleData";
inline constexpr StringView GetSkinnedTriangleDataWS = "GetSkinnedTriangleDataWS";
inline constexpr StringView GetSkinnedTriangleDataInterpolated =
    "GetSkinnedTriangleDataInterpolated";
inline constexpr StringView GetSkinnedTriangleDataWSInterpolated =
    "GetSkinnedTriangleDataWSInterpolated";
inline constexpr StringView GetSkinnedTriangleVertexData = "GetSkinnedTriangleVertexData";
inline constexpr StringView GetSkinnedTriangleVertexDataWS = "GetSkinnedTriangleVertexDataWS";
inline constexpr StringView GetSkinnedTriangleVertexDataInterpolated =
    "GetSkinnedTriangleVertexDataInterpolated";
inline constexpr StringView GetSkinnedTriangleVertexDataWSInterpolated =
    "GetSkinnedTriangleVertexDataWSInterpolated";
inline constexpr StringView GetTriColor = "GetTriColor";
inline constexpr StringView GetTriUV = "GetTriUV";
inline constexpr StringView GetTriCoordVertices = "GetTriCoordVertices";
inline constexpr StringView RandomTriangle = "RandomTriangle";
inline constexpr StringView GetTriangleCount = "GetTriangleCount";
inline constexpr StringView RandomFilteredTriangle = "RandomFilteredTriangle";
inline constexpr StringView GetFilteredTriangleCount = "GetFilteredTriangleCount";
inline constexpr StringView GetFilteredTriangle = "GetFilteredTriangle";
inline constexpr StringView GetTriangleCoordAtUV = "GetTriangleCoordAtUV";
inline constexpr StringView GetTriangleCoordInAabb = "GetTriangleCoordInAabb";

// 정점
inline constexpr StringView GetVertexData = "GetVertexData";
inline constexpr StringView GetSkinnedVertexData = "GetSkinnedVertexData";
inline constexpr StringView GetSkinnedVertexDataWS = "GetSkinnedVertexDataWS";
inline constexpr StringView GetSkinnedVertexDataInterpolated = "GetSkinnedVertexDataInterpolated";
inline constexpr StringView GetSkinnedVertexDataInterpolatedWS =
    "GetSkinnedVertexDataInterpolatedWS";
inline constexpr StringView GetVertexColor = "GetVertexColor";
inline constexpr StringView GetVertexUV = "GetVertexUV";
inline constexpr StringView IsValidVertex = "IsValidVertex";
inline constexpr StringView RandomVertex = "RandomVertex";
inline constexpr StringView GetVertexCount = "GetVertexCount";
inline constexpr StringView IsValidFilteredVertex = "IsValidFilteredVertex";
inline constexpr StringView RandomFilteredVertex = "RandomFilteredVertex";
inline constexpr StringView GetFilteredVertexCount = "GetFilteredVertexCount";
inline constexpr StringView GetFilteredVertex = "GetFilteredVertex";

// 뼈
inline constexpr StringView GetSkinnedBoneData = "GetSkinnedBoneData";
inline constexpr StringView GetSkinnedBoneDataWS = "GetSkinnedBoneDataWS";
inline constexpr StringView GetSkinnedBoneDataInterpolated = "GetSkinnedBoneDataInterpolated";
inline constexpr StringView GetSkinnedBoneDataWSInterpolated = "GetSkinnedBoneDataWSInterpolated";
inline constexpr StringView IsValidBone = "IsValidBone";
inline constexpr StringView RandomBone = "RandomBone";
inline constexpr StringView GetBoneCount = "GetBoneCount";
inline constexpr StringView GetParentBone = "GetParentBone";
inline constexpr StringView RandomFilteredBone = "RandomFilteredBone";
inline constexpr StringView GetFilteredBoneCount = "GetFilteredBoneCount";
inline constexpr StringView GetFilteredBone = "GetFilteredBone";
inline constexpr StringView RandomUnfilteredBone = "RandomUnfilteredBone";
inline constexpr StringView GetUnfilteredBoneCount = "GetUnfilteredBoneCount";
inline constexpr StringView GetUnfilteredBone = "GetUnfilteredBone";

// 소켓
inline constexpr StringView RandomFilteredSocket = "RandomFilteredSocket";
inline constexpr StringView GetFilteredSocketCount = "GetFilteredSocketCount";
inline constexpr StringView GetFilteredSocketTransform = "GetFilteredSocketTransform";
inline constexpr StringView GetFilteredSocket = "GetFilteredSocket";
inline constexpr StringView RandomFilteredSocketOrBone = "RandomFilteredSocketOrBone";
inline constexpr StringView GetFilteredSocketOrBoneCount = "GetFilteredSocketOrBoneCount";
inline constexpr StringView GetFilteredSocketOrBone = "GetFilteredSocketOrBone";

} // namespace rocks::skeletal_mesh_port

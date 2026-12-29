#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// StaticMeshPort의 이름·판·성분 수다(Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md
// 9.20.3절 — UE NiagaraDataInterfaceStaticMesh.cpp 142–261의 이름 그대로). 서술 테이블과 실행
// 객체가 같이 쓴다. 성분 수는 VM slot 수다(입력마다 float 성분 → int 성분 차례 — 9.8절).
namespace rocks::static_mesh_port {

inline constexpr StringView Type = "StaticMeshPort";
inline constexpr StringView MemberPin = "StaticMesh";

// 함수 판이다(UE EDIFunctionVersion::LatestVersion = AddSocketVelocity).
inline constexpr uint32 FunctionVersion = 4;
// 판 올리기의 단계다(UE RefactoredV1·LargeWorldCoordinates2·AddSocketVelocity).
inline constexpr uint32 RefactoredVersion = 1;
inline constexpr uint32 PositionTypeVersion = 3;
inline constexpr uint32 SocketVelocityVersion = 4;

// 정점
inline constexpr StringView IsValidVertex = "IsValidVertex";
inline constexpr StringView RandomVertex = "RandomVertex";
inline constexpr StringView GetVertexCount = "GetVertexCount";
inline constexpr StringView GetVertex = "GetVertex";
inline constexpr StringView GetVertexWS = "GetVertexWS";
inline constexpr StringView GetVertexWSInterpolated = "GetVertexWSInterpolated";
inline constexpr StringView GetVertexColor = "GetVertexColor";
inline constexpr StringView GetVertexUV = "GetVertexUV";

// 삼각형
inline constexpr StringView IsValidTriangle = "IsValidTriangle";
inline constexpr StringView RandomTriangle = "RandomTriangle";
inline constexpr StringView GetTriangleCount = "GetTriangleCount";
inline constexpr StringView IsValidFilteredTriangle = "IsValidFilteredTriangle";
inline constexpr StringView RandomFilteredTriangle = "RandomFilteredTriangle";
inline constexpr StringView GetFilteredTriangleCount = "GetFilteredTriangleCount";
inline constexpr StringView GetFilteredTriangleAt = "GetFilteredTriangleAt";
inline constexpr StringView IsValidUnfilteredTriangle = "IsValidUnfilteredTriangle";
inline constexpr StringView RandomUnfilteredTriangle = "RandomUnfilteredTriangle";
inline constexpr StringView GetUnfilteredTriangleCount = "GetUnfilteredTriangleCount";
inline constexpr StringView GetUnfilteredTriangleAt = "GetUnfilteredTriangleAt";
inline constexpr StringView GetTriangle = "GetTriangle";
inline constexpr StringView GetTriangleWS = "GetTriangleWS";
inline constexpr StringView GetTriangleWSInterpolated = "GetTriangleWSInterpolated";
inline constexpr StringView GetTriangleColor = "GetTriangleColor";
inline constexpr StringView GetTriangleUV = "GetTriangleUV";
inline constexpr StringView GetTriangleIndices = "GetTriangleIndices";

// 소켓
inline constexpr StringView GetSocketCount = "GetSocketCount";
inline constexpr StringView GetFilteredSocketCount = "GetFilteredSocketCount";
inline constexpr StringView GetUnfilteredSocketCount = "GetUnfilteredSocketCount";
inline constexpr StringView RandomSocket = "RandomSocket";
inline constexpr StringView RandomFilteredSocket = "RandomFilteredSocket";
inline constexpr StringView RandomUnfilteredSocket = "RandomUnfilteredSocket";
inline constexpr StringView GetSocketTransform = "GetSocketTransform";
inline constexpr StringView GetSocketTransformWS = "GetSocketTransformWS";
inline constexpr StringView GetSocketTransformWSInterpolated = "GetSocketTransformWSInterpolated";
inline constexpr StringView GetFilteredSocketTransform = "GetFilteredSocketTransform";
inline constexpr StringView GetFilteredSocketTransformWS = "GetFilteredSocketTransformWS";
inline constexpr StringView GetFilteredSocketTransformWSInterpolated =
    "GetFilteredSocketTransformWSInterpolated";
inline constexpr StringView GetUnfilteredSocketTransform = "GetUnfilteredSocketTransform";
inline constexpr StringView GetUnfilteredSocketTransformWS = "GetUnfilteredSocketTransformWS";
inline constexpr StringView GetUnfilteredSocketTransformWSInterpolated =
    "GetUnfilteredSocketTransformWSInterpolated";
inline constexpr StringView GetFilteredSocket = "GetFilteredSocket";
inline constexpr StringView GetUnfilteredSocket = "GetUnfilteredSocket";

// 섹션
inline constexpr StringView IsValidSection = "IsValidSection";
inline constexpr StringView GetSectionTriangleCount = "GetSectionTriangleCount";
inline constexpr StringView RandomSectionTriangle = "RandomSectionTriangle";
inline constexpr StringView GetSectionTriangleAt = "GetSectionTriangleAt";
inline constexpr StringView GetFilteredSectionAt = "GetFilteredSectionAt";
inline constexpr StringView GetUnfilteredSectionAt = "GetUnfilteredSectionAt";
inline constexpr StringView GetSectionCount = "GetSectionCount";
inline constexpr StringView GetFilteredSectionCount = "GetFilteredSectionCount";
inline constexpr StringView GetUnfilteredSectionCount = "GetUnfilteredSectionCount";
inline constexpr StringView RandomSection = "RandomSection";
inline constexpr StringView RandomFilteredSection = "RandomFilteredSection";
inline constexpr StringView RandomUnfilteredSection = "RandomUnfilteredSection";

// 기타
inline constexpr StringView IsValid = "IsValid";
inline constexpr StringView GetPreSkinnedLocalBounds = "GetPreSkinnedLocalBounds";
inline constexpr StringView GetMeshBounds = "GetMeshBounds";
inline constexpr StringView GetMeshBoundsWS = "GetMeshBoundsWS";
inline constexpr StringView GetLocalToWorld = "GetLocalToWorld";
inline constexpr StringView GetLocalToWorldInverseTransposed = "GetLocalToWorldInverseTransposed";
inline constexpr StringView GetWorldVelocity = "GetWorldVelocity";
inline constexpr StringView SetInstanceIndex = "SetInstanceIndex";

// UV 찾기(PU8g3c — UE 236–239, 9.20.9절)
inline constexpr StringView GetTriangleCoordAtUV = "GetTriangleCoordAtUV";
inline constexpr StringView GetTriangleCoordInAabb = "GetTriangleCoordInAabb";
inline constexpr StringView BuildUvMapping = "BuildUvMapping";

// 옛 함수(판 0 이름에 Deprecated를 붙인 것 — UE 247–261)
inline constexpr StringView DeprecatedRandomSection = "DeprecatedRandomSection";
inline constexpr StringView DeprecatedRandomTriCoord = "DeprecatedRandomTriCoord";
inline constexpr StringView DeprecatedRandomTriCoordOnSection = "DeprecatedRandomTriCoordOnSection";
inline constexpr StringView DeprecatedGetVertexPosition = "DeprecatedGetVertexPosition";
inline constexpr StringView DeprecatedGetVertexPositionWS = "DeprecatedGetVertexPositionWS";
inline constexpr StringView DeprecatedGetTriPosition = "DeprecatedGetTriPosition";
inline constexpr StringView DeprecatedGetTriNormal = "DeprecatedGetTriNormal";
inline constexpr StringView DeprecatedGetTriTangents = "DeprecatedGetTriTangents";
inline constexpr StringView DeprecatedGetTriPositionWS = "DeprecatedGetTriPositionWS";
inline constexpr StringView DeprecatedGetTriNormalWS = "DeprecatedGetTriNormalWS";
inline constexpr StringView DeprecatedGetTriTangentsWS = "DeprecatedGetTriTangentsWS";
inline constexpr StringView DeprecatedGetTriColor = "DeprecatedGetTriColor";
inline constexpr StringView DeprecatedGetTriUV = "DeprecatedGetTriUV";
inline constexpr StringView DeprecatedGetTriPositionAndVelocityWS =
    "DeprecatedGetTriPositionAndVelocityWS";

// 성분 수(VM slot)다.
inline constexpr uint32 IntSlots = 1;
inline constexpr uint32 FloatSlots = 1;
inline constexpr uint32 Vec2Slots = 2;
inline constexpr uint32 Vec3Slots = 3;
inline constexpr uint32 ColorSlots = 4;
inline constexpr uint32 QuatSlots = 4;
inline constexpr uint32 MatrixSlots = 16;
// PlumeRandInfo(Seed1·Seed2·Seed3)다.
inline constexpr uint32 RandInfoSlots = 3;
// PlumeMeshTriCoordinate다: BaryCoord xyz(float 성분 먼저) 다음 Tri.
inline constexpr uint32 TriCoordSlots = 4;
inline constexpr uint32 TriCoordTriSlot = 3;
// Position·Velocity·Normal·Bitangent·Tangent다.
inline constexpr uint32 SurfaceSlots = 15;
// Triangle·BaryCoord다.
inline constexpr uint32 TriangleSampleSlots = 4;
// Position·Rotation·Scale·Velocity다.
inline constexpr uint32 SocketTransformSlots = 13;
// Center·ExtentsMin·ExtentsMax·Extents·Half Extents다.
inline constexpr uint32 LocalBoundsSlots = 15;
// 위 다섯 + OwnerToMeshVector다.
inline constexpr uint32 MeshBoundsSlots = 18;
// UV 찾기 출력(Triangle·BaryCoord·IsValid)과 입력(Enabled·UV·Tolerance, Enabled·UvMin·UvMax)이다.
inline constexpr uint32 UvLookupOutSlots = IntSlots + Vec3Slots + IntSlots;
inline constexpr uint32 UvAtInSlots = IntSlots + Vec2Slots + FloatSlots;
inline constexpr uint32 UvInAabbInSlots = IntSlots + 2 * Vec2Slots;

} // namespace rocks::static_mesh_port

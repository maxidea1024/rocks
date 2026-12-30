#pragma once

#include "PlumeMeshUvMapping.h"
#include "StaticMeshPortLoadState.h"
#include "StaticMeshPortSectionInfo.h"

#include <AssetRuntime/AssetManager.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Mesh/StaticMesh/StaticMeshLodVertices.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// BuildUvMapping 요청이 없다는 UV 셋 값이다(UE INDEX_NONE — 9.20.9절). VM이 −1을 넣어도 같은
// 뜻이다.
inline constexpr int32 StaticMeshPortNoUvSet = -1;

class AssetManager;
class PlumeSystemInstance;

// 메시 소켓 하나의 로컬 값이다(UE CachedSockets의 FTransform3f — 위치·회전·크기 float).
struct StaticMeshPortSocket {
    Vec3 location;
    Quat rotation = Quat::Identity();
    Vec3 scale = Vec3::One();
};

// StaticMeshPort 인스턴스 하나의 값이다(UE FInstanceData_GameThread — Docs/Design/Plume/
// 09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.5절). InitInstance가 만들고 DestroyInstance가
// 소멸시킨다. VM 함수는 이것만 읽는다(World를 읽지 않는다 — 9.17.2절 스레드). SetInstanceIndex만
// 변환 칸을 쓴다(RequiresSerial).
struct StaticMeshPortInstanceData {
    explicit StaticMeshPortInstanceData(Allocator& allocator) noexcept
        : meshPath(allocator), ismTransforms(allocator), filteredAndUnfilteredSections(allocator),
          sectionInfos(allocator), sockets(allocator), filteredAndUnfilteredSockets(allocator) {
    }

    const PlumeSystemInstance* instance = nullptr;
    // 찾은 컴포넌트(World handle — 없으면 빈 handle)와 메시다. 메시는 에셋·경로로 적고, User
    // 에셋 값에서 왔으면 그 객체 handle(에셋 Registry)도 적는다(9.20.4절 — 다시 찾기 비교).
    ObjectHandle sourceComponent;
    AssetId meshAsset;
    String meshPath;
    ObjectHandle meshObject;
    AssetManager* manager = nullptr;
    AssetLease lease;
    // 상주하지 않은 메시의 로드 요청이다(9.20.4절).
    LoadTicket pendingLoad;
    SharedPtr<StaticMeshPortLoadState> pendingState;
    Optional<StaticMeshLodVertices> lod;
    // 고른 렌더 LOD다(섹션·면적 가중 표 — lease가 있는 동안 유효, 메시가 없으면 null). 정점 창이
    // 없어도 (정점 없이 쿠킹) 섹션·표는 읽는다.
    const StaticMeshRenderLod* renderLod = nullptr;
    int32 lodIndex = -1;
    int32 lodCount = 0;
    int32 minLod = 0;
    bool meshValid = false;
    bool componentValid = false;
    // 변환 원천(UE SystemInstanceWorldTransform·LWCTileOffset·ISMTransforms). 앞 tick이 채우고
    // SetInstanceIndex는 이것만 읽는다.
    Transform systemWorldTransform = Transform::Identity();
    Transform componentWorldTransform = Transform::Identity();
    Vec3d tileOffset;
    Array<Transform> ismTransforms;
    // 시뮬레이션 tile 기준 float 변환이다(UE Transform·TransformInverseTransposed·Rotation과 이전
    // 값).
    Mat4 transform = Mat4::Identity();
    Mat4 transformInverseTransposed = Mat4::Identity();
    Quat rotation = Quat::Identity();
    Vec3 scale = Vec3::One();
    Mat4 prevTransform = Mat4::Identity();
    Mat4 prevTransformInverseTransposed = Mat4::Identity();
    Quat prevRotation = Quat::Identity();
    Vec3 prevScale = Vec3::One();
    float deltaSeconds = 0.0f;
    Vec3 physicsVelocity;
    Vec3 ownerToMeshVector;
    Vec3 boundsCenter;
    Vec3 boundsHalfExtent;
    int32 instanceIndex = -1;
    // 섹션(UE FilteredAndUnfilteredSections·NumFilteredSections·SectionInfos).
    Array<int32> filteredAndUnfilteredSections;
    int32 filteredSectionCount = 0;
    int32 filteredTriangleCount = 0;
    int32 unfilteredTriangleCount = 0;
    Array<StaticMeshPortSectionInfo> sectionInfos;
    bool areaWeighted = false;
    // 소켓(UE CachedSockets·FilteredAndUnfilteredSockets·NumFilteredSockets).
    Array<StaticMeshPortSocket> sockets;
    Array<uint16> filteredAndUnfilteredSockets;
    int32 filteredSocketCount = 0;
    bool warnedLoadFailed = false;
    bool warnedInstanceReadFailed = false;
    // UV(9.20.9절): 결합된 UV 찾기 함수가 있는가(UE UvMappingUsage), BuildUvMapping이 둔 UV 셋(−1 —
    // 아직 없음), tick이 연 매핑(World 캐시와 같이 쥠 — VM 함수는 읽기만).
    bool uvMappingUsed = false;
    int32 uvMappingSet = StaticMeshPortNoUvSet;
    SharedPtr<const PlumeMeshUvMapping> uvMapping;
    bool warnedUvMappingRows = false;
    bool warnedUvMappingSet = false;
    bool warnedUvMappingBuild = false;
};

} // namespace rocks

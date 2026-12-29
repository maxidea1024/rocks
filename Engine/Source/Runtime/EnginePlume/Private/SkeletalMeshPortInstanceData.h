#pragma once

#include "PlumeMeshUvMapping.h"
#include "PlumeSkinningData.h"
#include "StaticMeshPortLoadState.h"

#include <AnimationRuntime/PoseSkeleton.h>
#include <AssetRuntime/AssetManager.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/WeightedAliasTable.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <EnginePlume/PlumeSkeletalMeshSkinningMode.h>
#include <Mesh/SkeletalMesh/SkinnedMeshLodVertices.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AssetManager;
class PlumeSystemInstance;
struct SkeletalMeshRenderData;

// 삼각형 필터 모드다(Docs/Design/Plume/09-DataPorts/09.21-Pu8g4SkeletalMeshPort.ko.md 9.21.4절 —
// UE ENDISkeletalMesh_FilterMode): 영역 없음, 영역 하나, 영역 둘 이상.
enum class SkeletalMeshPortFilterMode : uint8 {
    None,
    SingleRegion,
    MultiRegion,
};

// 필터 소켓 하나다(9.21.5절 초기화 8 — UE FilteredSocketInfo). local은 뼈 상대 변환이고, bone이
// −1이면 local이 이미 component 공간 값이다.
struct SkeletalMeshPortSocket {
    Transform3f local;
    int32 bone = -1;
};

// SkeletalMeshPort 인스턴스 하나의 값이다(UE FNDISkeletalMesh_InstanceData — 9.21.5절).
// InitInstance가 만들고 DestroyInstance가 소멸시킨다. VM 함수는 이것과 쥔 공유 skinning 값만
// 읽는다(World를 읽지 않는다 — 9.17.2절 스레드).
struct SkeletalMeshPortInstanceData {
    explicit SkeletalMeshPortInstanceData(Allocator& allocator) noexcept
        : meshPath(allocator), samplingRegions(allocator), regionTable(allocator),
          filteredAndUnfilteredBones(allocator), filteredSockets(allocator) {
    }

    const PlumeSystemInstance* instance = nullptr;
    // 찾은 컴포넌트(World handle — 없으면 빈 handle)와 메시(에셋·경로)다(9.21.4절 찾기).
    ObjectHandle sourceComponent;
    AssetId meshAsset;
    String meshPath;
    // 찾기 1의 User 값 객체다(다시 찾기 비교 — 묶이지 않았거나 비면 빈 handle).
    ObjectHandle userObject;
    AssetManager* manager = nullptr;
    AssetLease lease;
    // 상주하지 않은 메시의 로드 요청이다(9.21.4절 상주 — 9.20.4절과 같다).
    LoadTicket pendingLoad;
    SharedPtr<StaticMeshPortLoadState> pendingState;
    // 고른 LOD 스킨 정점 창(없으면 CPU 정점 없음)과 렌더 LOD 번호다(UE CachedLODIdx).
    Optional<SkinnedMeshLodVertices> lod;
    int32 lodIndex = -1;
    // 메시 렌더 데이터(LOD 면적 표·쿠킹 영역 — 9.21.6절 삼각형·정점 함수)다. meshValid일 때만 둔다.
    // lease가 메시를 살리는 동안 유효하다(StaticMesh 포트 renderLod와 같다).
    const SkeletalMeshRenderData* renderData = nullptr;
    // 메시 검사를 통과한 메시 객체다(에셋 Registry — 다시 만들기 판단, 메시 없음이 된 실패도 그
    // 메시를 남긴다 — 9.21.4절 메시 검사).
    ObjectHandle meshObject;
    bool meshValid = false;
    bool componentValid = false;
    // 컴포넌트 로드 사본을 기다린다(9.21.5절 "사본이 아직 없음").
    bool waitingForCopy = false;
    // 초기화 때 본 컴포넌트 로드 사본 generation(없으면 0)이다.
    uint64 resolvedCopyGeneration = 0;
    // 뼈 목록(컴포넌트 사본 것 — aliasing, 또는 인스턴스가 만든 것)이다(9.21.5절 뼈 목록).
    SharedPtr<const PoseSkeleton> bones;
    // 공유 skinning(컴포넌트·짝 맞는 사본이 있고 모드가 None이 아닐 때만)과 결합 모드다(항목이
    // 없으면 None).
    SharedPtr<PlumeSkinningData> skinning;
    PlumeSkeletalMeshSkinningMode skinningMode = PlumeSkeletalMeshSkinningMode::None;
    // 등록 기록이다(UE FSkeletalMeshSkinningDataUsage — 해제는 이것만 내린다).
    int32 registeredLod = -1;
    bool registeredMatrix = false;
    bool registeredPreSkin = false;
    // 영역(UE SamplingRegionIndices·SamplingRegionAreaWeightedSampler — 9.21.4절)이다. 번호는 메시
    // 영역 번호(쿠킹 영역 값과 같은 차례)다. regionTable은 영역 둘 이상이 모두 면적 가중일 때만
    // 채운다(무게 = 영역 면적 표 무게 합).
    Array<int32> samplingRegions;
    math::WeightedAliasTable regionTable;
    SkeletalMeshPortFilterMode filterMode = SkeletalMeshPortFilterMode::None;
    bool areaWeighted = false;
    // 변환 원천과 시뮬레이션 tile 기준 float 변환(지금·이전)이다(9.20.5절과 같은 칸).
    Transform systemWorldTransform = Transform::Identity();
    Transform componentWorldTransform = Transform::Identity();
    Vec3d tileOffset;
    Mat4 transform = Mat4::Identity();
    Mat4 transformInverseTransposed = Mat4::Identity();
    Quat rotation = Quat::Identity();
    Vec3 scale = Vec3::One();
    Mat4 prevTransform = Mat4::Identity();
    Mat4 prevTransformInverseTransposed = Mat4::Identity();
    Quat prevRotation = Quat::Identity();
    Vec3 prevScale = Vec3::One();
    // 이전 → 지금 World 프레임 dt(속도 — 9.21.6절)와 변환을 마지막으로 바꾼 World 프레임 번호다.
    float frameDeltaSeconds = 0.0f;
    uint64 transformFrame = 0;
    // UE PreSkinnedLocalBoundsCenter·Extents(전체 크기 — 반 크기 × 2)다.
    Vec3 boundsCenter;
    Vec3 boundsExtents;
    // 뼈 필터(UE
    // ExcludedBoneIndex·NumFilteredBones·NumUnfilteredBones·FilteredAndUnfilteredBones)다. 목록은
    // filteredBones가 비지 않았을 때만 채운다(앞쪽 = 필터 뼈, 뒤쪽 = 나머지).
    int32 excludedBone = -1;
    int32 filteredBoneCount = 0;
    int32 unfilteredBoneCount = 0;
    Array<uint16> filteredAndUnfilteredBones;
    // 소켓(UE FilteredSocketInfo·FilteredSocketBoneOffset — 오프셋 = 뼈 수)이다.
    Array<SkeletalMeshPortSocket> filteredSockets;
    int32 filteredSocketBoneOffset = 0;
    // UV(9.21.8절 — PU8g4d가 채운다).
    bool uvMappingUsed = false;
    SharedPtr<const PlumeMeshUvMapping> uvMapping;
    bool warnedUserType = false;
    bool warnedLoadFailed = false;
};

} // namespace rocks

#pragma once

#include <AnimationRuntime/AnimationBoneCurve.h>
#include <AnimationRuntime/AnimationBoneMask.h>
#include <AnimationRuntime/Composition/AnimationSlotGroups.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/SkeletonBoneTable.h>
#include <Collision/BodyMaterial.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Core/Containers/Array.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Mesh/SkeletalMesh/SkeletalMeshPerPolySource.h>
#include <Mesh/SkeletalMesh/SkinnedMorphTarget.h>
#include <World/SceneComponent.h>
#include <WorldIntegration/Components/SkinnedMeshCloth.h>
#include <WorldIntegration/Components/TriangleMeshDeferral.h>
#include <WorldIntegration/Meshes/MeshLodSelection.h>
#include <WorldIntegration/Physics/PhysicsAssetShared.h>

namespace rocks {

class NamePool;
class ObjectRegistry;
class Package;
class SkeletalMesh;
class Skeleton;

// 쿠킹 LOD 하나의 렌더 몫이다(Docs/Design/EngineRuntime 38.5절 — SkinnedRenderLod에서 복사).
struct SkinnedMeshLodInfo {
    explicit SkinnedMeshLodInfo(Allocator& allocator) noexcept
        : requiredBones(allocator), boneMap(allocator), morphTargets(allocator),
          morphDriven(allocator), clothDataIndices(allocator) {
    }

    // 평가할 메시 본 번호(오름차순)다.
    Array<uint16> requiredBones;
    // skinning 행렬 순서의 메시 본 번호다(LOD 통합 bone map).
    Array<uint16> boneMap;
    // morph target(이름·항목 수 — 렌더가 쓰는 stream 자리 그대로)과 morph 커브로 움직이는지다.
    Array<SkinnedMorphTarget> morphTargets;
    Array<bool> morphDriven;
    // 그 LOD 천 섹션의 천 데이터 번호다(섹션 차례 — LOD 안에서 겹치지 않는다). 비면 그 LOD에 천이
    // 없다(Docs/Design/ClothSimulation 13.3.3절·13.3.14절).
    Array<uint32> clothDataIndices;
    // 그릴 데이터가 있는지다(정점 수 > 0 — UE GetNumVertices, 최소 LOD 고르기 38.7절).
    bool hasData = false;
};

// 같은 skinned 메시 객체를 읽은 컴포넌트들이 나누는 로드 사본이다(38.5절, ERD106 — 33.5절 공유
// 값). 만든 뒤 바꾸지 않는다. 두 몫이다:
//   pose 몫(늘 있다): bones·bounds·meshMinLod·머티리얼 슬롯·morphCurves. 빈 메시(본도 렌더 LOD도
//     없음)는 본이 0개다.
//   렌더 몫(쿠킹 데이터가 있을 때): lods·inverseBindMatrices. 편집기 패키지는 비어 있다.
//   천 몫(렌더 몫이 있을 때 — ClothSimulation 13.3.14절): cloth·LOD clothDataIndices.
//
// 사용 예(로드 통지 안 — 33.4절):
//   auto shared = ready.loader->FindShared<SkinnedMeshShared>(ready);
//   // 없으면: ReadSkinnedMeshShared(mesh, skeleton, &package, &registry, *made) 뒤 AddShared
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 만든 뒤에는 여러 스레드가 읽어도 된다.
struct SkinnedMeshShared final : ComponentAssetShared {
    explicit SkinnedMeshShared(Allocator& allocator) noexcept
        : bones(allocator), skeletonBones(allocator), curveNames(allocator),
          linkedCurves(allocator), boneMasks(allocator), slotGroups(allocator),
          renderSlotMaterials(allocator), morphCurves(allocator), materialCurves(allocator),
          lods(allocator), lodThresholds(allocator), inverseBindMatrices(allocator),
          slotBodyMaterials(allocator), cloth(allocator) {
    }

    // 렌더 몫이 있는지다(LOD가 하나 이상).
    bool HasRenderData() const noexcept {
        return !lods.IsEmpty();
    }

    // 메시 본·가상 본·소켓·참조 pose다(AR1).
    PoseSkeleton bones;
    // 메시 스켈레톤의 본 표다(가지 마스크를 만든다 — Docs/Design/AnimationRuntime 7.9.2절).
    SkeletonBoneTable skeletonBones;
    // 스켈레톤의 커브 이름이다. 스켈레톤에 적힌 차례다.
    Array<Name> curveNames;
    // 본에 연결한 스켈레톤 커브다. 메시에 없는 본은 뺀다.
    Array<AnimationBoneCurve> linkedCurves;
    // 메시 스켈레톤의 블렌드 마스크다(BlendMask 방식의 프로필). 다른 방식은 bones에 있다.
    Array<AnimationBoneMask> boneMasks;
    // 메시 스켈레톤의 애니메이션 슬롯과 그 그룹이다. names가 없으면 비어 있다.
    Array<AnimationSlotGroupMember> slotGroups;
    // 메시 지역 공간의 확장 bounds다(UE USkinnedAsset::GetBounds, cm).
    ComponentBounds bounds;
    // 메시 최소 LOD(플랫폼 기본값 — UE GetMinLodIdx)다.
    int32 meshMinLod = 0;
    // 메시 머티리얼 슬롯 수와 슬롯 머티리얼 에셋 id다(대표 에셋이 아니면 null).
    usize materialSlotCount = 0;
    Array<AssetId> renderSlotMaterials;
    // 스켈레톤이나 메시의 커브 정보에 morph 표시가 있는 커브 이름이다(겹치지 않는다 —
    // AnimationRuntime 9.3절).
    Array<Name> morphCurves;
    // 위와 같은 곳에 머티리얼 표시가 있는 커브 이름이다(겹치지 않는다).
    Array<Name> materialCurves;
    // 쿠킹 LOD 순 렌더 몫이다.
    Array<SkinnedMeshLodInfo> lods;
    // 쿠킹 LOD 순 화면 크기 문턱이다(EngineRuntime 30.9.4절 — lods와 길이가 같다).
    Array<SkinnedMeshLodThreshold> lodThresholds;
    // LOD 0에 Polyte가 있다(렌더 몫이 있을 때만 — Docs/Design/Polyte 8.1절).
    bool hasPolyte = false;
    // 메시 본 수 × SkinnedInverseBindMatrixBytes byte다(렌더 몫이 있을 때만).
    Array<uint8> inverseBindMatrices;
    // 만들 때마다 늘어나는 프로세스 단위 번호다(skinning 이력 키 — ERD109). 0은 쓰지 않는다.
    uint64 generation = 0;
    // 이 사본을 만든 대표 메시 객체다(로더 통지 ComponentAssetReady::object — 로더의 공유 값 키,
    // 다시 로드하면 바뀐다). 같은 메시를 따로 연 쪽이 같은 판인지 대조한다(Docs/Design/Plume/
    // 09-DataPorts/09.21.7-Pu8g4Foundation.ko.md — Plume 공유 skinning). 시험이 손으로 만든
    // 사본은 null일 수 있다(대조가 늘 실패한다).
    ObjectHandle sourceMesh;
    // 메시 스켈레톤의 대표 에셋 id다(단일 클립 스켈레톤과 대조 — 38.10절 ERD110). 대표 에셋이
    // 아니면 null이다.
    AssetId skeleton;
    // 메시를 읽은 Registry의 이름 pool이다(없으면 null). 본·소켓 이름 원문 질의가 TryFind로 쓴다
    // (38.6절 — 그 pool이 사본보다 오래 산다).
    NamePool* names = nullptr;
    // 메시의 후처리 애니메이션 그래프와 그것이 도는 마지막 LOD다(Docs/Design/AnimationGraph
    // 19.9절). 메시에 없으면 null이다. 자료는 컴포넌트가 로드한다.
    AssetId postProcessGraph;
    int32 postProcessMaxLod = -1;
    // 메시 physics asset의 로드 사본이다(PhysicsModule 9.3·9.5절 — 메시 로드 통지가 같은 에셋
    // 범위에서 읽는다). 메시에 없거나 읽지 못하면 null이다(읽기 실패는 Warning — 메시는 그대로
    // 쓴다).
    SharedPtr<const PhysicsAssetShared> physicsAsset;
    // 메시 per-poly 충돌 칸(UE USkeletalMesh::bEnablePerPolyCollision)과 그 원천이다(PhysicsModule
    // 9.9.1절). 칸이 참이고 LOD 0을 읽었으면 원천(삼각형 하나 이상)이 있고, 못 읽었으면 null이며
    // 이유가 perPolyDeferral이다(칸이 거짓이거나 쿠킹한 빈 메시면 None).
    bool perPolyCollisionEnabled = false;
    SharedPtr<const SkeletalMeshPerPolySource> perPolyCollision;
    TriangleMeshDeferral perPolyDeferral = TriangleMeshDeferral::None;
    // 슬롯 머티리얼마다 물리 재질 값이다(PhysicsModule 9.9.12절 PH9e13a — 뼈 body·per-poly body
    // 대체 재질은 슬롯 0, per-poly 삼각형 재질은 그 슬롯, 정적 메시 슬롯 재질과 같은 규칙).
    // registry가 없으면 비어 있다(그때 슬롯은 기본 재질).
    Array<BodyMaterial> slotBodyMaterials;
    // 메시 천 데이터 번호 순 천 몫이다(길이 = 메시 천 수 — ClothSimulation 13.3.14절). 렌더 몫이
    // 없거나 천 자료를 쓸 수 없으면(Warning — CXD35) 비고 모든 LOD clothDataIndices도 빈다.
    Array<SkinnedMeshCloth> cloth;
};

// 메시·스켈레톤에서 공유 사본을 채운다(38.5절). package는 렌더 몫 bulk를 읽을 outermost
// Package이고, registry는 슬롯 머티리얼 id를 읽을 에셋 Registry다(null이면 슬롯 머티리얼은
// null). 둘 다 그 Registry 소유 스레드에서 부른다.
//
// 오류: 본 계층 손상(ValidateBoneHierarchy — 메시·스켈레톤), PoseSkeleton 만들기 실패(그 오류 —
// failure·report는 Warning으로 남긴다), 할당 실패. 렌더 몫이
// 손상이거나(ValidateSkeletalMeshRenderData) bulk를 읽지 못하면(패키지 없음·sidecar·크기 불일치)
// Warning을 남기고 렌더 몫만 비운다(pose 몫은 남는다 — 조용히 넘기지 않는다). 천 자료(검증·천
// physics asset)를 쓸 수 없으면 Warning을 남기고 천 몫만 비운다(ClothSimulation 13.3.14절).
ROCKS_WORLDINTEGRATION_API Result<void>
ReadSkinnedMeshShared(const SkeletalMesh& mesh, const Skeleton& skeleton, const Package* package,
                      ObjectRegistry* registry, SkinnedMeshShared& out) noexcept;

} // namespace rocks

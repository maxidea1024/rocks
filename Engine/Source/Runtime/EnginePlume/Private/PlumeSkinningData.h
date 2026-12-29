#pragma once

#include <AnimationRuntime/SkinningMatrix.h>
#include <AssetRuntime/AssetManager.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Mesh/SkeletalMesh/SkinnedMeshLodVertices.h>
#include <Object/ObjectHandle.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks {

// PreSkin LOD 하나의 미리 스키닝한 값이다(Docs/Design/Plume/09-DataPorts/
// 09.21.7-Pu8g4Foundation.ko.md "9.21.5절 공유 skinning의 PreSkin 값" — UE
// FSkeletalMeshSkinningData LOD 버퍼). 정점마다 위치와 접선 기저 X·Y·Z를 지금·이전 둘로 둔다(정점
// 수 길이). 크기는 첫 PreSkin 등록 때 한 번 잡고 tick은 값만 바꾼다.
struct PlumeSkinnedLod {
    explicit PlumeSkinnedLod(Allocator& allocator) noexcept
        : positions{Array<Vec3>(allocator), Array<Vec3>(allocator)},
          tangentX{Array<Vec3>(allocator), Array<Vec3>(allocator)},
          tangentY{Array<Vec3>(allocator), Array<Vec3>(allocator)},
          tangentZ{Array<Vec3>(allocator), Array<Vec3>(allocator)} {
    }

    Array<Vec3> positions[2];
    Array<Vec3> tangentX[2];
    Array<Vec3> tangentY[2];
    Array<Vec3> tangentZ[2];
};

// 공유 skinning의 렌더 LOD 하나다(9.21.5절 — UE FSkeletalMeshSkinningData::FLODData). 사용자가
// 있을 때만 값을 둔다. vertices는 lease가 살리는 PreSkin 정점 창이다(lease 회수 뒤 비운다).
struct PlumeSkinningLod {
    explicit PlumeSkinningLod(Allocator& allocator) noexcept
        : matrices{Array<SkinningMatrix>(allocator), Array<SkinningMatrix>(allocator)},
          preSkinned(allocator) {
    }

    // SkinOnTheFly·PreSkin 사용자 수와 PreSkin 사용자 수다.
    uint32 matrixUsers = 0;
    uint32 preSkinUsers = 0;
    // LOD boneMap 차례의 skinning 행렬(지금·이전 — 사용자가 있을 때만, 길이 = boneMap)이다.
    Array<SkinningMatrix> matrices[2];
    // PreSkin 정점 소스(창이 없을 때 PreSkin 등록이 연다 — lease 회수 뒤 비움)와 그것을 살리는 메시
    // lease 복제다.
    Optional<SkinnedMeshLodVertices> vertices;
    AssetLease lease;
    PlumeSkinnedLod preSkinned;
};

// 스킨 메시 컴포넌트 하나의 skinning 값(지금·이전)이다(UE FSkeletalMeshSkinningData — 9.21.5절).
// World 캐시(PlumeSkinningDataCache)가 (컴포넌트, 로드 사본)마다 하나를 만들고 포트 인스턴스가
// SharedPtr로 쥔다. 등록·해제·tick은 게임 스레드가 하고 VM worker는 같은 phase 안에서 읽기만 한다
// (9.21.5절 "동시성 불변식" — lock이 없다).
//
// 수명: mesh(로드 사본)를 쥐므로 inverse bind·boneMap·뼈 목록이 항목과 함께 산다.
struct PlumeSkinningData {
    explicit PlumeSkinningData(Allocator& allocator) noexcept
        : componentSpace{Array<Transform3f>(allocator), Array<Transform3f>(allocator)},
          lods(allocator) {
    }

    // 지금 쪽 번호다(0·1 — 이전은 반대쪽).
    uint32 Current() const noexcept {
        return current;
    }

    uint32 Previous() const noexcept {
        return current ^ 1u;
    }

    ObjectHandle component;
    // 만들 때 컴포넌트 로드 사본과 그 generation이다.
    SharedPtr<const SkinnedMeshShared> mesh;
    uint64 meshGeneration = 0;
    uint32 current = 0;
    // 뼈마다 component 공간 값(PoseSkeleton 번호 — 길이 = 뼈 수)이다.
    Array<Transform3f> componentSpace[2];
    // 렌더 LOD 수 길이다.
    Array<PlumeSkinningLod> lods;
    // 마지막으로 tick(건너뜀 포함)한 World 프레임 번호다. 0은 아직이다.
    uint64 tickedFrame = 0;
    // 지금 값이 이 mesh로 채워져 있다.
    bool valid = false;
    // tick 중 뼈 길이 어긋남 Warning을 냈다(항목마다 한 번).
    bool warnedLength = false;
};

} // namespace rocks

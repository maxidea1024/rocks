#pragma once

#include <Cloth/ClothCollisionSourceShapes.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Object/ObjectHandle.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>
#include <WorldIntegration/Physics/PhysicsAssetShared.h>

// 스켈레탈 메시 컴포넌트의 천 충돌 원천 목록이다(Docs/Design/ClothSimulation 13.4.3절 — UE
// USkeletalMeshComponent::ClothCollisionSources). 컴포넌트가 처음 원천을 더할 때 만들고 천
// 인스턴스와 따로 산다. 게임 스레드 전용이다.
namespace rocks {

struct SkeletalMeshClothSources {
    // 원천의 pose 확정 알림이 켜는 칸이다(CXD40). 원천은 이 칸의 약한 lambda만 든다 — 항목이
    // 사라지면 칸도 사라져 원천 delegate는 부르지 않고 정리된다.
    struct Notice {
        bool notified = false;
    };

    // 원천 항목 하나다(UE FClothCollisionSource).
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : shapes(allocator) {
        }

        // 원천 SkeletalMeshComponent다(천 컴포넌트 자신일 수 있다).
        ObjectHandle component;
        // 원천 physics asset 로드 사본이다(같은 쌍 판정은 주소 — 13.4.3절).
        SharedPtr<const PhysicsAssetShared> physicsAsset;
        SharedPtr<Notice> notice;
        // 원천 RegisterOnBoneTransformsFinalized handle이다.
        DelegateHandle finalizedHandle;
        // 원천 메시 뼈에 묶은 캐시와 묶은 메시다(UE CachedSpheres·CachedSkeletalMesh — 13.4.4절).
        ClothCollisionSourceShapes shapes;
        WeakPtr<const SkinnedMeshShared> cachedMesh;
        bool cached = false;
    };

    explicit SkeletalMeshClothSources(Allocator& allocator) noexcept : entries(allocator) {
    }

    // 등록 차례다(외부 목록에 덧붙이는 차례 — 3.11절).
    Array<Entry> entries;
};

} // namespace rocks

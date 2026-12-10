#pragma once

#include <AssetRuntime/BulkData.h>
#include <Collision/BodySettings.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <PhysicsAssets/PhysicsAsset/BodyCollisionResponse.h>
#include <PhysicsAssets/PhysicsAsset/BodyPhysicsType.h>
#include <PhysicsAssets/PhysicsAsset/PhysicalAnimationProfile.h>
#include <PhysicsAssets/SimpleCollision.h>

namespace rocks {

// physics asset의 뼈 body 하나다(UE USkeletalBodySetup — Docs/Design/PhysicsModule 9.3절). 형상은
// 뼈 공간(cm)이고, 컴포넌트가 뼈 위치에 body를 만든다(9.5절). 참조 struct라 목록은
// StructRefArray<PhysicsAssetBody>다(physicalMaterial이 ObjectRef).
//
// 사용 예(에셋 Borrow 안 — 원소 추가는 Registry가 한다):
//   auto index = registry.AddElement(access, asset, value.bodies);
//   PhysicsAssetBody& body = value.bodies[index.Value()];
//   body.boneName = pelvis;
//   CollisionCapsule capsule;
//   (void)body.geometry.capsules.TryPushBack(capsule);
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다(참조 필드 쓰기는 Registry가 한다).
ROCKS_STRUCT()
struct PhysicsAssetBody {
    ROCKS_GENERATED_BODY()

    explicit PhysicsAssetBody(Allocator& allocator) noexcept
        : geometry(allocator), settings(allocator), physicalAnimationProfiles(allocator),
          cookedConvexes(allocator) {
    }

    // body를 붙일 뼈 이름이다(UE BoneName — 에셋 안에서 하나, 빈 이름 불가).
    ROCKS_PROPERTY(Edit, Category = "Body Setup") Name boneName;
    ROCKS_PROPERTY(Edit, Category = "Physics",
                   Help = "Default follows the component, Kinematic follows the animation, "
                          "Simulated always simulates.")
    BodyPhysicsType physicsType = BodyPhysicsType::Default;
    ROCKS_PROPERTY(Edit, Category = "Physics",
                   Help = "Whether the body collides with other bodies.")
    BodyCollisionResponse collisionResponse = BodyCollisionResponse::Enabled;
    // 컴포넌트 bounds 계산에 넣는지다(UE bConsiderForBounds).
    ROCKS_PROPERTY(Edit, Category = "Body Setup",
                   Help = "Whether the body is used to compute the component bounds.")
    bool considerForBounds = true;
    // 애니메이션 뼈 scale을 형상에 곱하지 않는지다(UE bSkipScaleFromAnimation).
    ROCKS_PROPERTY(Edit, Category = "Body Setup",
                   Help = "Ignore the bone scale from animation when sizing the shapes.")
    bool skipScaleFromAnimation = false;
    // 형상이다(UE AggGeom — 뼈 공간 cm). 0개면 그 body는 만들지 않는다(UE와 같다).
    ROCKS_PROPERTY() SimpleCollision geometry;
    // body 물리 재질이다(UE PhysMaterial — Hard). 비면 엔진 기본 재질이다.
    ROCKS_PROPERTY(Edit, Category = "Physics") ObjectRef<PhysicalMaterial> physicalMaterial;
    // body 기본 값이다(UE DefaultInstance).
    ROCKS_PROPERTY(Edit, Category = "Body Setup") BodySettings settings;
    // 이름 붙은 physical animation 값이다(UE PhysicalAnimationData — 같은 이름 두 번 불가).
    ROCKS_PROPERTY(Edit, Category = "Physical Animation")
    Array<PhysicalAnimationProfile> physicalAnimationProfiles;
    // geometry.convexes와 같은 순서·같은 수의 쿠킹 hull이다(쿠킹 패키지 — UE body setup
    // CookedFormatData, Docs/Design/PhysicsModule 9.9.3절 PH9e4). 쿠킹하지 못한 convex는 빈 ref다.
    // 에디터 패키지는 비어 있고 형식은 PhysicsAsset::cookedFormat이다.
    ROCKS_PROPERTY() Array<BulkDataRef> cookedConvexes;
};

} // namespace rocks

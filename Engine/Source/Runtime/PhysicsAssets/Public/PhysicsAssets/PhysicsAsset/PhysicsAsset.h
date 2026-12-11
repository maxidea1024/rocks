#pragma once

#include <AssetRuntime/Package.h>
#include <Collision/CookedShapeFormat.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/StructRefArray.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAssetBody.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAssetBodyPair.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAssetConstraint.h>

// 뼈 body·constraint 묶음 에셋이다(UE UPhysicsAsset — Docs/Design/PhysicsModule 9.3절). 스킨 메시
// 컴포넌트가 뼈마다 body를 만들고 constraint로 잇는다(래그돌 — 9.5절). 에셋은 뼈 이름만 갖고 메시나
// Skeleton을 참조하지 않는다(UE와 같다): 메시에 없는 뼈의 body·constraint는 만들 때 건너뛴다.
// 쓰기 전에 ValidatePhysicsAsset으로 검사한다(PhysicsAssets/PhysicsAsset/PhysicsAssetValidation.h —
// 클래스 PostLoad는 쓰지 않는다, StaticMesh와 같다).
//
// 사용 예:
//   const int32 pelvis = asset.FindBodyIndex(pelvisName);
//   if (pelvis >= 0 && asset.IsCollisionEnabled(pelvis, spine)) { ... }
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
namespace rocks {

ROCKS_CLASS()
class ROCKS_PHYSICSASSETS_API PhysicsAsset final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit PhysicsAsset(Allocator& allocator) noexcept
        : bodies(allocator), constraints(allocator), collisionDisabledPairs(allocator) {
    }

    // 뼈 body다(UE SkeletalBodySetups — 번호가 body 번호다).
    ROCKS_PROPERTY() StructRefArray<PhysicsAssetBody> bodies;
    // 뼈 사이 constraint다(UE ConstraintSetup).
    ROCKS_PROPERTY() Array<PhysicsAssetConstraint> constraints;
    // 충돌을 끈 body 쌍이다(UE CollisionDisableTable의 키 — UE는 값을 늘 0으로 넣고 키가 있는지만
    // 본다, PhysicsAsset.cpp:214·224). (first, second) 사전 순이다.
    ROCKS_PROPERTY() Array<PhysicsAssetBodyPair> collisionDisabledPairs;
    // 전용 서버에서 물리 상태를 만들지 않는지다(UE bNotForDedicatedServer).
    ROCKS_PROPERTY(Edit, Category = "Physics",
                   Help = "Skip creating the physics state on a dedicated server.")
    bool notForDedicatedServer = false;
    // body cookedConvexes의 쿠킹 형식이다(쿠킹 패키지 — 모든 hull이 같다, PC05·Docs/Design/
    // PhysicsModule 9.9.3절 PH9e4). 에디터 패키지는 비어 있다(libraryVersion 0).
    ROCKS_PROPERTY() CookedShapeFormat cookedFormat;

    // 쿠킹 hull이 있는지다(쿠킹 패키지).
    bool HasCookedCollision() const noexcept {
        return cookedFormat.libraryVersion != 0;
    }

    // boneName이 bone인 body 번호다. 없으면 -1이다(UE FindBodyIndex). 선형 탐색이다 — 자주 찾는
    // 소비자는 로드 사본의 이름 표를 쓴다.
    int32 FindBodyIndex(Name bone) const noexcept;

    // jointName이 joint인 constraint 번호다. 없으면 -1이다(UE FindConstraintIndex).
    int32 FindConstraintIndex(Name joint) const noexcept;

    // 두 body 사이 충돌이 켜졌는지다(UE IsCollisionEnabled — 같은 번호면 거짓, 쌍 목록에 있으면
    // 거짓, 그 밖 참). 번호 범위는 보지 않는다(UE와 같다 — 범위 밖 번호는 쌍이 없으니 참). 순서는
    // 상관없다.
    bool IsCollisionEnabled(int32 first, int32 second) const noexcept;
};

} // namespace rocks

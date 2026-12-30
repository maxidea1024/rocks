#pragma once

#include <Cloth/ClothCollisionSourceBodies.h>
#include <Collision/BodyMaterial.h>
#include <Collision/BodySettings.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/TypeKey.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>
#include <World/Physics/BodyShapeElement.h>
#include <WorldIntegration/Physics/ClothEnvironmentGeometry.h>

// physics asset의 로드 사본이다(Docs/Design/PhysicsModule 9.3절 — 엔진 런타임 33.5절 공유 값). 에셋
// 범위에서 한 번 읽어 같은 에셋을 쓰는 스킨 메시 컴포넌트들이 나눠 쓴다(UE 컴포넌트들이 같은
// UPhysicsAsset의 BodySetup을 쓰는 자리). 넣은 뒤 바꾸지 않는다.
//
// 사용 예(에셋 범위 안 — 스킨 메시 로드 통지):
//   auto made = SharedPtr<PhysicsAssetShared>::TryMake(allocator, allocator);
//   if (made && ReadPhysicsAssetShared(registry, access, physicsAsset, *made.Value())) {
//       const int32 pelvis = made.Value()->FindBodyIndex(pelvisName);
//   }
//
// 스레드: 읽기는 에셋 Registry 소유 스레드, 만든 사본은 바꾸지 않으므로 어디서든 읽는다.
namespace rocks {

// body 하나의 로드 사본이다(PhysicsAssetBody에서 장면 body를 만드는 데 쓰는 값).
struct PhysicsAssetBodyShared {
    explicit PhysicsAssetBodyShared(Allocator& allocator) noexcept
        : elements(allocator), settings(allocator), physicalAnimationProfiles(allocator),
          clothEnvironment(allocator) {
    }

    Name boneName;
    BodyPhysicsType physicsType = BodyPhysicsType::Default;
    BodyCollisionResponse collisionResponse = BodyCollisionResponse::Enabled;
    bool considerForBounds = true;
    bool skipScaleFromAnimation = false;
    // 형상 원소다(뼈 공간 cm, scale 전 — UE CreateGeometry 순서, 정적 메시와 같은 변환). 비면 그
    // body는 만들지 않는다(UE와 같다).
    Array<BodyShapeElement> elements;
    // 원소로 만들지 않은 convex 수다(Release 구성 — 쿠킹 hull은 9.8절). 만드는 쪽이 Warning을
    // 남긴다.
    usize deferredConvexes = 0;
    // body 기본 값이다(UE DefaultInstance — 깊은 복사).
    BodySettings settings;
    // body 물리 재질 값이다(UE PhysMaterial). 없거나 쓸 수 없으면 기본 재질(source null)이고 쓸 수
    // 없을 때는 읽을 때 Warning을 남긴다.
    BodyMaterial material;
    Array<PhysicalAnimationProfile> physicalAnimationProfiles;
    // 천 환경 몫이다(Docs/Design/ClothSimulation 13.4.9절 — CXD45). 천 환경 충돌이 이 body를
    // 외부 충돌로 바꿀 때 쓴다(geometry는 뼈 공간 geometry 사본, triangleMeshCount 0). Release에서
    // 점을 못 읽은 convex는 present 거짓이다.
    ClothEnvironmentGeometry clothEnvironment;
};

// physics asset 하나의 로드 사본이다. 값은 에셋을 검증(ValidatePhysicsAsset)한 뒤 옮긴 것이다.
struct ROCKS_WORLDINTEGRATION_API PhysicsAssetShared final : ComponentAssetShared {
    explicit PhysicsAssetShared(Allocator& allocator) noexcept
        : bodies(allocator), constraints(allocator), collisionDisabledPairs(allocator),
          bodyIndices(allocator), constraintIndices(allocator), clothCollisionSource(allocator) {
    }

    // boneName이 bone인 body 번호다(없으면 -1 — 이름 표, UE BodySetupIndexMap).
    int32 FindBodyIndex(Name bone) const noexcept;

    // jointName이 joint인 constraint 번호다(없으면 -1).
    int32 FindConstraintIndex(Name joint) const noexcept;

    // 두 body 사이 충돌이 켜졌는지다(PhysicsAsset::IsCollisionEnabled와 같은 뜻 — 정렬된 쌍 표를
    // 이분 탐색한다).
    bool IsCollisionEnabled(int32 first, int32 second) const noexcept;

    // 읽은 에셋 id다(대표 에셋이 아니면 null).
    AssetId asset;
    Array<PhysicsAssetBodyShared> bodies;
    // constraint 값이다(깊은 복사 — 뼈 이름·frame·기본 값·프로필).
    Array<PhysicsAssetConstraint> constraints;
    // 충돌을 끈 body 쌍이다((first, second) 사전 순 — 검증됨).
    Array<PhysicsAssetBodyPair> collisionDisabledPairs;
    bool notForDedicatedServer = false;
    // 이름 → 번호 표다.
    HashMap<Name, int32> bodyIndices;
    HashMap<Name, int32> constraintIndices;
    // 천 충돌 원천 몸이다(Docs/Design/ClothSimulation 13.4.4절 —
    // SkeletalMeshComponent::AddClothCollisionSource가 원천 메시 뼈에 묶는다). body 차례의
    // 구·캡슐·테이퍼드 캡슐 원본 값이다.
    ClothCollisionSourceBodies clothCollisionSource;
};

// registry의 object(PhysicsAsset)를 검증하고 out에 옮긴다. 형상은 정적 메시와 같은 변환(공용
// ReadSimpleCollisionElements)이고 convex 점은 object의 outermost Package bulk에서 읽는다. 에셋
// 범위(registry 소유 스레드) 안에서 부른다. out은 비어 있어야 한다(새로 만든 사본 — 아니면
// InvalidArgument이고 out은 그대로다).
//
// 오류: object를 열지 못함(Resolve의 오류 — 다른 클래스면 TypeMismatch), outermost Package가 없음
// (그 오류), 검증 위반 CorruptData(Warning — issue·번호), convex bulk 손상(Warning), 할당 실패.
// 실패하면 out은 일부 채워졌을 수 있다(호출자가 버린다). 물리 재질을 쓸 수 없으면 실패가 아니라
// 그 body만 기본 재질이고 Warning(PhysMaterialUnresolved)이다(정적 메시와 같다).
ROCKS_WORLDINTEGRATION_API Result<void> ReadPhysicsAssetShared(ObjectRegistry& registry,
                                                               const ObjectAccessContext& access,
                                                               ObjectHandle object,
                                                               PhysicsAssetShared& out) noexcept;

// object(PhysicsAsset)의 로드 사본을 얻는다(9.9.3절 PH9e4c — physics asset 객체마다 하나). loader의
// 객체 공유 값(엔진 런타임 33.5절 ERD82)에 있으면 그 사본이고, 없으면 allocator로 만들어
// ReadPhysicsAssetShared로 읽고 넣는다. 그래서 같은 World에서 같은 객체를 쓰는 메시 사본·override가
// 사본 하나(쿠킹 hull 하나)를 나눈다. 통지 함수 안 에셋 범위(registry 소유 스레드)에서 부른다.
//
// 사용 예(스킨 메시 로드 통지 — 메시가 hard 참조하는 physics asset):
//   auto physics = AcquirePhysicsAssetShared(*ready.loader, registry, access, physicsObject,
//                                            *ready.allocator);
//   if (physics) { made->physicsAsset = Move(physics.Value()); }
//
// 오류: ReadPhysicsAssetShared의 오류(실패한 사본은 넣지 않는다 — 다음 요청이 다시 읽는다), 할당
// 실패. 넣기 실패(할당)는 Warning 뒤 읽은 사본을 돌려준다.
ROCKS_WORLDINTEGRATION_API Result<SharedPtr<const PhysicsAssetShared>>
AcquirePhysicsAssetShared(ComponentAssetLoader& loader, ObjectRegistry& registry,
                          const ObjectAccessContext& access, ObjectHandle object,
                          Allocator& allocator) noexcept;

} // namespace rocks

// 공유 값 키(ComponentAssetLoader FindObjectShared·FindShared)가 모듈 사이에서 같도록 export
// 키를 쓴다(엔진 런타임 33.5절 ERD82).
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::PhysicsAssetShared, ROCKS_WORLDINTEGRATION_API)

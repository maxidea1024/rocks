#pragma once

#include <Core/Containers/Array.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>
#include <PhysicsAssets/SimpleCollision.h>

#include "ExchangeMeshCommon.h"

// 교환 물리 에셋 → 물리 에셋 값 변환이다(Docs/Design/UnrealExchange 22.2절). A2f 임포터
// unreal_physics_asset이 문서를 검사한 뒤 부르고, 결과를 출력 에셋에 쓴다(참조·bulk·검증은 임포터
// 몫이다). UnrealExchange 모듈 안에서만 쓴다.
namespace rocks {

// body 하나의 값이다(참조 필드는 id로 둔다 — ObjectRef는 Registry만 쓴다).
struct ExchangePhysicsBody {
    explicit ExchangePhysicsBody(Allocator& allocator) noexcept
        : geometry(allocator), convexes(allocator), settings(allocator), profiles(allocator) {
    }

    Name boneName;
    BodyPhysicsType physicsType = BodyPhysicsType::Default;
    BodyCollisionResponse collisionResponse = BodyCollisionResponse::Enabled;
    bool considerForBounds = true;
    bool skipScaleFromAnimation = false;
    SimpleCollision geometry;
    // geometry.convexes와 같은 순서의 점·index다(bulk는 임포터가 만든다).
    Array<ConvexGeometry> convexes;
    AssetId physicalMaterial{};
    BodySettings settings;
    Array<PhysicalAnimationProfile> profiles;
};

struct ExchangePhysicsAsset {
    explicit ExchangePhysicsAsset(Allocator& allocator) noexcept
        : bodies(allocator), constraints(allocator), disabledPairs(allocator) {
    }

    Array<ExchangePhysicsBody> bodies;
    Array<PhysicsAssetConstraint> constraints;
    Array<PhysicsAssetBodyPair> disabledPairs;
    bool notForDedicatedServer = false;
};

// asset(교환 클래스 PhysicsAsset)의 settings·data를 빈 out에 옮긴다. 참조 대상은
// context.references에서 찾고 없으면 비운다(누락 진단은 계획이 냈다).
//
// 경고(context.warnings): 번역의 UnsupportedSetting(detail = ExchangePhysicsAssetSettingRows 행 —
// 하위 객체의 칸은 그 배열의 행, 같은 칸은 한 번), 형상의 UnsupportedCollisionShape(detail =
// UnsupportedCollisionFeature, 종류마다 한 번).
//
// 오류(context.failure의 코드·detail): 덤프 형식(하위 객체 모양·값 종류·모르는 enum 이름·data 키
// 없음·constraintDefaults 수가 다름·축을 정할 수 없는 frame) CorruptBundle / CorruptData와 번역·
// ImportJson 거부 InvalidSource / CorruptData — detail은 body·constraint·쌍 번호, 최상위 값은 행
// 번호다. 할당 실패·코드 결함은 그 오류(코드 None)다. 값 범위와 겹치는 이름은 보지 않는다(임포터가
// ValidatePhysicsAsset으로 본다). 실패하면 out을 버린다.
Result<void> ReadExchangePhysicsAsset(exchange_detail::ExchangeMeshContext& context,
                                      const ExchangeAsset& asset,
                                      ExchangePhysicsAsset& out) noexcept;

} // namespace rocks

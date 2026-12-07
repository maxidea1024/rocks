#pragma once

#include <Collision/CollisionSettings.h>
#include <Collision/CollisionTypes.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

// 빈 profileName이 뜻하는 이름이다(UE 새 메시 BodySetup DefaultInstance — StaticMesh.cpp:9541).
// Rocks에서 만든 에셋의 기본값이다. UE에서 옮긴 값은 이름을 늘 적는다(UE FBodyInstance 기본은
// "Custom").
inline constexpr const char* DefaultBodyCollisionProfileName = "BlockAll";

// 에셋이 들고 다니는 기본 충돌 값이다(Docs/Design/PhysicsModule 7.1.28절 — UE BodySetup
// DefaultInstance 가운데 UseExternalCollisionProfile이 쓰는 넷). useDefaultCollision 컴포넌트가
// 사본을 넣을 때 자기 값으로 들인다(PrimitiveComponent::UseExternalCollision — UE LoadProfileData).
// 채널 응답은 기본 묶음과 다른 칸만 채널 표시 이름으로 담는다(BodySettings와 같다 — 표에 없는
// 이름은 해석 때 건너뛴다).
//
// 사용 예:
//   BodyCollisionDefaults defaults(allocator);              // "BlockAll"
//   defaults.profileName.TryAssign("Custom");
//   defaults.objectType = CollisionChannel::WorldDynamic;
//   const ResolvedCollision resolved = ResolveCollision(table, defaults);
ROCKS_STRUCT()
struct BodyCollisionDefaults {
    ROCKS_GENERATED_BODY()

    explicit BodyCollisionDefaults(Allocator& allocator) noexcept
        : profileName(allocator), customResponses(allocator) {
    }

    // 기본값으로 되돌린다(할당기는 그대로).
    void Reset() noexcept {
        profileName.Clear();
        collisionEnabled = CollisionEnabled::QueryAndPhysics;
        objectType = CollisionChannel::WorldStatic;
        customResponses.Clear();
    }

    // 빈 값 = DefaultBodyCollisionProfileName이다.
    ROCKS_PROPERTY(Edit, Category = "Collision", DisplayName = "Collision Presets",
                   Help = "Collision profile name. Empty uses BlockAll.")
    String profileName;
    ROCKS_PROPERTY(Edit, Category = "Collision")
    CollisionEnabled collisionEnabled = CollisionEnabled::QueryAndPhysics;
    ROCKS_PROPERTY(Edit, Category = "Collision",
                   Help = "Channel of the body when the collision profile is custom.")
    CollisionChannel objectType = CollisionChannel::WorldStatic;
    ROCKS_PROPERTY(Edit, Category = "Collision", DisplayName = "Collision Responses",
                   Help = "Responses to other channels when the collision profile is custom.")
    Array<ChannelResponse> customResponses;
};

// 실효 profile 이름이다(빈 값이면 DefaultBodyCollisionProfileName). defaults가 살아 있는 동안
// 유효하다.
ROCKS_COLLISION_API StringView EffectiveProfileName(const BodyCollisionDefaults& defaults) noexcept;

// source를 target에 복사한다(target 할당기 — 문자열·응답 배열을 새로 만든다). 오류: 할당
// 실패(target은 그대로).
ROCKS_COLLISION_API Result<void> CopyBodyCollisionDefaults(const BodyCollisionDefaults& source,
                                                           BodyCollisionDefaults& target) noexcept;

} // namespace rocks

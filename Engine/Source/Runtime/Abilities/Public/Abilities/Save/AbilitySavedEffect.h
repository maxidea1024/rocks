#pragma once

#include <Abilities/AbilityEffect.h>
#include <Abilities/Save/AbilitySavedCallerValue.h>
#include <Abilities/Save/AbilitySavedCapture.h>
#include <Abilities/Save/AbilitySavedLink.h>
#include <Abilities/Save/AbilitySavedObject.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Tags/Tag.h>

namespace rocks {

// 저장한 붙은 효과 하나다(Docs/Design/Abilities 10.1절). World의 시각은 불러오면 0부터이므로 시간은
// 모두 저장한 때를 기준으로 한 초다.
ROCKS_STRUCT()
struct AbilitySavedEffect {
    ROCKS_GENERATED_BODY()

    explicit AbilitySavedEffect(Allocator& allocator) noexcept
        : effect(allocator), callerValues(allocator), grantedTags(allocator), assetTags(allocator),
          sourceActorTags(allocator), extraSourceTags(allocator), targetTags(allocator),
          captures(allocator), source(allocator), instigator(allocator), causer(allocator),
          sourceObject(allocator), linked(allocator) {
    }

    ROCKS_PROPERTY() SoftObjectRef<AbilityEffect> effect;
    ROCKS_PROPERTY() float level = 0.0f;
    ROCKS_PROPERTY() uint32 stacks = 1;

    // --- 시간 ---

    // 붙은 뒤 지난 시간이다. 기간을 다시 셌으면 그때부터다.
    ROCKS_PROPERTY() double elapsed = 0.0;
    ROCKS_PROPERTY() bool hasDuration = false;
    ROCKS_PROPERTY() double duration = 0.0;
    // 다시 셀 때 쓰는 기간이다. 늘린 몫은 들지 않는다.
    ROCKS_PROPERTY() double fullDuration = 0.0;
    ROCKS_PROPERTY() bool hasPeriod = false;
    ROCKS_PROPERTY() double period = 0.0;
    // 다음 주기 실행까지 남은 시간이다.
    ROCKS_PROPERTY() double untilPeriod = 0.0;

    // --- 적용 값 ---

    ROCKS_PROPERTY() Array<AbilitySavedCallerValue> callerValues;
    // 이번 적용에만 대상에게 더 준 태그다.
    ROCKS_PROPERTY() tags::TagSet grantedTags;
    // 이번 적용에만 더한 효과의 태그다.
    ROCKS_PROPERTY() tags::TagSet assetTags;
    // 만들 때 잡은 원본 Actor의 태그다.
    ROCKS_PROPERTY() tags::TagSet sourceActorTags;
    // 능력의 태그처럼 원본의 태그로 치는 것이다.
    ROCKS_PROPERTY() tags::TagSet extraSourceTags;
    // 잡은 대상의 태그다.
    ROCKS_PROPERTY() tags::TagSet targetTags;
    ROCKS_PROPERTY() Array<AbilitySavedCapture> captures;

    // --- 문맥 ---

    // 효과를 쓴 AbilitySystemComponent다.
    ROCKS_PROPERTY() AbilitySavedObject source;
    ROCKS_PROPERTY() AbilitySavedObject instigator;
    ROCKS_PROPERTY() AbilitySavedObject causer;
    ROCKS_PROPERTY() AbilitySavedObject sourceObject;
    ROCKS_PROPERTY() bool hasOrigin = false;
    ROCKS_PROPERTY() Vec3d origin;

    // --- 억제 ---

    // 태그 조건이 맞지 않아 억제되어 있었다.
    ROCKS_PROPERTY() bool inhibitedByTags = false;
    // 게임 규칙이 억제해 두었다.
    ROCKS_PROPERTY() bool inhibitedByRule = false;
    // 억제되지 않은 적이 있다.
    ROCKS_PROPERTY() bool released = false;
    // 억제된 동안 미룬 실행이 있다.
    ROCKS_PROPERTY() bool executesWhenReleased = false;

    // 함께 떨어질 효과다.
    ROCKS_PROPERTY() Array<AbilitySavedLink> linked;
};

} // namespace rocks

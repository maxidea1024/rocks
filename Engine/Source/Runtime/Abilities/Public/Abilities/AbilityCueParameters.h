#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 연출 신호에 딸린 값이다(UE FGameplayCueParameters — Docs/Design/Abilities 8.2절). 객체는 약하게
// 가리킨다.
//
// 사용 예(맞은 자리에서 터진다):
//   AbilityCueParameters parameters = abilities.MakeCueParameters();
//   parameters.location = hit.impactPoint;
//   (void)abilities.ExecuteCue(explosion, parameters);
struct AbilityCueParameters {
    // 0과 1 사이의 세기다. 효과면 레벨을 EffectCue의 범위로 바꾼 것이다.
    float normalizedMagnitude = 1.0f;
    // 효과가 EffectCue::magnitude의 수치를 바꾼 크기다. 없으면 0이다.
    float rawMagnitude = 0.0f;
    float level = 1.0f;
    // 일으킨 Actor다.
    ObjectHandle instigator{};
    // 옮긴 Actor다. 화살이나 폭탄이다.
    ObjectHandle causer{};
    // 게임이 정하는 객체다. 예: 무기.
    ObjectHandle sourceObject{};
    // 연출을 붙일 컴포넌트다. null이면 받는 쪽이 고른다.
    ObjectHandle attachComponent{};
    // 월드 위치(cm)와 표면의 바깥 방향이다. 비었으면 대상의 자리를 쓴다.
    Optional<Vec3d> location{};
    Optional<Vec3d> normal{};
    // 맞은 표면의 물리 재질과 그 표면 종류(PhysicalMaterial::surfaceType)다. 모르면 기본 표면이다.
    AssetId physicalMaterial{};
    uint8 surfaceType = 0;
};

} // namespace rocks

#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>

namespace rocks {

class World;
struct AbilityCueParameters;

// 연출 신호에 딸린 값의 Sparks 모양이다(UE FGameplayCueParameters — Docs/Design/Abilities 9.4절).
// C++는 AbilityCueParameters를 쓴다. AbilitySystemComponent의 MakeCue가 일으킨 Actor를 채워 준다.
//
// 사용 예(Sparks — 맞은 자리에서 터진다):
//   var cue = system.MakeCue();
//   cue.Location = hit.Hit.ImpactPoint;
//   _ = system.ExecuteCueWith(Tag("Cue.Explosion"), cue);
ROCKS_STRUCT(ScriptType)
struct ROCKS_ABILITIES_API AbilityScriptCue {
    ROCKS_GENERATED_BODY()

    // 0과 1 사이의 세기다.
    ROCKS_PROPERTY(Transient, ScriptWritable) float normalizedMagnitude = 1.0f;
    // 효과가 바꾼 크기처럼 게임이 정하는 수다.
    ROCKS_PROPERTY(Transient, ScriptWritable) float rawMagnitude = 0.0f;
    ROCKS_PROPERTY(Transient, ScriptWritable) float level = 1.0f;
    ROCKS_PROPERTY(Transient, ScriptWritable) WeakObjectRef<Actor> instigator;
    // 옮긴 Actor다. 화살이나 폭탄이다.
    ROCKS_PROPERTY(Transient, ScriptWritable) WeakObjectRef<Actor> causer;
    ROCKS_PROPERTY(Transient, ScriptWritable) WeakObjectRef<Object> sourceObject;
    // 연출을 붙일 컴포넌트다. 비면 받는 쪽이 고른다.
    ROCKS_PROPERTY(Transient, ScriptWritable) WeakObjectRef<SceneComponent> attachComponent;
    // 월드 위치(cm)와 표면의 바깥 방향이다. 비면 대상의 자리를 쓴다.
    ROCKS_PROPERTY(Transient, ScriptWritable) Optional<Vec3d> location;
    ROCKS_PROPERTY(Transient, ScriptWritable) Optional<Vec3d> normal;
    // 맞은 표면의 종류(PhysicalMaterial::surfaceType)다. 0은 기본 표면이다.
    ROCKS_PROPERTY(Transient, ScriptWritable) uint8 surfaceType = 0;

    // C++ 값과 바꾼다. 물리 재질은 싣지 않으므로 되돌린 값에서는 비었다. sourceObject가 에셋처럼
    // world 밖의 객체면 null이다. 스크립트가 받을 수 없는 값이기 때문이다.
    static AbilityScriptCue From(World& world, const AbilityCueParameters& parameters) noexcept;
    AbilityCueParameters ToParameters() const noexcept;
};

} // namespace rocks

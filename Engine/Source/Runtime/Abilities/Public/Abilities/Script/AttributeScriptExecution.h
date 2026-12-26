#pragma once

#include <Abilities/AbilityEffect.h>
#include <Abilities/AbilityEffectHandle.h>
#include <Abilities/AttributeOp.h>
#include <Abilities/AttributeRef.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <World/Actor.h>

namespace rocks {

// 즉시 효과나 주기 효과가 바탕값에 하는 변경 하나의 Sparks 모양이다(Docs/Design/Abilities 9.6절).
// C++는 AttributeExecution을 받는다.
ROCKS_STRUCT(ScriptType)
struct AttributeScriptExecution {
    ROCKS_GENERATED_BODY()

    explicit AttributeScriptExecution(Allocator& allocator) noexcept : effectAsset(allocator) {
    }

    ROCKS_PROPERTY(Transient, ScriptReadOnly) AttributeRef attribute;
    ROCKS_PROPERTY(Transient, ScriptReadOnly) AttributeOp op = AttributeOp::Add;
    // 쌓인 수까지 곱한 크기다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) float magnitude = 0.0f;
    // 바꾸기 앞뒤의 바탕값이다. ReceiveEffectExecuted에서만 정해진다. 자른 뒤의 값이다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) float old = 0.0f;
    ROCKS_PROPERTY(Transient, ScriptReadOnly) float now = 0.0f;
    // 주기 효과다. 즉시 효과면 비었다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) AbilityEffectHandle effect;
    // C++가 에셋 없이 만든 효과면 비었다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) SoftObjectRef<AbilityEffect> effectAsset;
    ROCKS_PROPERTY(Transient, ScriptReadOnly) WeakObjectRef<Actor> instigator;
    ROCKS_PROPERTY(Transient, ScriptReadOnly) WeakObjectRef<Actor> causer;
    // 효과를 준 무기처럼 게임이 정한 객체다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) WeakObjectRef<Object> sourceObject;
    ROCKS_PROPERTY(Transient, ScriptReadOnly) float level = 0.0f;
    ROCKS_PROPERTY(Transient, ScriptReadOnly) uint32 stacks = 1;
};

} // namespace rocks

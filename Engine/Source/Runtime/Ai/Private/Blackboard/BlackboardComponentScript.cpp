#include "BlackboardKeyRules.h"

#include <Ai/Blackboard/BlackboardComponent.h>
#include <Ai/Blackboard/BlackboardLayout.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

// Sparks가 부르는 blackboard 함수다(UE UBlackboardComponent의 BlueprintCallable —
// Docs/Design/AiRuntime 14.9절 AI7c4).
namespace rocks {

BlackboardKey BlackboardComponent::KeyIdByText(StringView name) const noexcept {
    return layout_ ? layout_->KeyIdByText(name) : InvalidBlackboardKey;
}

// --- 읽기 ---

WeakObjectRef<Object> BlackboardComponent::ScriptValueAsObject(StringView key) const noexcept {
    return WeakObjectRef<Object>(GetValueAsObject(KeyIdByText(key)));
}

WeakObjectRef<Actor> BlackboardComponent::ScriptValueAsActor(StringView key) const noexcept {
    const ObjectHandle object = GetValueAsObject(KeyIdByText(key));
    const bool actor =
        !object.IsNull() && HasWorld() && GetWorld().With<Actor>(object, [](Actor&) noexcept {});
    return actor ? WeakObjectRef<Actor>(object) : WeakObjectRef<Actor>();
}

ClassRef<Actor> BlackboardComponent::ScriptValueAsClass(StringView key) const noexcept {
    const Guid type = GetValueAsClass(KeyIdByText(key));
    if (type == Guid{} || !HasWorld()) {
        return ClassRef<Actor>();
    }

    auto derived = GetWorld().Objects().Types().IsA(type, TypeIdOf<Actor>());
    return derived && derived.Value() ? ClassRef<Actor>(type) : ClassRef<Actor>();
}

uint8 BlackboardComponent::ScriptValueAsEnum(StringView key) const noexcept {
    return GetValueAsEnum(KeyIdByText(key));
}

int32 BlackboardComponent::ScriptValueAsInt(StringView key) const noexcept {
    return GetValueAsInt(KeyIdByText(key));
}

float BlackboardComponent::ScriptValueAsFloat(StringView key) const noexcept {
    return GetValueAsFloat(KeyIdByText(key));
}

bool BlackboardComponent::ScriptValueAsBool(StringView key) const noexcept {
    return GetValueAsBool(KeyIdByText(key));
}

Vec3d BlackboardComponent::ScriptValueAsVector(StringView key) const noexcept {
    return GetValueAsVector(KeyIdByText(key));
}

Rotator<double> BlackboardComponent::ScriptValueAsRotator(StringView key) const noexcept {
    return GetValueAsRotator(KeyIdByText(key));
}

Result<String> BlackboardComponent::ScriptValueAsString(StringView key) const noexcept {
    String text(*allocator_);
    if (auto copied = text.TryAssign(GetValueAsString(KeyIdByText(key))); !copied) {
        return Result<String>::Failure(copied.Error());
    }

    return Result<String>::Success(Move(text));
}

Result<String> BlackboardComponent::ScriptValueAsName(StringView key) const noexcept {
    String text(*allocator_);
    const Name name = GetValueAsName(KeyIdByText(key));
    if (!name.IsNone()) {
        if (auto copied = blackboard::AppendNameText(Context().names, name, text); !copied) {
            return Result<String>::Failure(copied.Error());
        }
    }

    return Result<String>::Success(Move(text));
}

// --- 쓰기 ---

Result<void> BlackboardComponent::ScriptSetValueAsObject(StringView key,
                                                         WeakObjectRef<Object> value) noexcept {
    return SetValueAsObject(KeyIdByText(key), value.Handle());
}

Result<void> BlackboardComponent::ScriptSetValueAsClass(StringView key,
                                                        ClassRef<Actor> value) noexcept {
    return SetValueAsClass(KeyIdByText(key), value.Id());
}

Result<void> BlackboardComponent::ScriptSetValueAsEnum(StringView key, uint8 value) noexcept {
    return SetValueAsEnum(KeyIdByText(key), value);
}

Result<void> BlackboardComponent::ScriptSetValueAsInt(StringView key, int32 value) noexcept {
    return SetValueAsInt(KeyIdByText(key), value);
}

Result<void> BlackboardComponent::ScriptSetValueAsFloat(StringView key, float value) noexcept {
    return SetValueAsFloat(KeyIdByText(key), value);
}

Result<void> BlackboardComponent::ScriptSetValueAsBool(StringView key, bool value) noexcept {
    return SetValueAsBool(KeyIdByText(key), value);
}

Result<void> BlackboardComponent::ScriptSetValueAsVector(StringView key, Vec3d value) noexcept {
    return SetValueAsVector(KeyIdByText(key), value);
}

Result<void> BlackboardComponent::ScriptSetValueAsRotator(StringView key,
                                                          Rotator<double> value) noexcept {
    return SetValueAsRotator(KeyIdByText(key), value);
}

Result<void> BlackboardComponent::ScriptSetValueAsString(StringView key,
                                                         StringView value) noexcept {
    return SetValueAsString(KeyIdByText(key), value);
}

Result<void> BlackboardComponent::ScriptSetValueAsName(StringView key, StringView value) noexcept {
    // 없는 key면 이름 pool을 늘리지 않는다.
    const BlackboardKey found = KeyIdByText(key);
    NamePool* const names = Context().names;
    if (found == InvalidBlackboardKey) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto name = names->TryIntern(value);
    return name ? SetValueAsName(found, name.Value()) : Result<void>::Failure(name.Error());
}

// --- 그 밖 ---

bool BlackboardComponent::ScriptIsVectorValueSet(StringView key) const noexcept {
    return IsVectorValueSet(KeyIdByText(key));
}

Result<Vec3d> BlackboardComponent::ScriptLocationFromEntry(StringView key) const noexcept {
    Vec3d location;
    return GetLocationFromEntry(KeyIdByText(key), location)
               ? Result<Vec3d>::Success(location)
               : Result<Vec3d>::Failure(ErrorCode::NotFound);
}

Result<Rotator<double>>
BlackboardComponent::ScriptRotationFromEntry(StringView key) const noexcept {
    Rotator<double> rotation;
    return GetRotationFromEntry(KeyIdByText(key), rotation)
               ? Result<Rotator<double>>::Success(rotation)
               : Result<Rotator<double>>::Failure(ErrorCode::NotFound);
}

void BlackboardComponent::ScriptClearValue(StringView key) noexcept {
    ClearValue(KeyIdByText(key));
}

} // namespace rocks

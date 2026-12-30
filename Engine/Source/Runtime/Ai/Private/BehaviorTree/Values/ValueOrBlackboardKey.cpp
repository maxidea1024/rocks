#include "ValueOrBlackboardKeyRules.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyBool.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyClass.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyEnum.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyInt.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyName.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyObject.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyRotator.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyString.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyStruct.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyVector.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Ai/Blackboard/BlackboardKeyFilter.h>

// 값 또는 key 11종이다(UE ValueOrBBKey.cpp — Docs/Design/AiRuntime 8.2절).
namespace rocks {

bool ValueOrBlackboardKeyBool::ResolveKey(const BtBuildContext& context,
                                          StringView property) noexcept {
    BlackboardKeyFilter filter;
    filter.kind = BlackboardKeyKind::Bool;
    return value_or_key::ResolveValueKey(context, key, filter, property, keyId);
}

bool ValueOrBlackboardKeyBool::GetValue(const BlackboardComponent* blackboard) const noexcept {
    if (value_or_key::CanReadValueKey(blackboard, keyId, BlackboardKeyKind::Bool)) {
        return blackboard->GetValueAsBool(keyId);
    }

    return defaultValue;
}

bool ValueOrBlackboardKeyBool::GetValue(const BehaviorTreeComponent& owner) const noexcept {
    bool value = defaultValue;
    if (keyId == InvalidBlackboardKey) {
        return value;
    }

    (void)owner.WithBlackboard(
        [&](BlackboardComponent& blackboard) noexcept { value = GetValue(&blackboard); });
    return value;
}

Result<void> ValueOrBlackboardKeyBool::Describe(const BtBuildContext& context,
                                                String& out) const noexcept {
    if (!key.IsNone()) {
        return value_or_key::AppendKeyDescription(context, key, out);
    }

    return out.TryAppend(defaultValue ? "true" : "false");
}

bool ValueOrBlackboardKeyInt::ResolveKey(const BtBuildContext& context,
                                         StringView property) noexcept {
    BlackboardKeyFilter filter;
    filter.kind = BlackboardKeyKind::Int;
    return value_or_key::ResolveValueKey(context, key, filter, property, keyId);
}

int32 ValueOrBlackboardKeyInt::GetValue(const BlackboardComponent* blackboard) const noexcept {
    if (value_or_key::CanReadValueKey(blackboard, keyId, BlackboardKeyKind::Int)) {
        return blackboard->GetValueAsInt(keyId);
    }

    return defaultValue;
}

int32 ValueOrBlackboardKeyInt::GetValue(const BehaviorTreeComponent& owner) const noexcept {
    int32 value = defaultValue;
    if (keyId == InvalidBlackboardKey) {
        return value;
    }

    (void)owner.WithBlackboard(
        [&](BlackboardComponent& blackboard) noexcept { value = GetValue(&blackboard); });
    return value;
}

Result<void> ValueOrBlackboardKeyInt::Describe(const BtBuildContext& context,
                                               String& out) const noexcept {
    if (!key.IsNone()) {
        return value_or_key::AppendKeyDescription(context, key, out);
    }

    return value_or_key::AppendFormatted(out, "{}", defaultValue);
}

bool ValueOrBlackboardKeyFloat::ResolveKey(const BtBuildContext& context,
                                           StringView property) noexcept {
    BlackboardKeyFilter filter;
    filter.kind = BlackboardKeyKind::Float;
    return value_or_key::ResolveValueKey(context, key, filter, property, keyId);
}

float ValueOrBlackboardKeyFloat::GetValue(const BlackboardComponent* blackboard) const noexcept {
    if (value_or_key::CanReadValueKey(blackboard, keyId, BlackboardKeyKind::Float)) {
        return blackboard->GetValueAsFloat(keyId);
    }

    return defaultValue;
}

float ValueOrBlackboardKeyFloat::GetValue(const BehaviorTreeComponent& owner) const noexcept {
    float value = defaultValue;
    if (keyId == InvalidBlackboardKey) {
        return value;
    }

    (void)owner.WithBlackboard(
        [&](BlackboardComponent& blackboard) noexcept { value = GetValue(&blackboard); });
    return value;
}

bool ValueOrBlackboardKeyFloat::IsBoundOrNonZero() const noexcept {
    return !key.IsNone() ||
           !(defaultValue > -value_or_key::NearlyZero && defaultValue < value_or_key::NearlyZero);
}

Result<void> ValueOrBlackboardKeyFloat::Describe(const BtBuildContext& context,
                                                 String& out) const noexcept {
    if (!key.IsNone()) {
        return value_or_key::AppendKeyDescription(context, key, out);
    }

    return value_or_key::AppendFormatted(out, "{:.2f}", defaultValue);
}

bool ValueOrBlackboardKeyEnum::ResolveKey(const BtBuildContext& context,
                                          StringView property) noexcept {
    BlackboardKeyFilter filter;
    filter.kind = BlackboardKeyKind::Enum;
    filter.enumType = enumType;
    return value_or_key::ResolveValueKey(context, key, filter, property, keyId);
}

uint8 ValueOrBlackboardKeyEnum::GetValue(const BlackboardComponent* blackboard) const noexcept {
    if (value_or_key::CanReadValueKey(blackboard, keyId, BlackboardKeyKind::Enum)) {
        return blackboard->GetValueAsEnum(keyId);
    }

    return defaultValue;
}

uint8 ValueOrBlackboardKeyEnum::GetValue(const BehaviorTreeComponent& owner) const noexcept {
    uint8 value = defaultValue;
    if (keyId == InvalidBlackboardKey) {
        return value;
    }

    (void)owner.WithBlackboard(
        [&](BlackboardComponent& blackboard) noexcept { value = GetValue(&blackboard); });
    return value;
}

Result<void> ValueOrBlackboardKeyEnum::Describe(const BtBuildContext& context,
                                                String& out) const noexcept {
    if (!key.IsNone()) {
        return value_or_key::AppendKeyDescription(context, key, out);
    }

    return value_or_key::AppendEnumConstant(context, enumType, defaultValue, out);
}

bool ValueOrBlackboardKeyName::ResolveKey(const BtBuildContext& context,
                                          StringView property) noexcept {
    BlackboardKeyFilter filter;
    filter.kind = BlackboardKeyKind::Name;
    return value_or_key::ResolveValueKey(context, key, filter, property, keyId);
}

Name ValueOrBlackboardKeyName::GetValue(const BlackboardComponent* blackboard) const noexcept {
    if (value_or_key::CanReadValueKey(blackboard, keyId, BlackboardKeyKind::Name)) {
        return blackboard->GetValueAsName(keyId);
    }

    return defaultValue;
}

Name ValueOrBlackboardKeyName::GetValue(const BehaviorTreeComponent& owner) const noexcept {
    Name value = defaultValue;
    if (keyId == InvalidBlackboardKey) {
        return value;
    }

    (void)owner.WithBlackboard(
        [&](BlackboardComponent& blackboard) noexcept { value = GetValue(&blackboard); });
    return value;
}

Result<void> ValueOrBlackboardKeyName::Describe(const BtBuildContext& context,
                                                String& out) const noexcept {
    if (!key.IsNone()) {
        return value_or_key::AppendKeyDescription(context, key, out);
    }

    return value_or_key::AppendNameConstant(context, defaultValue, out);
}

Result<void>
ValueOrBlackboardKeyString::TryCopyFrom(const ValueOrBlackboardKeyString& other) noexcept {
    if (this == &other) {
        return Result<void>::Success();
    }

    auto copied = defaultValue.TryAssign(other.defaultValue.View());
    if (!copied) {
        return copied;
    }

    key = other.key;
    keyId = other.keyId;
    return Result<void>::Success();
}

bool ValueOrBlackboardKeyString::ResolveKey(const BtBuildContext& context,
                                            StringView property) noexcept {
    BlackboardKeyFilter filter;
    filter.kind = BlackboardKeyKind::String;
    return value_or_key::ResolveValueKey(context, key, filter, property, keyId);
}

StringView
ValueOrBlackboardKeyString::GetValue(const BlackboardComponent* blackboard) const noexcept {
    if (value_or_key::CanReadValueKey(blackboard, keyId, BlackboardKeyKind::String)) {
        return blackboard->GetValueAsString(keyId);
    }

    return defaultValue.View();
}

StringView ValueOrBlackboardKeyString::GetValue(const BehaviorTreeComponent& owner) const noexcept {
    StringView value = defaultValue.View();
    if (keyId == InvalidBlackboardKey) {
        return value;
    }

    (void)owner.WithBlackboard(
        [&](BlackboardComponent& blackboard) noexcept { value = GetValue(&blackboard); });
    return value;
}

Result<void> ValueOrBlackboardKeyString::Describe(const BtBuildContext& context,
                                                  String& out) const noexcept {
    if (!key.IsNone()) {
        return value_or_key::AppendKeyDescription(context, key, out);
    }

    return out.TryAppend(defaultValue.View());
}

bool ValueOrBlackboardKeyVector::ResolveKey(const BtBuildContext& context,
                                            StringView property) noexcept {
    BlackboardKeyFilter filter;
    filter.kind = BlackboardKeyKind::Vector;
    return value_or_key::ResolveValueKey(context, key, filter, property, keyId);
}

Vec3d ValueOrBlackboardKeyVector::GetValue(const BlackboardComponent* blackboard) const noexcept {
    if (value_or_key::CanReadValueKey(blackboard, keyId, BlackboardKeyKind::Vector)) {
        return blackboard->GetValueAsVector(keyId);
    }

    return defaultValue;
}

Vec3d ValueOrBlackboardKeyVector::GetValue(const BehaviorTreeComponent& owner) const noexcept {
    Vec3d value = defaultValue;
    if (keyId == InvalidBlackboardKey) {
        return value;
    }

    (void)owner.WithBlackboard(
        [&](BlackboardComponent& blackboard) noexcept { value = GetValue(&blackboard); });
    return value;
}

Result<void> ValueOrBlackboardKeyVector::Describe(const BtBuildContext& context,
                                                  String& out) const noexcept {
    if (!key.IsNone()) {
        return value_or_key::AppendKeyDescription(context, key, out);
    }

    return value_or_key::AppendFormatted(out, "X={:.3f} Y={:.3f} Z={:.3f}", defaultValue.x,
                                         defaultValue.y, defaultValue.z);
}

bool ValueOrBlackboardKeyRotator::ResolveKey(const BtBuildContext& context,
                                             StringView property) noexcept {
    BlackboardKeyFilter filter;
    filter.kind = BlackboardKeyKind::Rotator;
    return value_or_key::ResolveValueKey(context, key, filter, property, keyId);
}

Rotator<double>
ValueOrBlackboardKeyRotator::GetValue(const BlackboardComponent* blackboard) const noexcept {
    if (value_or_key::CanReadValueKey(blackboard, keyId, BlackboardKeyKind::Rotator)) {
        return blackboard->GetValueAsRotator(keyId);
    }

    return defaultValue;
}

Rotator<double>
ValueOrBlackboardKeyRotator::GetValue(const BehaviorTreeComponent& owner) const noexcept {
    Rotator<double> value = defaultValue;
    if (keyId == InvalidBlackboardKey) {
        return value;
    }

    (void)owner.WithBlackboard(
        [&](BlackboardComponent& blackboard) noexcept { value = GetValue(&blackboard); });
    return value;
}

Result<void> ValueOrBlackboardKeyRotator::Describe(const BtBuildContext& context,
                                                   String& out) const noexcept {
    if (!key.IsNone()) {
        return value_or_key::AppendKeyDescription(context, key, out);
    }

    return value_or_key::AppendFormatted(out, "P={:.6f} Y={:.6f} R={:.6f}", defaultValue.pitch,
                                         defaultValue.yaw, defaultValue.roll);
}

bool ValueOrBlackboardKeyObject::ResolveKey(const BtBuildContext& context,
                                            StringView property) noexcept {
    BlackboardKeyFilter filter;
    filter.kind = BlackboardKeyKind::Object;
    filter.baseClass = baseClass;
    return value_or_key::ResolveValueKey(context, key, filter, property, keyId);
}

ObjectHandle
ValueOrBlackboardKeyObject::GetValue(const BlackboardComponent* blackboard) const noexcept {
    if (value_or_key::CanReadValueKey(blackboard, keyId, BlackboardKeyKind::Object)) {
        return blackboard->GetValueAsObject(keyId);
    }

    return ObjectHandle();
}

ObjectHandle
ValueOrBlackboardKeyObject::GetValue(const BehaviorTreeComponent& owner) const noexcept {
    ObjectHandle value = ObjectHandle();
    if (keyId == InvalidBlackboardKey) {
        return value;
    }

    (void)owner.WithBlackboard(
        [&](BlackboardComponent& blackboard) noexcept { value = GetValue(&blackboard); });
    return value;
}

Result<void> ValueOrBlackboardKeyObject::Describe(const BtBuildContext& context,
                                                  String& out) const noexcept {
    if (!key.IsNone()) {
        return value_or_key::AppendKeyDescription(context, key, out);
    }

    (void)context;
    return out.TryAppend("None");
}

bool ValueOrBlackboardKeyClass::ResolveKey(const BtBuildContext& context,
                                           StringView property) noexcept {
    BlackboardKeyFilter filter;
    filter.kind = BlackboardKeyKind::Class;
    filter.baseClass = baseClass;
    return value_or_key::ResolveValueKey(context, key, filter, property, keyId);
}

Guid ValueOrBlackboardKeyClass::GetValue(const BlackboardComponent* blackboard) const noexcept {
    if (value_or_key::CanReadValueKey(blackboard, keyId, BlackboardKeyKind::Class)) {
        return blackboard->GetValueAsClass(keyId);
    }

    return defaultValue;
}

Guid ValueOrBlackboardKeyClass::GetValue(const BehaviorTreeComponent& owner) const noexcept {
    Guid value = defaultValue;
    if (keyId == InvalidBlackboardKey) {
        return value;
    }

    (void)owner.WithBlackboard(
        [&](BlackboardComponent& blackboard) noexcept { value = GetValue(&blackboard); });
    return value;
}

Result<void> ValueOrBlackboardKeyClass::Describe(const BtBuildContext& context,
                                                 String& out) const noexcept {
    if (!key.IsNone()) {
        return value_or_key::AppendKeyDescription(context, key, out);
    }

    return value_or_key::AppendTypeConstant(context, defaultValue, out);
}

Result<void> ValueOrBlackboardKeyStruct::TryCopyFrom(const ValueOrBlackboardKeyStruct& other,
                                                     Allocator& allocator) noexcept {
    if (this == &other) {
        return Result<void>::Success();
    }

    auto cloned = other.defaultValue.TryClone(allocator);
    if (!cloned) {
        return Result<void>::Failure(cloned.Error());
    }

    defaultValue = Move(cloned.Value());
    key = other.key;
    keyId = other.keyId;
    return Result<void>::Success();
}

bool ValueOrBlackboardKeyStruct::ResolveKey(const BtBuildContext& context,
                                            StringView property) noexcept {
    BlackboardKeyFilter filter;
    filter.kind = BlackboardKeyKind::Struct;
    filter.structType = StructType();
    return value_or_key::ResolveValueKey(context, key, filter, property, keyId);
}

const void*
ValueOrBlackboardKeyStruct::GetValue(const BlackboardComponent* blackboard) const noexcept {
    if (value_or_key::CanReadValueKey(blackboard, keyId, BlackboardKeyKind::Struct)) {
        if (const void* value = blackboard->GetValueAsStruct(keyId, StructType());
            value != nullptr) {
            return value;
        }
    }

    return defaultValue.IsEmpty() ? nullptr : defaultValue.Data();
}

const void*
ValueOrBlackboardKeyStruct::GetValue(const BehaviorTreeComponent& owner) const noexcept {
    const void* value = defaultValue.IsEmpty() ? nullptr : defaultValue.Data();
    if (keyId == InvalidBlackboardKey) {
        return value;
    }

    (void)owner.WithBlackboard(
        [&](BlackboardComponent& blackboard) noexcept { value = GetValue(&blackboard); });
    return value;
}

Result<void> ValueOrBlackboardKeyStruct::Describe(const BtBuildContext& context,
                                                  String& out) const noexcept {
    if (!key.IsNone()) {
        return value_or_key::AppendKeyDescription(context, key, out);
    }

    return value_or_key::AppendTypeConstant(context, StructType(), out);
}

} // namespace rocks

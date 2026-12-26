#include "WorldConditionsLog.h"

#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <WorldConditions/WorldConditionContext.h>

namespace rocks {

bool WorldConditionContext::SetObject(StringView name, ObjectHandle object) noexcept {
    return SetObject(layout_.Find(name), object);
}

bool WorldConditionContext::SetObject(WorldConditionDataRef data, ObjectHandle object) noexcept {
    if (data.index >= layout_.Size() || !layout_.IsClassAt(data.index)) {
        return false;
    }

    Value& value = values_[data.index];
    value.object = ObjectHandle{};
    if (object.IsNull()) {
        return true;
    }

    auto type = objects_.AcquireType(access_, object);
    if (!type || !type.Value().IsA(layout_.TypeAt(data.index))) {
        return false;
    }

    value.object = object;
    return true;
}

bool WorldConditionContext::SetStruct(StringView name, TypeId type, const void* value) noexcept {
    return SetStruct(layout_.Find(name), type, value);
}

bool WorldConditionContext::SetStruct(WorldConditionDataRef data, TypeId type,
                                      const void* value) noexcept {
    if (data.index >= layout_.Size() || layout_.IsClassAt(data.index)) {
        return false;
    }

    const bool matches = layout_.TypeAt(data.index) == type;
    values_[data.index].value = matches ? value : nullptr;
    return matches;
}

ObjectHandle WorldConditionContext::FindObject(WorldConditionDataRef data) const noexcept {
    return data.index < layout_.Size() ? values_[data.index].object : ObjectHandle{};
}

const void* WorldConditionContext::FindStruct(WorldConditionDataRef data,
                                              TypeId type) const noexcept {
    if (data.index >= layout_.Size() || layout_.TypeAt(data.index) != type) {
        return nullptr;
    }

    return values_[data.index].value;
}

bool WorldConditionContext::SetServiceByKey(const void* key, void* service) noexcept {
    for (usize index = 0; index < serviceCount_; ++index) {
        if (services_[index].key == key) {
            services_[index].service = service;
            return true;
        }
    }

    if (serviceCount_ == WorldConditionMaxServices) {
        Log::Error(LogWorldConditions, "A condition context can't hold more than {Limit} services",
                   WorldConditionMaxServices);
        return false;
    }

    services_[serviceCount_] = Service{key, service};
    ++serviceCount_;
    return true;
}

void* WorldConditionContext::FindServiceByKey(const void* key) const noexcept {
    for (usize index = 0; index < serviceCount_; ++index) {
        if (services_[index].key == key) {
            return services_[index].service;
        }
    }

    return nullptr;
}

WorldConditionInvalidator WorldConditionContext::MakeInvalidator() const noexcept {
    if (calling_ == nullptr) {
        Log::Error(LogWorldConditions,
                   "A result invalidator can only be made while a condition is being called");
        return WorldConditionInvalidator();
    }

    return WorldConditionInvalidator(WeakPtr<WorldConditionStateMemory>(*calling_), callingIndex_);
}

} // namespace rocks

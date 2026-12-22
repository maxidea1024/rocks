#include <WorldIntegration/Materials/RuntimeMaterialStore.h>

#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>

namespace rocks {

namespace {

// 다음 저장소 번호다(0은 쓰지 않는다 — 비어 있는 RuntimeMaterialId).
platform::Atomic<uint32> nextRuntimeMaterialStore{1};

bool RuntimeValueIs(const RuntimeMaterialValue& value,
                    const RuntimeMaterialParameter& parameter) noexcept {
    if (parameter.key != nullptr) {
        return value.byKey && material::CompareParameterKeys(value.key, *parameter.key) == 0;
    }

    return !value.byKey && value.name == parameter.name;
}

Result<void> CopyRuntimeParameterKey(const material::ParameterKey& from,
                                     material::ParameterKey& to) noexcept {
    to.ownerAssetId = from.ownerAssetId;
    to.parameterId = from.parameterId;
    to.scope.kind = from.scope.kind;
    to.scope.layer = from.scope.layer;
    to.scope.callPath.Clear();
    return to.scope.callPath.TryAppend(from.scope.callPath.View());
}

} // namespace

RuntimeMaterialStore::RuntimeMaterialStore(Allocator& allocator) noexcept
    : allocator_(allocator),
      storeId_(nextRuntimeMaterialStore.FetchAdd<platform::MemoryOrder::Relaxed>(1)),
      records_(allocator) {
}

Result<RuntimeMaterialId> RuntimeMaterialStore::Create(AssetId parent) noexcept {
    using Created = Result<RuntimeMaterialId>;
    if (parent.IsNull()) {
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    auto slot = records_.TryEmplace(allocator_);
    if (!slot) {
        return Created::Failure(slot.Error());
    }

    records_[slot.Value()].parent = parent;
    return Created::Success(RuntimeMaterialId{slot.Value(), storeId_});
}

Result<void> RuntimeMaterialStore::AddUser(RuntimeMaterialId id) noexcept {
    Record* record = FindRecord(id);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    ++record->users;
    return Result<void>::Success();
}

Result<void> RuntimeMaterialStore::Release(RuntimeMaterialId id) noexcept {
    Record* record = FindRecord(id);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return --record->users != 0 ? Result<void>::Success() : records_.TryRemove(id.slot);
}

Result<void> RuntimeMaterialStore::SetScalar(RuntimeMaterialId id,
                                             const RuntimeMaterialParameter& parameter,
                                             float value) noexcept {
    const double numbers[] = {static_cast<double>(value)};
    return Store(id, parameter, material::MaterialParameterType::Scalar, numbers, 1, {});
}

Result<void> RuntimeMaterialStore::SetVector(RuntimeMaterialId id,
                                             const RuntimeMaterialParameter& parameter,
                                             const LinearColor& value) noexcept {
    const double numbers[] = {static_cast<double>(value.r), static_cast<double>(value.g),
                              static_cast<double>(value.b), static_cast<double>(value.a)};
    return Store(id, parameter, material::MaterialParameterType::Vector, numbers, 4, {});
}

Result<void> RuntimeMaterialStore::SetDoubleVector(
    RuntimeMaterialId id, const RuntimeMaterialParameter& parameter,
    const double (&value)[material::MaterialParameterComponents]) noexcept {
    return Store(id, parameter, material::MaterialParameterType::DoubleVector, value,
                 material::MaterialParameterComponents, {});
}

Result<void> RuntimeMaterialStore::SetBool(RuntimeMaterialId id,
                                           const RuntimeMaterialParameter& parameter,
                                           bool value) noexcept {
    const double numbers[] = {value ? 1.0 : 0.0};
    return Store(id, parameter, material::MaterialParameterType::DynamicBool, numbers, 1, {});
}

Result<void> RuntimeMaterialStore::SetTexture(RuntimeMaterialId id,
                                              const RuntimeMaterialParameter& parameter,
                                              const RuntimeMaterialTexture& value) noexcept {
    return Store(id, parameter, material::MaterialParameterType::Texture, nullptr, 0, value);
}

Result<void> RuntimeMaterialStore::Store(RuntimeMaterialId id,
                                         const RuntimeMaterialParameter& parameter,
                                         material::MaterialParameterType type,
                                         const double* numbers, usize components,
                                         const RuntimeMaterialTexture& texture) noexcept {
    Record* record = FindRecord(id);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (parameter.key == nullptr && (!parameter.name.IsValid() || parameter.name.IsNone())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    double stored[material::MaterialParameterComponents] = {0.0, 0.0, 0.0, 0.0};
    for (usize index = 0; index < components; ++index) {
        stored[index] = numbers[index];
    }

    for (RuntimeMaterialValue& value : record->values) {
        if (!RuntimeValueIs(value, parameter)) {
            continue;
        }

        if (value.type == type && value.texture == texture &&
            platform::MemoryCompare(value.numbers, stored, sizeof(stored)) == 0) {
            return Result<void>::Success();
        }

        if (value.type != type) {
            value.type = type;
            value.serial = record->nextSerial++;
        }

        platform::MemoryCopy(value.numbers, stored, sizeof(stored));
        value.texture = texture;
        ++record->version;
        return Result<void>::Success();
    }

    RuntimeMaterialValue value(allocator_);
    value.name = parameter.name;
    if (parameter.key != nullptr) {
        value.byKey = true;
        if (auto copied = CopyRuntimeParameterKey(*parameter.key, value.key); !copied) {
            return copied;
        }
    }

    value.type = type;
    platform::MemoryCopy(value.numbers, stored, sizeof(stored));
    value.texture = texture;
    value.serial = record->nextSerial;
    if (auto pushed = record->values.TryPushBack(Move(value)); !pushed) {
        return Result<void>::Failure(pushed.Error());
    }

    ++record->nextSerial;
    ++record->version;
    return Result<void>::Success();
}

Result<void> RuntimeMaterialStore::Clear(RuntimeMaterialId id,
                                         const RuntimeMaterialParameter& parameter) noexcept {
    Record* record = FindRecord(id);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    for (usize index = 0; index < record->values.Size(); ++index) {
        if (RuntimeValueIs(record->values[index], parameter)) {
            (void)record->values.TryRemoveAt(index);
            ++record->version;
            break;
        }
    }

    return Result<void>::Success();
}

Result<void> RuntimeMaterialStore::ClearAll(RuntimeMaterialId id) noexcept {
    Record* record = FindRecord(id);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!record->values.IsEmpty()) {
        record->values.Clear();
        ++record->version;
    }

    return Result<void>::Success();
}

Result<void> RuntimeMaterialStore::CopyValues(RuntimeMaterialId from,
                                              RuntimeMaterialId to) noexcept {
    const Record* source = Find(from);
    Record* target = FindRecord(to);
    if (source == nullptr || target == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (source == target) {
        return Result<void>::Success();
    }

    Array<RuntimeMaterialValue> values(allocator_);
    if (auto reserved = values.TryEnsureCapacity(source->values.Size()); !reserved) {
        return reserved;
    }

    uint32 serial = target->nextSerial;
    for (const RuntimeMaterialValue& value : source->values) {
        RuntimeMaterialValue copy(allocator_);
        if (auto copied = CopyRuntimeParameterKey(value.key, copy.key); !copied) {
            return copied;
        }

        copy.name = value.name;
        copy.byKey = value.byKey;
        copy.type = value.type;
        platform::MemoryCopy(copy.numbers, value.numbers, sizeof(copy.numbers));
        copy.texture = value.texture;
        copy.serial = serial++;
        (void)values.TryPushBack(Move(copy));
    }

    target->values = Move(values);
    target->nextSerial = serial;
    ++target->version;
    return Result<void>::Success();
}

RuntimeMaterialStore::Record* RuntimeMaterialStore::FindRecord(RuntimeMaterialId id) noexcept {
    return id.store == storeId_ ? records_.Find(id.slot) : nullptr;
}

const RuntimeMaterialStore::Record*
RuntimeMaterialStore::Find(RuntimeMaterialId id) const noexcept {
    return id.store == storeId_ ? records_.Find(id.slot) : nullptr;
}

const RuntimeMaterialValue*
RuntimeMaterialStore::FindValue(RuntimeMaterialId id,
                                const RuntimeMaterialParameter& parameter) const noexcept {
    if (const Record* record = Find(id)) {
        for (const RuntimeMaterialValue& value : record->values) {
            if (RuntimeValueIs(value, parameter)) {
                return &value;
            }
        }
    }

    return nullptr;
}

} // namespace rocks

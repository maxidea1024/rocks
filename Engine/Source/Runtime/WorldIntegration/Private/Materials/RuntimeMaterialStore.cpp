#include <WorldIntegration/Materials/RuntimeMaterialStore.h>

#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>
#include <WorldIntegration/Textures/RuntimeRenderTargetStore.h>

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

// 이름으로 적은 값과 키로 적은 값이 함께 있는가다(같은 파라미터를 가리킬 수 있어 순서가 뜻을
// 갖는다).
bool HasMixedNames(const RuntimeMaterialStore::Record& record) noexcept {
    bool names = false;
    bool keys = false;
    for (const RuntimeMaterialValue& value : record.values) {
        names = names || !value.byKey;
        keys = keys || value.byKey;
    }

    return names && keys;
}

// 값이 바뀌었음을 적는다.
void NoteRuntimeValueChange(RuntimeMaterialStore::Record& record, bool texture) noexcept {
    ++record.version;
    record.textureVersion += texture ? 1u : 0u;
}

} // namespace

RuntimeMaterialStore::RuntimeMaterialStore(Allocator& allocator,
                                           RuntimeRenderTargetStore* renderTargets) noexcept
    : allocator_(allocator), renderTargets_(renderTargets),
      storeId_(nextRuntimeMaterialStore.FetchAdd<platform::MemoryOrder::Relaxed>(1)),
      records_(allocator), laneUses_(allocator) {
}

RuntimeMaterialStore::~RuntimeMaterialStore() noexcept {
    for (Record& record : records_) {
        DropTextureUses(record.values);
        DropFontPage(record);
    }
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

    if (--record->users != 0) {
        return Result<void>::Success();
    }

    DropTextureUses(record->values);
    DropFontPage(*record);
    return records_.TryRemove(id.slot);
}

Result<void> RuntimeMaterialStore::AddTextureUse(const RuntimeMaterialTexture& texture) noexcept {
    if (!texture.renderTarget.IsNull()) {
        return renderTargets_ != nullptr ? renderTargets_->AddUser(texture.renderTarget)
                                         : Result<void>::Failure(ErrorCode::NotFound);
    }

    if (texture.lane.IsNull()) {
        return Result<void>::Success();
    }

    auto uses = laneUses_.FindOrAdd(texture.lane.slot, 0u);
    if (!uses) {
        return Result<void>::Failure(uses.Error());
    }

    ++*uses.Value().value;
    return Result<void>::Success();
}

void RuntimeMaterialStore::DropTextureUse(const RuntimeMaterialTexture& texture) noexcept {
    if (!texture.renderTarget.IsNull()) {
        // 값이 있으면 저장소도 있고 번호도 살아 있다.
        (void)renderTargets_->Release(texture.renderTarget);
        return;
    }

    uint32* uses = texture.lane.IsNull() ? nullptr : laneUses_.Find(texture.lane.slot);
    if (uses != nullptr && --*uses == 0) {
        (void)laneUses_.Erase(texture.lane.slot);
    }
}

void RuntimeMaterialStore::DropTextureUses(const Array<RuntimeMaterialValue>& values) noexcept {
    for (const RuntimeMaterialValue& value : values) {
        DropTextureUse(value.texture);
    }
}

void RuntimeMaterialStore::DropFontPage(Record& record) noexcept {
    if (record.hasFontPage) {
        DropTextureUse(record.fontPage.texture);
        record.fontPage.texture = {};
        record.hasFontPage = false;
    }
}

Result<void> RuntimeMaterialStore::SetScalar(RuntimeMaterialId id,
                                             const RuntimeMaterialParameter& parameter, float value,
                                             bool optional) noexcept {
    const double numbers[] = {static_cast<double>(value)};
    return Store(id, parameter, material::MaterialParameterType::Scalar, numbers, 1, {}, optional);
}

Result<void> RuntimeMaterialStore::SetVector(RuntimeMaterialId id,
                                             const RuntimeMaterialParameter& parameter,
                                             const LinearColor& value, bool optional) noexcept {
    const double numbers[] = {static_cast<double>(value.r), static_cast<double>(value.g),
                              static_cast<double>(value.b), static_cast<double>(value.a)};
    return Store(id, parameter, material::MaterialParameterType::Vector, numbers, 4, {}, optional);
}

Result<void> RuntimeMaterialStore::SetDoubleVector(
    RuntimeMaterialId id, const RuntimeMaterialParameter& parameter,
    const double (&value)[material::MaterialParameterComponents], bool optional) noexcept {
    return Store(id, parameter, material::MaterialParameterType::DoubleVector, value,
                 material::MaterialParameterComponents, {}, optional);
}

Result<void> RuntimeMaterialStore::SetBool(RuntimeMaterialId id,
                                           const RuntimeMaterialParameter& parameter, bool value,
                                           bool optional) noexcept {
    const double numbers[] = {value ? 1.0 : 0.0};
    return Store(id, parameter, material::MaterialParameterType::DynamicBool, numbers, 1, {},
                 optional);
}

Result<void> RuntimeMaterialStore::SetTexture(RuntimeMaterialId id,
                                              const RuntimeMaterialParameter& parameter,
                                              const RuntimeMaterialTexture& value,
                                              bool optional) noexcept {
    return Store(id, parameter, material::MaterialParameterType::Texture, nullptr, 0, value,
                 optional);
}

Result<void> RuntimeMaterialStore::SetVirtualTexture(RuntimeMaterialId id,
                                                     const RuntimeMaterialParameter& parameter,
                                                     AssetId value, bool optional) noexcept {
    return Store(id, parameter, material::MaterialParameterType::RuntimeVirtualTexture, nullptr, 0,
                 RuntimeMaterialTexture(value), optional);
}

Result<void> RuntimeMaterialStore::Store(RuntimeMaterialId id,
                                         const RuntimeMaterialParameter& parameter,
                                         material::MaterialParameterType type,
                                         const double* numbers, usize components,
                                         const RuntimeMaterialTexture& texture,
                                         bool optional) noexcept {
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

    const bool isTexture = type == material::MaterialParameterType::Texture;
    for (usize index = 0; index < record->values.Size(); ++index) {
        RuntimeMaterialValue& value = record->values[index];
        if (!RuntimeValueIs(value, parameter)) {
            continue;
        }

        // 뒤에 다른 값이 있으면 같은 값이어도 순서가 바뀐다(이름과 키로 번갈아 적을 때).
        const bool last = index + 1 == record->values.Size();

        if (value.type == type && value.texture == texture && value.optional == optional &&
            platform::MemoryCompare(value.numbers, stored, sizeof(stored)) == 0 &&
            (last || !HasMixedNames(*record))) {
            return Result<void>::Success();
        }

        if (auto used = AddTextureUse(texture); !used) {
            return used;
        }

        DropTextureUse(value.texture);
        const bool texturesChange =
            isTexture || value.type == material::MaterialParameterType::Texture;
        if (value.type != type) {
            value.type = type;
            value.serial = record->nextSerial++;
        }

        platform::MemoryCopy(value.numbers, stored, sizeof(stored));
        value.texture = texture;
        value.optional = optional;
        if (!last) {
            // 뺀 자리에 다시 넣으므로 할당하지 않는다.
            RuntimeMaterialValue moved = Move(value);
            (void)record->values.TryRemoveAt(index);
            (void)record->values.TryPushBack(Move(moved));
        }

        NoteRuntimeValueChange(*record, texturesChange);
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
    value.optional = optional;
    value.serial = record->nextSerial;
    if (auto used = AddTextureUse(texture); !used) {
        return used;
    }

    if (auto pushed = record->values.TryPushBack(Move(value)); !pushed) {
        DropTextureUse(texture);
        return Result<void>::Failure(pushed.Error());
    }

    ++record->nextSerial;
    NoteRuntimeValueChange(*record, isTexture);
    return Result<void>::Success();
}

Result<void> RuntimeMaterialStore::SetFontPage(RuntimeMaterialId id,
                                               const RuntimeMaterialTexture& page) noexcept {
    Record* record = FindRecord(id);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (record->hasFontPage && record->fontPage.texture == page) {
        return Result<void>::Success();
    }

    if (auto used = AddTextureUse(page); !used) {
        return used;
    }

    DropFontPage(*record);
    record->fontPage.texture = page;
    record->hasFontPage = true;
    NoteRuntimeValueChange(*record, true);
    return Result<void>::Success();
}

Result<void> RuntimeMaterialStore::ClearFontPage(RuntimeMaterialId id) noexcept {
    Record* record = FindRecord(id);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (record->hasFontPage) {
        DropFontPage(*record);
        NoteRuntimeValueChange(*record, true);
    }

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
            const bool texture =
                record->values[index].type == material::MaterialParameterType::Texture;
            DropTextureUse(record->values[index].texture);
            (void)record->values.TryRemoveAt(index);
            NoteRuntimeValueChange(*record, texture);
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

    if (!record->values.IsEmpty() || record->hasFontPage) {
        DropTextureUses(record->values);
        DropFontPage(*record);
        record->values.Clear();
        NoteRuntimeValueChange(*record, true);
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

    return source == target ? Result<void>::Success() : ReplaceValues(*source, *target, false);
}

Result<void> RuntimeMaterialStore::CaptureValues(RuntimeMaterialId from,
                                                 RuntimeMaterialId to) noexcept {
    const Record* source = Find(from);
    Record* target = FindRecord(to);
    if (source == nullptr || target == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (source == target) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto replaced = ReplaceValues(*source, *target, true); !replaced) {
        return replaced;
    }

    // 원본의 원본을 따라간다. 사본을 다시 담아도 알림은 한 자리에 모인다.
    const RuntimeMaterialId origin = source->source.IsNull() ? from : source->source;
    if (target->source != origin) {
        target->source = origin;
        target->reported.Clear();
    }

    return Result<void>::Success();
}

bool RuntimeMaterialStore::NoteReported(RuntimeMaterialId id, uint64 problem) const noexcept {
    const Record* record = Find(id);
    if (record == nullptr) {
        return true;
    }

    if (const Record* origin = Find(record->source)) {
        record = origin;
    }

    for (const uint64 known : record->reported) {
        if (known == problem) {
            return false;
        }
    }

    (void)record->reported.TryPushBack(problem);
    return true;
}

Result<void> RuntimeMaterialStore::ReplaceValues(const Record& source, Record& target,
                                                 bool keepsSerials) noexcept {
    Array<RuntimeMaterialValue> values(allocator_);
    if (auto reserved = values.TryEnsureCapacity(source.values.Size()); !reserved) {
        return reserved;
    }

    uint32 serial = target.nextSerial;
    for (const RuntimeMaterialValue& value : source.values) {
        RuntimeMaterialValue copy(allocator_);
        if (auto copied = CopyRuntimeParameterKey(value.key, copy.key); !copied) {
            return copied;
        }

        copy.name = value.name;
        copy.byKey = value.byKey;
        copy.type = value.type;
        platform::MemoryCopy(copy.numbers, value.numbers, sizeof(copy.numbers));
        copy.texture = value.texture;
        copy.optional = value.optional;
        copy.serial = keepsSerials ? value.serial : serial++;
        (void)values.TryPushBack(Move(copy));
    }

    if (source.hasFontPage) {
        if (auto used = AddTextureUse(source.fontPage.texture); !used) {
            return used;
        }
    }

    for (usize index = 0; index < values.Size(); ++index) {
        if (auto used = AddTextureUse(values[index].texture); !used) {
            while (index-- > 0) {
                DropTextureUse(values[index].texture);
            }

            if (source.hasFontPage) {
                DropTextureUse(source.fontPage.texture);
            }

            return used;
        }
    }

    DropFontPage(target);
    target.fontPage.texture = source.fontPage.texture;
    target.hasFontPage = source.hasFontPage;
    DropTextureUses(target.values);
    target.values = Move(values);
    target.nextSerial = keepsSerials ? source.nextSerial : serial;
    NoteRuntimeValueChange(target, true);
    return Result<void>::Success();
}

void RuntimeMaterialStore::DropLaneTextures() noexcept {
    laneUses_.Clear();
    for (Record& record : records_) {
        const usize before = record.values.Size();
        const bool dropsPage = record.hasFontPage && !record.fontPage.texture.lane.IsNull();
        if (dropsPage) {
            // 사용 수는 위에서 모두 지웠다.
            record.fontPage.texture = {};
            record.hasFontPage = false;
        }

        for (usize index = before; index > 0; --index) {
            if (!record.values[index - 1].texture.lane.IsNull()) {
                (void)record.values.TryRemoveAt(index - 1);
            }
        }

        if (dropsPage || record.values.Size() != before) {
            NoteRuntimeValueChange(record, true);
        }
    }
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

#include <ControlRig/RigHierarchy.h>

namespace rocks {

uint32 RigHierarchy::FindListed(uint32 first, Name name, uint32 module) const noexcept {
    uint32 index = first;
    while (index != NoElement &&
           (metadata_[index].name != name || metadata_[index].module != module)) {
        ++visitedCount_;
        index = metadata_[index].next;
    }

    return index;
}

bool RigHierarchy::FindMetadata(uint32 element, Name name, RigValueView& value,
                                uint32 module) const noexcept {
    return ReadListed(elements_[element].firstMetadata, name, value, module);
}

bool RigHierarchy::FindModuleMetadata(uint32 module, Name name,
                                      RigValueView& value) const noexcept {
    ROCKS_ASSERT(module == NoModule || module < ModuleCount());
    return ReadListed(FirstModuleMetadata(module), name, value, NoModule);
}

bool RigHierarchy::ReadListed(uint32 first, Name name, RigValueView& value,
                              uint32 module) const noexcept {
    const uint32 index = FindListed(first, name, module);
    if (index == NoElement) {
        return false;
    }

    const Metadata& found = metadata_[index];
    value = found.isArray ? RigValueView(found.value)
                          : RigValueView(found.value.Type(), found.value.At(0));
    return true;
}

Result<RigValueSlot> RigHierarchy::EnsureMetadata(uint32 element, Name name, RigValueType type,
                                                  bool isArray, uint32 module) noexcept {
    ROCKS_ASSERT(element < ElementCount());
    return EnsureListed(elements_[element].firstMetadata, name, type, isArray, module);
}

Result<RigValueSlot> RigHierarchy::EnsureModuleMetadata(uint32 module, Name name, RigValueType type,
                                                        bool isArray) noexcept {
    ROCKS_ASSERT(module == NoModule || module < ModuleCount());
    return EnsureListed(FirstModuleMetadata(module), name, type, isArray, NoModule);
}

Result<RigValueSlot> RigHierarchy::EnsureListed(uint32& first, Name name, RigValueType type,
                                                bool isArray, uint32 module) noexcept {
    if (!name.IsValid() || name.IsNone() || static_cast<uint32>(type) >= RigValueTypeCount) {
        return Result<RigValueSlot>::Failure(ErrorCode::InvalidArgument);
    }

    auto taken = TakeMetadata(first, name, module);
    if (!taken) {
        return Result<RigValueSlot>::Failure(taken.Error());
    }

    const uint32 index = taken.Value();
    Metadata& entry = metadata_[index];
    const bool isNew = index == freeMetadata_;
    if (isNew || entry.value.Type() != type || entry.isArray != isArray) {
        if (auto reset = entry.value.Reset(type, isArray ? 0 : 1); !reset) {
            return Result<RigValueSlot>::Failure(reset.Error());
        }

        entry.isArray = isArray;
    }

    if (isNew) {
        LinkMetadata(first, name, module);
    }

    return Result<RigValueSlot>::Success(isArray ? RigValueSlot(entry.value)
                                                 : RigValueSlot(type, entry.value.At(0)));
}

Result<void> RigHierarchy::SetMetadataArray(uint32 element, Name name, const RigArray& source,
                                            uint32 module) noexcept {
    ROCKS_ASSERT(element < ElementCount());
    return SetListedArray(elements_[element].firstMetadata, name, source, module);
}

Result<void> RigHierarchy::SetModuleMetadataArray(uint32 module, Name name,
                                                  const RigArray& source) noexcept {
    ROCKS_ASSERT(module == NoModule || module < ModuleCount());
    return SetListedArray(FirstModuleMetadata(module), name, source, NoModule);
}

Result<void> RigHierarchy::SetListedArray(uint32& first, Name name, const RigArray& source,
                                          uint32 module) noexcept {
    if (!name.IsValid() || name.IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto taken = TakeMetadata(first, name, module);
    if (!taken) {
        return Result<void>::Failure(taken.Error());
    }

    // 자리를 먼저 얻는다. 그 뒤로는 실패하지 않으므로 앞의 값을 잃지 않는다.
    Metadata& entry = metadata_[taken.Value()];
    if (auto reserved = entry.value.ReserveFor(source); !reserved) {
        return reserved;
    }

    if (&entry.value != &source) {
        entry.value.Reset(source.Type());
        const auto copied = entry.value.CopyFrom(source);
        ROCKS_ASSERT(copied.IsOk());
    }

    entry.isArray = true;
    if (taken.Value() == freeMetadata_) {
        LinkMetadata(first, name, module);
    }

    return Result<void>::Success();
}

Result<uint32> RigHierarchy::TakeMetadata(uint32 first, Name name, uint32 module) noexcept {
    const uint32 found = FindListed(first, name, module);
    if (found != NoElement) {
        return Result<uint32>::Success(uint32(found));
    }

    if (freeMetadata_ == NoElement) {
        const uint32 added = static_cast<uint32>(metadata_.Size());
        if (auto pushed = metadata_.TryPushBack(Metadata(elements_.GetAllocator())); !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }

        freeMetadata_ = added;
    }

    return Result<uint32>::Success(uint32(freeMetadata_));
}

void RigHierarchy::LinkMetadata(uint32& first, Name name, uint32 module) noexcept {
    const uint32 index = freeMetadata_;
    Metadata& entry = metadata_[index];
    freeMetadata_ = entry.next;
    entry.name = name;
    entry.module = module;
    entry.next = first;
    first = index;
}

bool RigHierarchy::RemoveMetadata(uint32 element, Name name, uint32 module) noexcept {
    uint32* previous = &elements_[element].firstMetadata;
    while (*previous != NoElement) {
        ++visitedCount_;
        const uint32 index = *previous;
        if (metadata_[index].name == name && metadata_[index].module == module) {
            *previous = metadata_[index].next;
            FreeMetadata(index);
            return true;
        }

        previous = &metadata_[index].next;
    }

    return false;
}

bool RigHierarchy::ClearMetadata(uint32 element, uint32 module) noexcept {
    bool isCleared = false;
    uint32* previous = &elements_[element].firstMetadata;
    while (*previous != NoElement) {
        const uint32 index = *previous;
        if (metadata_[index].module == module) {
            *previous = metadata_[index].next;
            FreeMetadata(index);
            isCleared = true;
        } else {
            previous = &metadata_[index].next;
        }
    }

    return isCleared;
}

void RigHierarchy::ClearModuleMetadata(uint32 module) noexcept {
    uint32& first = FirstModuleMetadata(module);
    while (first != NoElement) {
        const uint32 index = first;
        first = metadata_[index].next;
        FreeMetadata(index);
    }
}

void RigHierarchy::FreeMetadata(uint32 index) noexcept {
    // 비우면 계층을 복사할 때 쓰지 않는 내용을 옮기지 않는다.
    metadata_[index].value.Clear();
    metadata_[index].next = freeMetadata_;
    freeMetadata_ = index;
}

uint32 RigHierarchy::MetadataCount(uint32 element) const noexcept {
    uint32 count = 0;
    for (uint32 index = elements_[element].firstMetadata; index != NoElement;
         index = metadata_[index].next) {
        ++count;
    }

    return count;
}

Name RigHierarchy::MetadataName(uint32 element, uint32 index) const noexcept {
    uint32 entry = elements_[element].firstMetadata;
    for (; index != 0 && entry != NoElement; --index) {
        entry = metadata_[entry].next;
    }

    ROCKS_ASSERT(entry != NoElement);
    return metadata_[entry].name;
}

Result<void> RigHierarchy::ReserveMetadata(const RigHierarchy& source) noexcept {
    const uint32 count = static_cast<uint32>(source.metadata_.Size());
    if (auto reserved = metadata_.TryEnsureCapacity(count); !reserved) {
        return reserved;
    }

    // 모자란 항목은 쓰지 않는 것으로 더한다.
    while (metadata_.Size() < count) {
        Metadata entry(elements_.GetAllocator());
        entry.next = freeMetadata_;
        freeMetadata_ = static_cast<uint32>(metadata_.Size());
        (void)metadata_.TryPushBack(Move(entry));
    }

    for (uint32 index = 0; index < count; ++index) {
        if (auto reserved = metadata_[index].value.ReserveFor(source.metadata_[index].value);
            !reserved) {
            return reserved;
        }
    }

    return Result<void>::Success();
}

void RigHierarchy::CopyMetadata(const RigHierarchy& source) noexcept {
    const uint32 count = static_cast<uint32>(source.metadata_.Size());
    for (uint32 index = 0; index < count; ++index) {
        const Metadata& from = source.metadata_[index];
        Metadata& to = metadata_[index];
        to.name = from.name;
        to.module = from.module;
        to.isArray = from.isArray;
        to.next = from.next;
        to.value.Reset(from.value.Type());
        const auto copied = to.value.CopyFrom(from.value);
        ROCKS_ASSERT(copied.IsOk());
    }

    ownMetadata_ = source.ownMetadata_;
    freeMetadata_ = source.freeMetadata_;
    for (uint32 index = count; index < metadata_.Size(); ++index) {
        metadata_[index].next = freeMetadata_;
        freeMetadata_ = index;
    }
}

} // namespace rocks

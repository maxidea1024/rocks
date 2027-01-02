#include <Plume/PlumeCollectionLayout.h>

#include "PlumeLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Plume/PlumeParameterCollection.h>
#include <Plume/PlumeStoredParameterCheck.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>

namespace rocks {

namespace {

// 컬렉션 매개변수 이름의 첫 마디다(ASCII 대소문자 무시).
constexpr StringView LayoutHead = "NPC.";
// position·double 값의 정렬이다(double 성분).
constexpr uint32 LayoutDoubleAlignment = 8;

// name이 "NPC.<space>."(앞 두 마디 ASCII 대소문자 무시)로 시작하는가.
bool LayoutHasPrefix(StringView name, StringView space) noexcept {
    const usize head = LayoutHead.ByteCount();
    const usize prefix = head + space.ByteCount() + 1;
    return name.ByteCount() >= prefix &&
           EqualsIgnoringAsciiCase(name.SliceBytes(0, head), LayoutHead) &&
           EqualsIgnoringAsciiCase(name.SliceBytes(head, space.ByteCount()), space) &&
           name.Data()[prefix - 1] == '.';
}

uint32 LayoutAlign(uint32 offset, uint32 alignment) noexcept {
    return (offset + alignment - 1) / alignment * alignment;
}

// 값 byte의 정렬이다(저장 꼴 — position은 double).
uint32 LayoutAlignmentOf(PlumeTypeId type) noexcept {
    if (type == PlumeTypes::Position || type == PlumeTypes::Double) {
        return LayoutDoubleAlignment;
    }

    const uint32 alignment = PlumeTypeRegistry::Layout(type)->valueAlignment;
    return alignment == 0 ? 1 : alignment;
}

// 잘못된 컬렉션이다(Error 로그와 CorruptData).
Result<SharedPtr<const PlumeCollectionLayout>> LayoutInvalid(AssetId asset, StringView reason,
                                                             StringView parameter) noexcept {
    Log::Error(LogPlume, "Plume parameter collection {Collection} is invalid: {Reason} {Parameter}",
               asset, reason, parameter);
    return Result<SharedPtr<const PlumeCollectionLayout>>::Failure(ErrorCode::CorruptData);
}

} // namespace

PlumeCollectionLayout::PlumeCollectionLayout(Allocator& allocator) noexcept
    : namespace_(allocator), entries_(allocator), defaults_(allocator), defaultObjects_(allocator),
      materialLinks_(allocator), driven_(allocator) {
}

Result<SharedPtr<const PlumeCollectionLayout>>
PlumeCollectionLayout::Make(Allocator& allocator, const PlumeParameterCollection& collection,
                            AssetId asset, NamePool& names) noexcept {
    using Out = Result<SharedPtr<const PlumeCollectionLayout>>;
    if (collection.collectionNamespace.IsNone()) {
        return LayoutInvalid(asset, "its namespace is empty", "");
    }

    auto spaceText = names.Acquire(collection.collectionNamespace);
    if (!spaceText) {
        return Out::Failure(spaceText.Error());
    }

    const StringView space = spaceText.Value().View();
    for (usize index = 0; index < space.ByteCount(); ++index) {
        if (space.Data()[index] == '.') {
            return LayoutInvalid(asset, "its namespace contains '.'", space);
        }
    }

    auto made = SharedPtr<PlumeCollectionLayout>::TryMake(allocator, allocator);
    if (!made) {
        return Out::Failure(made.Error());
    }

    PlumeCollectionLayout& layout = *made.Value();
    layout.asset_ = asset;
    if (auto copied = layout.namespace_.TryAppend(space); !copied) {
        return Out::Failure(copied.Error());
    }

    // 1) 매개변수마다 검사하고 자리를 정한다.
    uint32 offset = 0;
    int32 objects = 0;
    for (const PlumeStoredParameter& stored : collection.parameters) {
        auto nameText = names.Acquire(stored.name);
        if (!nameText) {
            return Out::Failure(nameText.Error());
        }

        const StringView name = nameText.Value().View();
        if (!LayoutHasPrefix(name, space) ||
            name.ByteCount() == LayoutHead.ByteCount() + space.ByteCount() + 1) {
            return LayoutInvalid(asset,
                                 "a parameter name does not start with NPC.<namespace>.:", name);
        }

        if (stored.isStatic) {
            return LayoutInvalid(asset, "a parameter is static:", name);
        }

        for (const PlumeCollectionLayoutEntry& earlier : layout.entries_) {
            if (EqualsIgnoringAsciiCase(earlier.name.View(), name)) {
                return LayoutInvalid(asset, "a parameter name appears twice:", name);
            }
        }

        auto type = PlumeCheckStoredParameter(stored, names);
        if (!type) {
            if (type.Error() == ErrorCode::OutOfMemory) {
                return Out::Failure(type.Error());
            }

            return LayoutInvalid(asset, "a stored parameter value is invalid:", name);
        }

        auto added = layout.entries_.TryEmplaceBack(allocator);
        if (!added) {
            return Out::Failure(added.Error());
        }

        PlumeCollectionLayoutEntry& entry = *added.Value();
        if (auto copied = entry.name.TryAppend(name); !copied) {
            return Out::Failure(copied.Error());
        }

        entry.type = type.Value();
        if (PlumeStoredHoldsObject(entry.type)) {
            entry.objectSlot = objects++;
            continue;
        }

        entry.size = static_cast<uint32>(PlumeStoredValueBytes(entry.type));
        entry.offset = LayoutAlign(offset, LayoutAlignmentOf(entry.type));
        offset = entry.offset + entry.size;
    }

    if (static_cast<usize>(objects) != collection.parameterObjects.Size()) {
        return LayoutInvalid(asset,
                             "its object table does not have one object per object or data port "
                             "parameter",
                             "");
    }

    // 2) 기본값과 객체 표다.
    if (auto sized = layout.defaults_.TryResize(offset); !sized) {
        return Out::Failure(sized.Error());
    }

    if (offset > 0) {
        platform::MemoryZero(layout.defaults_.Data(), offset);
    }

    for (usize index = 0; index < layout.entries_.Size(); ++index) {
        const PlumeCollectionLayoutEntry& entry = layout.entries_[index];
        if (entry.size > 0) {
            platform::MemoryCopy(layout.defaults_.Data() + entry.offset,
                                 collection.parameters[index].value.Data(), entry.size);
        }
    }

    for (const ObjectHandle object : collection.parameterObjects.View()) {
        if (auto pushed = layout.defaultObjects_.TryPushBack(object); !pushed) {
            return Out::Failure(pushed.Error());
        }
    }

    return Out::Success(SharedPtr<const PlumeCollectionLayout>(Move(made.Value())));
}

AssetId PlumeCollectionLayout::Asset() const noexcept {
    return asset_;
}

StringView PlumeCollectionLayout::Namespace() const noexcept {
    return namespace_.View();
}

Span<const PlumeCollectionLayoutEntry> PlumeCollectionLayout::Entries() const noexcept {
    return entries_.View();
}

Span<const uint8> PlumeCollectionLayout::Defaults() const noexcept {
    return defaults_.View();
}

Span<const ObjectHandle> PlumeCollectionLayout::DefaultObjects() const noexcept {
    return defaultObjects_.View();
}

usize PlumeCollectionLayout::ValueBytes() const noexcept {
    return defaults_.Size();
}

int32 PlumeCollectionLayout::Find(StringView name) const noexcept {
    const StringView space = namespace_.View();
    const bool full = LayoutHasPrefix(name, space);
    const usize skip = LayoutHead.ByteCount() + space.ByteCount() + 1;
    for (usize index = 0; index < entries_.Size(); ++index) {
        const StringView entry = entries_[index].name.View();
        // 전체 이름이면 그대로, 아니면 entry의 접두 뒤(짧은 이름)와 견준다.
        const bool same =
            full ? EqualsIgnoringAsciiCase(entry, name)
                 : EqualsIgnoringAsciiCase(entry.SliceBytes(skip, entry.ByteCount() - skip), name);
        if (same) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

bool PlumeCollectionLayout::SameShape(const PlumeCollectionLayout& other) const noexcept {
    if (entries_.Size() != other.entries_.Size() || defaults_.Size() != other.defaults_.Size()) {
        return false;
    }

    for (usize index = 0; index < entries_.Size(); ++index) {
        const PlumeCollectionLayoutEntry& left = entries_[index];
        const PlumeCollectionLayoutEntry& right = other.entries_[index];
        if (left.type != right.type || left.offset != right.offset ||
            left.objectSlot != right.objectSlot || left.name.View() != right.name.View()) {
            return false;
        }
    }

    return true;
}

Result<SharedPtr<const PlumeCollectionLayout>>
PlumeCollectionLayout::WithMaterialLinks(Allocator& allocator, const PlumeCollectionLayout& base,
                                         AssetId material,
                                         Span<const PlumeCollectionMaterialLink> links) noexcept {
    using Out = Result<SharedPtr<const PlumeCollectionLayout>>;
    const usize count = base.entries_.Size();
    for (usize index = 0; index < links.Size(); ++index) {
        const PlumeCollectionMaterialLink& link = links[index];
        if (link.entry >= count || (index > 0 && links[index - 1].entry >= link.entry)) {
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        const PlumeTypeId type = base.entries_[link.entry].type;
        if (type != (link.vector ? PlumeTypes::Color : PlumeTypes::Float)) {
            return Out::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto made = SharedPtr<PlumeCollectionLayout>::TryMake(allocator, allocator);
    if (!made) {
        return Out::Failure(made.Error());
    }

    PlumeCollectionLayout& layout = *made.Value();
    layout.asset_ = base.asset_;
    if (auto copied = layout.namespace_.TryAppend(base.namespace_.View()); !copied) {
        return Out::Failure(copied.Error());
    }

    for (const PlumeCollectionLayoutEntry& entry : base.entries_) {
        auto added = layout.entries_.TryEmplaceBack(allocator);
        if (!added) {
            return Out::Failure(added.Error());
        }

        PlumeCollectionLayoutEntry& copy = *added.Value();
        if (auto copied = copy.name.TryAppend(entry.name.View()); !copied) {
            return Out::Failure(copied.Error());
        }

        copy.type = entry.type;
        copy.offset = entry.offset;
        copy.size = entry.size;
        copy.objectSlot = entry.objectSlot;
    }

    if (auto copied = layout.defaults_.TryAppend(base.defaults_.View()); !copied) {
        return Out::Failure(copied.Error());
    }

    if (auto copied = layout.defaultObjects_.TryAppend(base.defaultObjects_.View()); !copied) {
        return Out::Failure(copied.Error());
    }

    if (!material.IsNull()) {
        layout.materialCollection_ = material;
        if (auto copied = layout.materialLinks_.TryAppend(links); !copied) {
            return Out::Failure(copied.Error());
        }

        if (auto sized = layout.driven_.TryResize(count); !sized) {
            return Out::Failure(sized.Error());
        }

        for (usize index = 0; index < count; ++index) {
            layout.driven_[index] = false;
        }

        for (const PlumeCollectionMaterialLink& link : links) {
            layout.driven_[link.entry] = true;
        }
    }

    return Out::Success(SharedPtr<const PlumeCollectionLayout>(Move(made.Value())));
}

AssetId PlumeCollectionLayout::MaterialCollection() const noexcept {
    return materialCollection_;
}

Span<const PlumeCollectionMaterialLink> PlumeCollectionLayout::MaterialLinks() const noexcept {
    return materialLinks_.View();
}

bool PlumeCollectionLayout::IsDriven(usize entry) const noexcept {
    return !driven_.IsEmpty() && driven_[entry];
}

} // namespace rocks

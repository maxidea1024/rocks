#include "WorldConditionsLog.h"

#include <Core/Move.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <WorldConditions/WorldConditionContextLayout.h>
#include <WorldConditions/WorldConditionLimits.h>
#include <WorldConditions/WorldConditionSchema.h>

namespace rocks {

Result<SharedPtr<const WorldConditionContextLayout>>
WorldConditionContextLayout::Make(TypeRegistry& types, const WorldConditionSchema& schema,
                                  StringView owner, Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<const WorldConditionContextLayout>>;
    const Span<const WorldConditionDataDesc> descs = schema.ContextDataDescs();
    if (descs.Size() > WorldConditionMaxContextData) {
        Log::Error(LogWorldConditions,
                   "World conditions ({Owner}): the schema has more than {Limit} context data",
                   owner, WorldConditionMaxContextData);
        return Made::Failure(ErrorCode::CapacityExceeded);
    }

    auto made = SharedPtr<WorldConditionContextLayout>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    WorldConditionContextLayout& layout = *made.Value();
    for (const WorldConditionDataDesc& desc : descs) {
        if (desc.name.IsEmpty() || layout.Find(desc.name).IsValid()) {
            Log::Error(LogWorldConditions,
                       "World conditions ({Owner}): the schema context data name ({Name}) is empty "
                       "or used twice",
                       owner, desc.name);
            return Made::Failure(ErrorCode::InvalidArgument);
        }

        // Acquire는 클래스만 연다. 클래스가 아니면 struct여야 한다.
        const bool isClass = types.Acquire(desc.type).IsOk();
        if (!isClass && !types.AcquireValueType(desc.type, TypeKind::Struct)) {
            Log::Error(
                LogWorldConditions,
                "World conditions ({Owner}): the type of the schema context data ({Name}) is "
                "not a registered class or struct",
                owner, desc.name);
            return Made::Failure(ErrorCode::InvalidArgument);
        }

        Entry entry;
        entry.type = desc.type;
        entry.nameBegin = static_cast<uint32>(layout.text_.ByteCount());
        entry.nameSize = static_cast<uint32>(desc.name.ByteCount());
        entry.contextType = desc.contextType;
        entry.isClass = isClass;
        if (auto appended = layout.text_.TryAppend(desc.name); !appended) {
            return Made::Failure(appended.Error());
        }

        if (auto pushed = layout.entries_.TryPushBack(entry); !pushed) {
            return Made::Failure(pushed.Error());
        }
    }

    return Made::Success(Move(made.Value()));
}

WorldConditionDataRef WorldConditionContextLayout::Find(StringView name) const noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (NameAt(index) == name) {
            return WorldConditionDataRef{static_cast<uint8>(index), entries_[index].contextType};
        }
    }

    return WorldConditionDataRef{};
}

} // namespace rocks

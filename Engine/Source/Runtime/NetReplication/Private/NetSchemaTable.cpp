#include <NetReplication/NetSchemaTable.h>

#include <Core/Algorithms.h>
#include <NetBase/NetMemory.h>

namespace rocks::net {

NetSchemaTable::NetSchemaTable() noexcept : types_(NetAllocator()) {
}

Result<NetSchemaTable>
NetSchemaTable::TryMake(Span<const SharedPtr<const NetTypeSchema>> types) noexcept {
    NetSchemaTable table;
    if (auto reserved = table.types_.TryReserve(types.Size()); !reserved) {
        return Result<NetSchemaTable>::Failure(reserved.Error());
    }

    for (const SharedPtr<const NetTypeSchema>& type : types) {
        if (!type) {
            return Result<NetSchemaTable>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto pushed = table.types_.TryPushBack(type); !pushed) {
            return Result<NetSchemaTable>::Failure(pushed.Error());
        }
    }

    algo::Sort(table.types_.View(), [](const SharedPtr<const NetTypeSchema>& left,
                                       const SharedPtr<const NetTypeSchema>& right) noexcept {
        return GuidLess(left->Type().Id(), right->Type().Id());
    });
    for (usize index = 1; index < table.types_.Size(); ++index) {
        if (table.types_[index - 1]->Type().Id() == table.types_[index]->Type().Id()) {
            return Result<NetSchemaTable>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<NetSchemaTable>::Success(Move(table));
}

uint32 NetSchemaTable::Find(TypeId type) const noexcept {
    uint32 low = 0;
    uint32 high = Count();
    while (low < high) {
        const uint32 middle = low + (high - low) / 2;
        if (GuidLess(types_[middle]->Type().Id(), type)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < Count() && types_[low]->Type().Id() == type ? low : NotFound;
}

} // namespace rocks::net

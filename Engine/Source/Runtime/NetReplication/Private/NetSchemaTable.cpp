#include <NetReplication/NetSchemaTable.h>

#include <Core/Algorithms.h>
#include <NetBase/NetMemory.h>

namespace rocks::net {
namespace {

// 안정 타입 ID 순으로 모은다.
template <class Schema>
Result<void> Gather(Span<const SharedPtr<const Schema>> from,
                    Array<SharedPtr<const Schema>>& to) noexcept {
    if (auto reserved = to.TryReserve(from.Size()); !reserved) {
        return reserved;
    }

    for (const SharedPtr<const Schema>& type : from) {
        if (!type) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto pushed = to.TryPushBack(type); !pushed) {
            return pushed;
        }
    }

    algo::Sort(to.View(), [](const SharedPtr<const Schema>& left,
                             const SharedPtr<const Schema>& right) noexcept {
        return GuidLess(left->Type().Id(), right->Type().Id());
    });
    for (usize index = 1; index < to.Size(); ++index) {
        if (to[index - 1]->Type().Id() == to[index]->Type().Id()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

template <class Schema>
uint32 FindSorted(Span<const SharedPtr<const Schema>> types, TypeId type) noexcept {
    const auto count = static_cast<uint32>(types.Size());
    uint32 low = 0;
    uint32 high = count;
    while (low < high) {
        const uint32 middle = low + (high - low) / 2;
        if (GuidLess(types[middle]->Type().Id(), type)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < count && types[low]->Type().Id() == type ? low : NetSchemaTable::NotFound;
}

} // namespace

NetSchemaTable::NetSchemaTable() noexcept : types_(NetAllocator()), inputs_(NetAllocator()) {
}

Result<NetSchemaTable>
NetSchemaTable::TryMake(Span<const SharedPtr<const NetTypeSchema>> types,
                        Span<const SharedPtr<const NetInputSchema>> inputs) noexcept {
    NetSchemaTable table;
    auto gathered = Gather(types, table.types_);
    if (gathered) {
        gathered = Gather(inputs, table.inputs_);
    }

    return gathered ? Result<NetSchemaTable>::Success(Move(table))
                    : Result<NetSchemaTable>::Failure(gathered.Error());
}

uint32 NetSchemaTable::Find(TypeId type) const noexcept {
    return FindSorted(types_.View(), type);
}

uint32 NetSchemaTable::FindInputNumber(TypeId type) const noexcept {
    return FindSorted(inputs_.View(), type);
}

SharedPtr<const NetInputSchema> NetSchemaTable::FindInput(TypeId type) const noexcept {
    const uint32 found = FindInputNumber(type);
    return found != NotFound ? inputs_[found] : SharedPtr<const NetInputSchema>{};
}

} // namespace rocks::net

#include "Translator.h"

// 사용자 aggregate 배치·기록 저장이다(Docs/Design/MaterialSystem 6.12절 개정 88).
namespace rocks::material::detail {

uint32 Translator::FindAggregateLayout(Guid asset) const noexcept {
    for (usize index = 0; index < aggregateLayouts_.Size(); ++index) {
        if (aggregateLayouts_[index].asset == asset) {
            return static_cast<uint32>(index);
        }
    }

    return NoAggregateLayout;
}

Result<uint32> Translator::AddAggregateLayout(Guid asset, StringView name,
                                              Span<const AggregateSlot> slots) noexcept {
    AggregateLayout layout;
    layout.asset = asset;
    layout.name = name;
    layout.firstSlot = static_cast<uint32>(aggregateSlots_.Size());
    layout.slotCount = static_cast<uint32>(slots.Size());
    for (const AggregateSlot& slot : slots) {
        if (auto added = aggregateSlots_.TryPushBack(slot); !added) {
            return Result<uint32>::Failure(added.Error());
        }
    }

    const uint32 index = static_cast<uint32>(aggregateLayouts_.Size());
    if (auto added = aggregateLayouts_.TryPushBack(layout); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    return Result<uint32>::Success(index);
}

Result<IrValueId> Translator::AddAggregate(uint32 layout, Span<const IrValueId> values) noexcept {
    if (layout >= aggregateLayouts_.Size() ||
        values.Size() != aggregateLayouts_[layout].slotCount) {
        return Result<IrValueId>::Failure(ErrorCode::InvalidArgument);
    }

    AggregateRecord record;
    record.layout = layout;
    record.first = static_cast<uint32>(aggregateValues_.Size());
    for (IrValueId value : values) {
        if (auto added = aggregateValues_.TryPushBack(value); !added) {
            return Result<IrValueId>::Failure(added.Error());
        }
    }

    const uint32 index = static_cast<uint32>(aggregateRecords_.Size());
    if (auto added = aggregateRecords_.TryPushBack(record); !added) {
        return Result<IrValueId>::Failure(added.Error());
    }

    return builder_.AggregateRef(index);
}

Result<bool> Translator::CopyAggregate(IrValueId value, uint32& layout,
                                       Array<IrValueId>& out) const noexcept {
    layout = NoAggregateLayout;
    out.Clear();
    if (value == NoIrValue || value >= builder_.Count()) {
        return Result<bool>::Success(false);
    }

    const IrValue& reference = builder_.Value(value);
    if (reference.op != IrOp::AggregateRef || reference.immediate[0] >= aggregateRecords_.Size()) {
        return Result<bool>::Success(false);
    }

    const AggregateRecord& record = aggregateRecords_[static_cast<usize>(reference.immediate[0])];
    const uint32 count = aggregateLayouts_[record.layout].slotCount;
    for (uint32 index = 0; index < count; ++index) {
        if (auto added = out.TryPushBack(aggregateValues_[record.first + index]); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    layout = record.layout;
    return Result<bool>::Success(true);
}

} // namespace rocks::material::detail

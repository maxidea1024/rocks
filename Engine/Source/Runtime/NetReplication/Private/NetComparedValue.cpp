#include <NetReplication/NetComparedValue.h>

#include "NetValueOps.h"

#include <Base/InitializerList.h>
#include <NetBase/NetMemory.h>
#include <Platform/Fatal.h>

namespace rocks::net {

NetElementDiff::NetElementDiff() noexcept
    : added(NetAllocator()), changed(NetAllocator()), removed(NetAllocator()) {
}

NetComparedValue::NetComparedValue() noexcept : order_(NetAllocator()) {
}

NetComparedValue::~NetComparedValue() {
    Reset();
}

NetComparedValue::NetComparedValue(NetComparedValue&& other) noexcept
    : schema_(other.schema_), cell_(other.cell_), field_(other.field_), clamped_(other.clamped_),
      order_(Move(other.order_)) {
    other.schema_ = nullptr;
    other.cell_ = nullptr;
    other.clamped_ = false;
}

NetComparedValue& NetComparedValue::operator=(NetComparedValue&& other) noexcept {
    if (this != &other) {
        Reset();
        schema_ = other.schema_;
        cell_ = other.cell_;
        field_ = other.field_;
        clamped_ = other.clamped_;
        order_ = Move(other.order_);
        other.schema_ = nullptr;
        other.cell_ = nullptr;
        other.clamped_ = false;
    }

    return *this;
}

void NetComparedValue::Reset() noexcept {
    if (cell_ != nullptr) {
        const NetValueContext context;
        NetValueOps(schema_->Nodes(), *schema_->allocator_, context)
            .Release(schema_->FieldNode(field_), cell_);
        if (!schema_->allocator_->Deallocate(cell_)) {
            platform::Fatal("NetComparedValue: a cell does not belong to its allocator");
        }
    }

    schema_ = nullptr;
    cell_ = nullptr;
    clamped_ = false;
    order_.Clear();
}

Result<NetComparedValue> NetSchema::MakeCell(usize field) const noexcept {
    // 복제할 멤버가 없는 struct는 크기가 0이다. 그래도 칸이 있어야 견줄 수 없는 값과 구별된다.
    const usize size = FieldNode(field).stateSize;
    const usize bytes = size == 0 ? 1 : size;
    auto memory = allocator_->Allocate(bytes, NetStateAlignment);
    if (!memory) {
        return Result<NetComparedValue>::Failure(memory.Error());
    }

    platform::MemoryZero(memory.Value(), bytes);
    NetComparedValue made;
    made.schema_ = this;
    made.cell_ = static_cast<uint8*>(memory.Value());
    made.field_ = field;
    return Result<NetComparedValue>::Success(Move(made));
}

Result<NetComparedValue> NetSchema::CopyValue(usize field, Span<const uint8> state) const noexcept {
    ROCKS_ASSERT(state.Size() >= stateSize_);
    auto made = MakeCell(field);
    if (!made) {
        return made;
    }

    const NetValueNode& node = FieldNode(field);
    const NetValueContext context;
    NetValueOps ops(nodes_.View(), *allocator_, context);
    // 도중에 실패하면 made가 만들던 블록을 돌려준다.
    auto done = ops.Copy(node, state.Data() + node.stateOffset, made.Value().cell_);
    return done ? Move(made) : Result<NetComparedValue>::Failure(done.Error());
}

Result<void> NetSchema::Dequantize(const NetComparedValue& kept, void* value,
                                   const NetValueContext& context) const noexcept {
    ROCKS_ASSERT(kept.schema_ == this && kept.cell_ != nullptr);
    return DequantizeCell(kept.field_, kept.cell_, value, context);
}

Result<NetComparedValue>
NetSchema::QuantizeForCompare(usize field, const void* value,
                              const NetValueContext& context) const noexcept {
    using Made = Result<NetComparedValue>;
    ROCKS_ASSERT(context.targets == nullptr);
    const NetValueNode& node = FieldNode(field);
    auto cell = MakeCell(field);
    if (!cell) {
        return cell;
    }

    NetComparedValue made = Move(cell.Value());
    Array<uint32> order(*allocator_);
    NetValueOps ops(nodes_.View(), *allocator_, context);
    if (IsKeyedForm(node.form)) {
        ops.KeepOrder(node, order);
    }

    // 도중에 실패하면 made가 만들던 블록을 돌려준다.
    if (auto done = ops.Quantize(node, MemberOf(fields_[field], value), made.cell_); !done) {
        return Made::Failure(done.Error());
    }

    made.clamped_ = ops.Clamped();
    made.order_ = Move(order);
    return Made::Success(Move(made));
}

bool NetSchema::IsSame(const NetComparedValue& left, const NetComparedValue& right) const noexcept {
    ROCKS_ASSERT(left.schema_ == this && right.schema_ == this && left.field_ == right.field_);
    const NetValueContext context;
    const NetValueOps ops(nodes_.View(), *allocator_, context);
    return !left.clamped_ && !right.clamped_ &&
           ops.IsSame(FieldNode(left.field_), left.cell_, right.cell_);
}

Result<void> NetSchema::DiffElements(usize field, const NetComparedValue& before,
                                     const void* previous, const NetComparedValue& after,
                                     const void* current, NetElementDiff& out,
                                     const NetValueContext& context) const noexcept {
    const NetValueNode& node = FieldNode(field);
    ROCKS_ASSERT(IsKeyedForm(node.form));
    out.Clear();
    const RuntimeContainerOps& container = *node.container;
    const usize previousCount = container.count(MemberOf(fields_[field], previous));
    const void* now = MemberOf(fields_[field], current);
    const usize currentCount = container.count(now);
    // 아래의 더하기가 실패하지 않게 먼저 잡는다.
    for (Array<uint32>* list : {&out.added, &out.changed}) {
        if (auto reserved = list->TryReserve(currentCount); !reserved) {
            return reserved;
        }
    }

    if (auto reserved = out.removed.TryReserve(previousCount); !reserved) {
        return reserved;
    }

    const bool comparable =
        !before.IsEmpty() && !before.clamped_ && !after.IsEmpty() && !after.clamped_;
    if (comparable) {
        ROCKS_ASSERT(before.field_ == field && after.field_ == field);
        NetValueOps ops(nodes_.View(), *allocator_, context);
        ops.DiffKeyed(node, NetValueOps::OrderedCell{before.cell_, before.order_.View()},
                      NetValueOps::OrderedCell{after.cell_, after.order_.View()}, out);
    } else {
        // 견줄 수 없으면 앞의 원소는 모두 없어지고 지금 원소는 모두 새로 온 것이다.
        for (usize index = 0; index < previousCount; ++index) {
            (void)out.removed.TryPushBack(static_cast<uint32>(index));
        }

        for (usize index = 0; index < currentCount; ++index) {
            (void)out.added.TryPushBack(static_cast<uint32>(index));
        }
    }

    out.added.Sort();
    out.changed.Sort();
    out.removed.Sort();
    if (container.nextPosition == nullptr) {
        return Result<void>::Success();
    }

    // 여기까지는 순회한 순서다. 지금 컨테이너에는 빈 자리가 있을 수 있다. 이전 값은 빈 자리 없이
    // 만든 사본이라 순서가 곧 자리다.
    usize position = container.nextPosition(now, 0);
    usize added = 0;
    usize changed = 0;
    for (usize index = 0; index < currentCount; ++index) {
        if (added < out.added.Size() && out.added[added] == index) {
            out.added[added++] = static_cast<uint32>(position);
        } else if (changed < out.changed.Size() && out.changed[changed] == index) {
            out.changed[changed++] = static_cast<uint32>(position);
        }

        position = container.nextPosition(now, position + 1);
    }

    return Result<void>::Success();
}

} // namespace rocks::net

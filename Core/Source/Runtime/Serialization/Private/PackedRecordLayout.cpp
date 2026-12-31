#include <Serialization/PackedRecordLayout.h>

#include <Core/Algorithms.h>

#include "PackedRecordWire.h"

namespace rocks {

uint32 PackedRecordLeafBytes(uint32 wireType) noexcept {
    switch (static_cast<WireType>(wireType)) {
    case WireType::Bool:
        return 1;
    case WireType::U32:
    case WireType::F32:
        return 4;
    case WireType::U64:
    case WireType::I64:
    case WireType::F64:
        return 8;
    default:
        return 0;
    }
}

PackedRecordLayout::PackedRecordLayout(Allocator& allocator) noexcept : nodes_(allocator) {
}

Result<void> PackedRecordLayout::Begin(Guid structure, uint32 version) noexcept {
    nodes_.Clear();
    structure_ = structure;
    version_ = version;
    childCount_ = 0;
    rowBytes_ = 0;
    depth_ = 0;
    open_ = PackedRecordRoot;
    finished_ = false;
    if (structure == Guid{} || version == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    depth_ = 1;
    return Result<void>::Success();
}

Result<void> PackedRecordLayout::Append(PackedRecordNode node) noexcept {
    if (depth_ == 0 || node.field == Guid{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (nodes_.Size() >= MaxPackedRecordNodes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    node.parent = open_;
    node.next = static_cast<uint32>(nodes_.Size()) + 1;
    node.rowOffset = rowBytes_;
    if (auto pushed = nodes_.TryPushBack(node); !pushed) {
        return pushed;
    }

    uint32& children = open_ == PackedRecordRoot ? childCount_ : nodes_[open_].childCount;
    ++children;
    return Result<void>::Success();
}

Result<void> PackedRecordLayout::AddLeaf(Guid field, uint32 wireType) noexcept {
    const uint32 bytes = PackedRecordLeafBytes(wireType);
    if (bytes == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    PackedRecordNode node;
    node.field = field;
    node.wireType = wireType;
    if (auto appended = Append(node); !appended) {
        return appended;
    }

    // 노드 4,096개 × 8 byte라 넘치지 않는다.
    rowBytes_ += bytes;
    return Result<void>::Success();
}

Result<void> PackedRecordLayout::BeginStruct(Guid field, Guid structure, uint32 version) noexcept {
    if (structure == Guid{} || version == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (depth_ >= MaxPackedRecordDepth) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    PackedRecordNode node;
    node.field = field;
    node.wireType = static_cast<uint32>(WireType::Record);
    node.structure = structure;
    node.version = version;
    if (auto appended = Append(node); !appended) {
        return appended;
    }

    open_ = static_cast<uint32>(nodes_.Size()) - 1;
    ++depth_;
    return Result<void>::Success();
}

Result<void> PackedRecordLayout::EndStruct() noexcept {
    if (open_ == PackedRecordRoot || nodes_[open_].childCount == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    PackedRecordNode& node = nodes_[open_];
    node.next = static_cast<uint32>(nodes_.Size());
    open_ = node.parent;
    --depth_;
    return Result<void>::Success();
}

Result<void> PackedRecordLayout::Finish() noexcept {
    // 모든 struct에 자식이 있으므로 자식이 있으면 잎도 하나 이상 있다.
    if (depth_ != 1 || childCount_ == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto checked = CheckFieldIds(); !checked) {
        return checked;
    }

    depth_ = 0;
    finished_ = true;
    return Result<void>::Success();
}

Result<void> PackedRecordLayout::CheckFieldIds() const noexcept {
    if (nodes_.Size() < 2) {
        return Result<void>::Success();
    }

    // 부모와 필드 ID로 정렬하면 같은 부모 안의 중복이 이웃한다.
    Array<uint32> order(nodes_.GetAllocator());
    auto slots = order.TryAppendUninitialized(nodes_.Size());
    if (!slots) {
        return Result<void>::Failure(slots.Error());
    }

    for (usize index = 0; index < nodes_.Size(); ++index) {
        slots.Value()[index] = static_cast<uint32>(index);
    }

    const PackedRecordNode* const nodes = nodes_.Data();
    algo::Sort(order.View(), [nodes](uint32 left, uint32 right) noexcept {
        const PackedRecordNode& a = nodes[left];
        const PackedRecordNode& b = nodes[right];
        if (a.parent != b.parent) {
            return a.parent < b.parent;
        }

        return a.field.high != b.field.high ? a.field.high < b.field.high
                                            : a.field.low < b.field.low;
    });
    for (usize index = 1; index < order.Size(); ++index) {
        const PackedRecordNode& before = nodes[order[index - 1]];
        const PackedRecordNode& after = nodes[order[index]];
        if (before.parent == after.parent && before.field == after.field) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return Result<void>::Success();
}

usize PackedRecordLayout::HeaderBytes() const noexcept {
    usize bytes = detail::PackedRecordsRootBytes;
    for (const PackedRecordNode& node : nodes_) {
        bytes += node.childCount != 0 ? detail::PackedRecordStructNodeBytes
                                      : detail::PackedRecordLeafNodeBytes;
    }

    return bytes;
}

} // namespace rocks

#include "NetEnumCell.h"
#include "NetRealCell.h"
#include "NetScalarCell.h"
#include "NetValueOps.h"

#include <Object/RuntimeTypeOps.h>

// 예측한 값을 받은 값과 견주는 데 쓰는 일이다(Docs/Design/GameNetworking 9.22절).
namespace rocks::net {

namespace {

// 상태가 밖에 두는 블록의 자리다.
uint8* BlockSlot(const NetValueNode& node, uint8* cell) noexcept {
    return node.form == NetValueForm::SoftObject ? cell + offsetof(NetSoftCell, path) : cell;
}

NetStateBlock* LoadBlock(const uint8* slot) noexcept {
    NetStateBlock* block = nullptr;
    platform::MemoryCopy(&block, slot, sizeof(block));
    return block;
}

// 원소가 상태 칸 안에 있는 형식인지다.
bool IsInline(NetValueForm form) noexcept {
    return form == NetValueForm::Struct || form == NetValueForm::Optional ||
           form == NetValueForm::FixedArray;
}

} // namespace

bool NetValueOps::SettleLeaf(const NetValueNode& node, void* value) noexcept {
    static_assert(MaxLeafBytes >= real_cell::MaxBytes);
    alignas(NetStateAlignment) uint8 cell[MaxLeafBytes] = {};
    alignas(NetStateAlignment) uint8 settled[MaxLeafBytes] = {};
    usize size = 0;
    switch (node.form) {
    case NetValueForm::RangedInteger:
        size = scalar_cell::IntegerBytes(node.kind);
        break;
    case NetValueForm::Enumeration:
        size = scalar_cell::IntegerBytes(node.enumeration->underlying);
        break;
    case NetValueForm::Real:
    case NetValueForm::Vector:
    case NetValueForm::Rotation:
    case NetValueForm::Angles:
        size = real_cell::ValueBytes(node);
        break;
    default:
        return false;
    }

    // 이 형식들은 할당하지 않고 실패하지도 않는다.
    (void)QuantizeNode(node, value, cell);
    (void)Dequantize(node, cell, settled);
    if (platform::MemoryCompare(value, settled, size) == 0) {
        return false;
    }

    platform::MemoryCopy(value, settled, size);
    return true;
}

bool NetValueOps::Settle(const NetValueNode& node, void* value) noexcept {
    if (!node.isRounded) {
        return false;
    }

    if (node.childCount == 0) {
        return SettleLeaf(node, value);
    }

    if (node.form == NetValueForm::Struct) {
        bool changed = false;
        for (uint32 index = 0; index < node.childCount; ++index) {
            const NetValueNode& member = Child(node, index);
            changed = Settle(member, member.address(value)) || changed;
        }

        return changed;
    }

    // Set에는 키뿐이다.
    const uint32 last = node.childCount - 1;
    if (last == 0 && IsMapOrSetForm(node.form)) {
        return false;
    }

    struct Entries {
        NetValueOps& ops;
        const NetValueNode& part;
        bool changed = false;

        static bool Next(void* user, const void*, const void* element) noexcept {
            auto& entries = *static_cast<Entries*>(user);
            // 원소의 자리는 그대로이고 값만 바꾼다. 부른 쪽이 바꿀 수 있는 값을 주었다.
            entries.changed =
                entries.ops.Settle(entries.part, const_cast<void*>(element)) || entries.changed;
            return true;
        }
    } entries{*this, Child(node, last)};

    (void)node.container->visit(value, &entries, &Entries::Next);
    return entries.changed;
}

Result<void> NetValueOps::Copy(const NetValueNode& node, const uint8* from, uint8* cell) noexcept {
    if (!node.hasBlocks) {
        platform::MemoryCopy(cell, from, node.stateSize);
        return Result<void>::Success();
    }

    const auto copyEntries = [&](const uint8* source, uint8* target, usize count) noexcept {
        for (usize index = 0; index < count; ++index) {
            for (uint32 child = 0; child < node.childCount; ++child) {
                const NetValueNode& part = Child(node, child);
                const usize offset = index * node.entrySize + part.stateOffset;
                if (auto copied = Copy(part, source + offset, target + offset); !copied) {
                    return copied;
                }
            }
        }

        return Result<void>::Success();
    };

    if (IsInline(node.form)) {
        if (node.form == NetValueForm::Optional) {
            cell[0] = from[0]; // 값이 있는지다
        }

        return copyEntries(from, cell, node.form == NetValueForm::FixedArray ? node.maxCount : 1);
    }

    if (node.form == NetValueForm::SoftObject) {
        platform::MemoryCopy(cell + offsetof(NetSoftCell, asset),
                             from + offsetof(NetSoftCell, asset), sizeof(AssetId));
    }

    const NetStateBlock* source = LoadBlock(BlockSlot(node, const_cast<uint8*>(from)));
    if (source == nullptr) {
        return Result<void>::Success();
    }

    auto block = AllocateBlock(source->count, source->size);
    if (!block) {
        return Result<void>::Failure(block.Error());
    }

    // 도중에 실패해도 cell에서 돌려줄 수 있게 먼저 잇는다.
    NetStateBlock* const made = block.Value();
    platform::MemoryCopy(BlockSlot(node, cell), &made, sizeof(made));
    if (node.childCount != 0) {
        return copyEntries(source->Data(), made->Data(), source->count);
    }

    platform::MemoryCopy(made->Data(), source->Data(), source->size);
    return Result<void>::Success();
}

Result<void> NetValueOps::Renumber(const NetValueNode& node, uint8* cell) noexcept {
    if (!node.hasObjects) {
        return Result<void>::Success();
    }

    if (node.form == NetValueForm::Object) {
        NetObjectReference reference;
        platform::MemoryCopy(&reference, cell, sizeof(reference));
        if (reference.IsNull()) {
            return Result<void>::Success();
        }

        const auto object = References().ObjectOf(reference, node.type);
        if (!object && object.Error() != ErrorCode::TypeMismatch) {
            return Result<void>::Failure(object.Error());
        }

        const auto now = References().FindObject(object ? object.Value() : ObjectHandle{},
                                                 !node.numberedObjects);
        if (!now) {
            return Result<void>::Failure(now.Error());
        }

        platform::MemoryCopy(cell, &now.Value(), sizeof(reference));
        return Result<void>::Success();
    }

    uint8* entries = cell;
    usize count = node.form == NetValueForm::FixedArray ? node.maxCount : 1;
    if (!IsInline(node.form)) {
        NetStateBlock* const block = LoadBlock(cell);
        entries = block != nullptr ? block->Data() : nullptr;
        count = block != nullptr ? block->count : 0;
    }

    for (usize index = 0; index < count; ++index) {
        for (uint32 child = 0; child < node.childCount; ++child) {
            const NetValueNode& part = Child(node, child);
            if (auto done = Renumber(part, entries + index * node.entrySize + part.stateOffset);
                !done) {
                return done;
            }
        }
    }

    // 객체는 키가 될 수 없으므로 원소의 차례는 그대로다.
    return Result<void>::Success();
}

} // namespace rocks::net

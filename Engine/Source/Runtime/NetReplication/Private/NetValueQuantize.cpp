#include "NetExactReals.h"
#include "NetRealCell.h"
#include "NetScalarCell.h"
#include "NetTextCell.h"
#include "NetValueOps.h"

#include <NetBase/NetMemory.h>
#include <NetReplication/NetReplicationStats.h>
#include <Object/SoftObjectRef.h>
#include <Platform/Fatal.h>

namespace rocks::net {

using scalar_cell::Load;
using scalar_cell::Store;

namespace {

Span<const uint8> AsBytes(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

StringView AsText(const NetStateBlock* block) noexcept {
    return block != nullptr ? StringView(reinterpret_cast<const char*>(block->Data()), block->size)
                            : StringView();
}

uint64 QuantizeRange(const NetValueNode& node, uint64 value, bool& clamped) noexcept {
    const uint64 offset = value - node.minimum;
    const bool below = scalar_cell::IsSignedInteger(node.kind)
                           ? static_cast<int64>(value) < static_cast<int64>(node.minimum)
                           : value < node.minimum;
    if (below) {
        clamped = true;
        return 0;
    }

    if (offset > node.span) {
        clamped = true;
        return node.span;
    }

    return offset;
}

// 순서와 무관한 비교에도 쓰는 부호 없는 비교다.
int CompareUnsigned(uint64 left, uint64 right) noexcept {
    return left < right ? -1 : (right < left ? 1 : 0);
}

int CompareGuids(const Guid& left, const Guid& right) noexcept {
    const int high = CompareUnsigned(left.high, right.high);
    return high != 0 ? high : CompareUnsigned(left.low, right.low);
}

} // namespace

NetReferenceCodec& NetValueOps::References() const noexcept {
    if (context_.references == nullptr) {
        platform::Fatal("NetSchema: this schema has references and needs a NetReferenceCodec");
    }

    return *context_.references;
}

RuntimeReferenceOwner& NetValueOps::Owner() noexcept {
    if (owner_.registry == nullptr) {
        platform::Fatal("NetSchema: writing a strong reference needs the object that owns it");
    }

    return owner_;
}

void NetValueOps::NoteAsset(AssetId asset) noexcept {
    if (context_.references != nullptr) {
        context_.references->NoteAsset(asset);
    }
}

Result<NetStateBlock*> NetValueOps::AllocateBlock(uint32 count, usize size) noexcept {
    ROCKS_ASSERT(size <= NumericLimits<uint32>::Max());
    auto memory = allocator_.Allocate(sizeof(NetStateBlock) + size, alignof(NetStateBlock));
    if (!memory) {
        return Result<NetStateBlock*>::Failure(memory.Error());
    }

    auto* block = ::new (memory.Value()) NetStateBlock{count, static_cast<uint32>(size)};
    platform::MemoryZero(block->Data(), size);
    if (context_.blockBytes != nullptr) {
        *context_.blockBytes += sizeof(NetStateBlock) + size;
    }

    return Result<NetStateBlock*>::Success(block);
}

void NetValueOps::FreeBlock(NetStateBlock* block) noexcept {
    if (!allocator_.Deallocate(block)) {
        platform::Fatal("NetSchema: a state block does not belong to its allocator");
    }
}

Result<void> NetValueOps::NoteTarget(const NetReferenceTarget& target) noexcept {
    return context_.targets != nullptr ? context_.targets->TryPushBack(target)
                                       : Result<void>::Success();
}

Result<void> NetValueOps::StoreBytes(Span<const uint8> bytes, uint8* cell) noexcept {
    if (bytes.IsEmpty()) {
        return Result<void>::Success();
    }

    auto block = AllocateBlock(static_cast<uint32>(bytes.Size()), bytes.Size());
    if (!block) {
        return Result<void>::Failure(block.Error());
    }

    platform::MemoryCopy(block.Value()->Data(), bytes.Data(), bytes.Size());
    Store(cell, block.Value());
    return Result<void>::Success();
}

void NetValueOps::Initialize(const NetValueNode& node, uint8* cell) noexcept {
    switch (node.form) {
    case NetValueForm::RangedInteger: {
        bool clamped = false;
        scalar_cell::StoreUnsigned(node.stateSize, cell, QuantizeRange(node, 0, clamped));
        return;
    }
    case NetValueForm::Enumeration: {
        const int64 value = IsDeclaredEnumValue(*node.enumeration, 0)
                                ? 0
                                : EnumReplacementValue(*node.enumeration, 0);
        scalar_cell::StoreUnsigned(node.stateSize, cell, static_cast<uint64>(value) - node.minimum);
        return;
    }
    case NetValueForm::Real:
    case NetValueForm::Vector:
    case NetValueForm::Rotation:
    case NetValueForm::Angles:
        real_cell::Initialize(node, cell);
        return;
    case NetValueForm::Struct:
        for (uint32 index = 0; index < node.childCount; ++index) {
            Initialize(Child(node, index), cell + Child(node, index).stateOffset);
        }

        return;
    case NetValueForm::FixedArray:
        for (usize index = 0; index < node.maxCount; ++index) {
            Initialize(Child(node, 0), cell + index * node.entrySize);
        }

        return;
    default:
        return;
    }
}

Result<void> NetValueOps::Quantize(const NetValueNode& node, const void* value,
                                   uint8* cell) noexcept {
    auto done = Result<void>::Success();
    WithExactReals([&]() noexcept { done = QuantizeNode(node, value, cell); });
    return done;
}

Result<void> NetValueOps::QuantizeObject(const NetValueNode& node, ObjectHandle object,
                                         uint8* cell) noexcept {
    NetObjectReference reference;
    if (readsOnly_) {
        reference = known_ != nullptr ? known_->FindNoted(object) : NetObjectReference{};
        const Array<NetReferenceTarget>* const targets = context_.targets;
        if (reference.IsNull() || targets == nullptr || targets->Size() == targets->Capacity()) {
            return LeaveForTables();
        }
    } else {
        const auto found = References().FindObject(object, !node.numberedObjects);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        reference = found.Value();
    }

    Store(cell, reference);
    return NoteTarget(NetReferenceTarget{.key = NetReferenceTarget::KeyOf(object),
                                         .missing = reference.IsNull()});
}

Result<void> NetValueOps::QuantizeNode(const NetValueNode& node, const void* value,
                                       uint8* cell) noexcept {
    switch (node.form) {
    case NetValueForm::None:
        break;
    case NetValueForm::Bool:
        Store<uint8>(cell, Load<bool>(value) ? 1 : 0);
        break;
    case NetValueForm::Integer:
        scalar_cell::StoreUnsigned(node.stateSize, cell,
                                   scalar_cell::LoadInteger(node.kind, value));
        break;
    case NetValueForm::RangedInteger:
        scalar_cell::StoreUnsigned(
            node.stateSize, cell,
            QuantizeRange(node, scalar_cell::LoadInteger(node.kind, value), clamped_));
        break;
    case NetValueForm::Enumeration: {
        int64 stored =
            static_cast<int64>(scalar_cell::LoadInteger(node.enumeration->underlying, value));
        if (!IsDeclaredEnumValue(*node.enumeration, stored)) {
            clamped_ = true;
            stored = EnumReplacementValue(*node.enumeration, stored);
        }

        scalar_cell::StoreUnsigned(node.stateSize, cell,
                                   static_cast<uint64>(stored) - node.minimum);
        break;
    }
    case NetValueForm::Real:
    case NetValueForm::Vector:
    case NetValueForm::Rotation:
    case NetValueForm::Angles:
        real_cell::Quantize(node, value, cell, clamped_);
        break;
    case NetValueForm::Guid:
        platform::MemoryCopy(cell, value, sizeof(Guid));
        break;
    case NetValueForm::Asset:
        if (const auto asset = Load<AssetId>(value); !asset.IsNull()) {
            if (!readsOnly_) {
                NoteAsset(asset);
            } else if (known_ == nullptr || !known_->IsNotedAsset(asset)) {
                return LeaveForTables();
            }
        }

        platform::MemoryCopy(cell, value, sizeof(Guid));
        break;
    case NetValueForm::Class:
        if (const auto type = Load<TypeId>(value); type != TypeId{}) {
            if (readsOnly_ && (known_ == nullptr || !known_->IsNotedClass(type))) {
                return LeaveForTables();
            }

            if (!readsOnly_ && context_.references != nullptr) {
                context_.references->NoteClass(type);
            }
        }

        platform::MemoryCopy(cell, value, sizeof(Guid));
        break;
    case NetValueForm::Name: {
        const auto name = Load<rocks::Name>(value);
        if (!name.IsNone() && readsOnly_) {
            if (known_ == nullptr || !known_->IsNotedName(name)) {
                return LeaveForTables();
            }
        } else if (!name.IsNone()) {
            if (auto valid = References().CheckName(name); !valid) {
                return valid;
            }
        }

        scalar_cell::StoreName(name, cell);
        break;
    }
    case NetValueForm::Object: {
        const auto object = Load<ObjectHandle>(value);
        return object.IsNull() ? Result<void>::Success() : QuantizeObject(node, object, cell);
    }
    case NetValueForm::String: {
        const String& text = *static_cast<const String*>(value);
        if (text.ByteCount() > node.maxCount) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        return StoreBytes(AsBytes(text.View()), cell);
    }
    case NetValueForm::Text:
        return QuantizeText(node, value, cell);
    case NetValueForm::SoftObject: {
        const auto& soft = *static_cast<const SoftObjectRef<>*>(value);
        if (soft.asset.IsNull()) {
            break; // 에셋이 없으면 경로도 뜻이 없다. 받는 쪽 상태와 같게 비워 둔다
        }

        if (soft.objectPath.ByteCount() > NetMaxSoftPathBytes) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        Store(cell + offsetof(NetSoftCell, asset), soft.asset);
        NoteAsset(soft.asset);
        return StoreBytes(AsBytes(soft.objectPath.View()), cell + offsetof(NetSoftCell, path));
    }
    case NetValueForm::Struct:
        for (uint32 index = 0; index < node.childCount; ++index) {
            const NetValueNode& member = Child(node, index);
            // 읽기만 한다. 주소 함수는 쓰기와 나눠 쓰는 하나뿐이다.
            if (auto done = QuantizeNode(member, member.address(const_cast<void*>(value)),
                                         cell + member.stateOffset);
                !done) {
                return done;
            }
        }

        break;
    case NetValueForm::List:
    case NetValueForm::Set:
    case NetValueForm::Map:
    case NetValueForm::Optional:
    case NetValueForm::FixedArray:
    case NetValueForm::KeyedMap:
    case NetValueForm::KeyedSet:
        return QuantizeEntries(node, value, cell);
    }

    return Result<void>::Success();
}

Result<void> NetValueOps::QuantizeText(const NetValueNode& node, const void* value,
                                       uint8* cell) noexcept {
    Array<uint8> bytes(allocator_);
    if (auto encoded =
            text_cell::Encode(*static_cast<const rocks::Text*>(value), node.maxCount, bytes);
        !encoded) {
        return encoded;
    }

    return StoreBytes(bytes.View(), cell);
}

// 컨테이너 순회 하나다. 원소를 entries의 다음 칸에 양자화한다.
struct NetValueOps::EntryVisit {
    NetValueOps& ops;
    const NetValueNode& node;
    uint8* entries;
    usize index = 0;
    ErrorCode error = ErrorCode::None;

    static bool Next(void* user, const void* key, const void* value) noexcept {
        auto& visit = *static_cast<EntryVisit*>(user);
        uint8* entry = visit.entries + visit.index * visit.node.entrySize;
        ++visit.index;
        const void* const parts[] = {key, value};
        const uint32 first = visit.node.childCount == 1 ? 1 : 0;
        for (uint32 child = 0; child < visit.node.childCount; ++child) {
            const NetValueNode& part = visit.ops.Child(visit.node, child);
            if (auto done =
                    visit.ops.QuantizeNode(part, parts[first + child], entry + part.stateOffset);
                !done) {
                visit.error = done.Error();
                return false;
            }
        }

        return true;
    }
};

Result<void> NetValueOps::QuantizeEntries(const NetValueNode& node, const void* value,
                                          uint8* cell) noexcept {
    const usize count = node.container->count(value);
    uint8* entries = cell;
    if (node.form == NetValueForm::Optional) {
        Store<uint8>(cell, count != 0 ? 1 : 0);
    } else if (node.form == NetValueForm::FixedArray) {
        ROCKS_ASSERT(count == node.maxCount);
    } else {
        if (count > node.maxCount) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        if (count == 0) {
            return Result<void>::Success();
        }

        auto block = AllocateBlock(static_cast<uint32>(count), count * node.entrySize);
        if (!block) {
            return Result<void>::Failure(block.Error());
        }

        Store(cell, block.Value());
        entries = block.Value()->Data();
    }

    EntryVisit visit{*this, node, entries};
    if (!node.container->visit(value, &visit, &EntryVisit::Next)) {
        return Result<void>::Failure(visit.error);
    }

    const bool sorted =
        node.form == NetValueForm::Set || node.form == NetValueForm::Map || IsKeyedForm(node.form);
    return sorted ? SortEntries(node, cell) : Result<void>::Success();
}

Result<void> NetValueOps::SortEntries(const NetValueNode& node, uint8* cell) noexcept {
    auto* block = Load<NetStateBlock*>(cell);
    const NetValueNode& key = Child(node, 0);
    const uint32 stride = node.entrySize;
    const auto keyAt = [&](uint32 index) noexcept {
        return block->Data() + usize{index} * stride + key.stateOffset;
    };

    bool sorted = true;
    for (uint32 index = 1; sorted && index < block->count; ++index) {
        sorted = CompareKeys(key, keyAt(index - 1), keyAt(index)) < 0;
    }

    if (sorted) {
        return Result<void>::Success();
    }

    Array<uint32> order(allocator_);
    if (auto sized = order.TryResize(block->count); !sized) {
        return sized;
    }

    for (uint32 index = 0; index < block->count; ++index) {
        order[index] = index;
    }

    // 이름의 글자는 이름 표에서 하나씩 한 번만 얻는다.
    Array<NameLease> texts(allocator_);
    if (key.form == NetValueForm::Name) {
        if (auto sized = texts.TryResize(block->count); !sized) {
            return sized;
        }

        for (uint32 index = 0; index < block->count; ++index) {
            texts[index] = References().TextOf(Load<rocks::Name>(keyAt(index)));
        }
    }

    const auto compare = [&](uint32 left, uint32 right) noexcept {
        return key.form == NetValueForm::Name
                   ? CompareIgnoringAsciiCase(texts[left].View(), texts[right].View())
                   : CompareKeys(key, keyAt(left), keyAt(right));
    };
    order.Sort([&](uint32 left, uint32 right) noexcept {
        const int compared = compare(left, right);
        return compared != 0 ? compared < 0 : left < right;
    });

    auto replacement = AllocateBlock(block->count, block->size);
    if (!replacement) {
        return Result<void>::Failure(replacement.Error());
    }

    // 범위로 잘린 키는 서로 같아질 수 있다. 앞의 것만 남긴다.
    NetStateBlock* target = replacement.Value();
    uint32 kept = 0;
    for (uint32 index = 0; index < block->count; ++index) {
        uint8* entry = block->Data() + usize{order[index]} * stride;
        if (index != 0 && compare(order[index - 1], order[index]) == 0) {
            clamped_ = true;
            order[index] = order[index - 1];
            for (uint32 child = 0; child < node.childCount; ++child) {
                Release(Child(node, child), entry + Child(node, child).stateOffset);
            }

            continue;
        }

        platform::MemoryCopy(target->Data() + usize{kept} * stride, entry, stride);
        order[kept] = order[index];
        ++kept;
    }

    target->count = kept;
    target->size = kept * stride;
    Store(cell, target);
    FreeBlock(block);
    if (orderedNode_ == &node) {
        (void)order.TryResize(kept); // 줄이기는 실패하지 않는다
        *order_ = Move(order);
    }

    return Result<void>::Success();
}

int NetValueOps::CompareKeys(const NetValueNode& key, const uint8* left,
                             const uint8* right) const noexcept {
    switch (key.form) {
    case NetValueForm::Integer:
        if (scalar_cell::IsSignedInteger(key.kind)) {
            const auto a = static_cast<int64>(scalar_cell::LoadInteger(key.kind, left));
            const auto b = static_cast<int64>(scalar_cell::LoadInteger(key.kind, right));
            return a < b ? -1 : (b < a ? 1 : 0);
        }

        [[fallthrough]];
    case NetValueForm::Bool:
    case NetValueForm::RangedInteger:
    case NetValueForm::Enumeration:
        return CompareUnsigned(scalar_cell::LoadUnsigned(key.stateSize, left),
                               scalar_cell::LoadUnsigned(key.stateSize, right));
    case NetValueForm::Guid:
    case NetValueForm::Asset:
    case NetValueForm::Class:
        return CompareGuids(Load<Guid>(left), Load<Guid>(right));
    case NetValueForm::Name: {
        // 양쪽 프로세스에서 같아야 하므로 글자로 정한다. 표기가 다른 같은 이름이 있을 수 있어
        // 대소문자를 접는다. Name의 같음과 같다.
        const auto a = Load<rocks::Name>(left);
        const auto b = Load<rocks::Name>(right);
        return a == b ? 0
                      : CompareIgnoringAsciiCase(References().TextOf(a).View(),
                                                 References().TextOf(b).View());
    }
    case NetValueForm::String:
        return StringView::CompareBytes(AsText(Load<NetStateBlock*>(left)),
                                        AsText(Load<NetStateBlock*>(right)));
    case NetValueForm::SoftObject: {
        const auto a = Load<NetSoftCell>(left);
        const auto b = Load<NetSoftCell>(right);
        const int asset = CompareGuids(a.asset.value, b.asset.value);
        return asset != 0 ? asset : StringView::CompareBytes(AsText(a.path), AsText(b.path));
    }
    default:
        break;
    }

    platform::Fatal("NetSchema: this value cannot be a key"); // 만들 때 막는다
}

Result<void> NetValueOps::Dequantize(const NetValueNode& node, const uint8* cell,
                                     void* value) noexcept {
    switch (node.form) {
    case NetValueForm::None:
        break;
    case NetValueForm::Bool:
        Store<bool>(value, Load<uint8>(cell) != 0);
        break;
    case NetValueForm::Integer:
        platform::MemoryCopy(value, cell, node.stateSize);
        break;
    case NetValueForm::RangedInteger:
        scalar_cell::StoreUnsigned(scalar_cell::IntegerBytes(node.kind), value,
                                   node.minimum + scalar_cell::LoadUnsigned(node.stateSize, cell));
        break;
    case NetValueForm::Enumeration:
        scalar_cell::StoreUnsigned(scalar_cell::IntegerBytes(node.enumeration->underlying), value,
                                   node.minimum + scalar_cell::LoadUnsigned(node.stateSize, cell));
        break;
    case NetValueForm::Real:
    case NetValueForm::Vector:
    case NetValueForm::Rotation:
    case NetValueForm::Angles:
        real_cell::Dequantize(node, cell, value);
        break;
    case NetValueForm::Guid:
    case NetValueForm::Asset:
        platform::MemoryCopy(value, cell, sizeof(Guid));
        break;
    case NetValueForm::Class: {
        auto type = Load<TypeId>(cell);
        if (type != TypeId{}) {
            if (auto valid = References().CheckClass(type, node.type); !valid) {
                if (valid.Error() != ErrorCode::TypeMismatch) {
                    return valid;
                }

                type = TypeId{};
                CountRejected();
            }
        }

        Store(value, type);
        break;
    }
    case NetValueForm::Name:
        Store(value, Load<rocks::Name>(cell));
        break;
    case NetValueForm::Object:
        return DequantizeObject(node, cell, value);
    case NetValueForm::String:
        return static_cast<String*>(value)->TryAssign(AsText(Load<NetStateBlock*>(cell)));
    case NetValueForm::Text: {
        const auto* block = Load<NetStateBlock*>(cell);
        auto text = text_cell::Decode(block != nullptr ? block->Bytes() : Span<const uint8>());
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        *static_cast<rocks::Text*>(value) = Move(text.Value());
        break;
    }
    case NetValueForm::SoftObject: {
        const auto soft = Load<NetSoftCell>(cell);
        return static_cast<SoftObjectRef<>*>(value)->TryAssign(soft.asset, AsText(soft.path));
    }
    case NetValueForm::Struct:
        for (uint32 index = 0; index < node.childCount; ++index) {
            const NetValueNode& member = Child(node, index);
            if (auto done = Dequantize(member, cell + member.stateOffset, member.address(value));
                !done) {
                return done;
            }
        }

        break;
    case NetValueForm::List:
    case NetValueForm::Set:
    case NetValueForm::Map:
    case NetValueForm::KeyedMap:
    case NetValueForm::KeyedSet: {
        const auto* block = Load<NetStateBlock*>(cell);
        return DequantizeEntries(node, block != nullptr ? block->Data() : nullptr,
                                 block != nullptr ? block->count : 0, value);
    }
    case NetValueForm::Optional:
        return DequantizeEntries(node, cell, Load<uint8>(cell), value);
    case NetValueForm::FixedArray:
        return DequantizeEntries(node, cell, node.maxCount, value);
    }

    return Result<void>::Success();
}

void NetValueOps::CountRejected() noexcept {
    if (context_.stats != nullptr) {
        context_.stats->Add(StatReplApplyRejected);
    }
}

Result<void> NetValueOps::DequantizeObject(const NetValueNode& node, const uint8* cell,
                                           void* value) noexcept {
    const auto reference = Load<NetObjectReference>(cell);
    ObjectHandle object;
    if (!reference.IsNull()) {
        // 타입이 맞지 않으면 대상이 없는 것으로 친다. 컨테이너의 다른 원소까지 버리지 않는다.
        auto found = References().ObjectOf(reference, node.type);
        if (found) {
            object = found.Value();
        } else if (found.Error() == ErrorCode::TypeMismatch) {
            CountRejected();
        } else {
            return Result<void>::Failure(found.Error());
        }
    }

    if (node.assignReference == nullptr) {
        Store(value, object);
    } else if (auto set = node.assignReference(Owner(), value, object); !set) {
        return set;
    }

    return reference.IsNull()
               ? Result<void>::Success()
               : NoteTarget(NetReferenceTarget{.key = NetReferenceTarget::KeyOf(reference),
                                               .missing = object.IsNull(),
                                               .placed = reference.IsPlaced()});
}

Result<void> NetValueOps::FindRejectedKeys(const NetValueNode& node, const uint8* entries,
                                           usize count, Array<uint32>& rejected) noexcept {
    const NetValueNode& key = Child(node, 0);
    if (key.form != NetValueForm::Class) {
        return Result<void>::Success();
    }

    for (usize index = 0; index < count; ++index) {
        const auto type = Load<TypeId>(entries + index * node.entrySize + key.stateOffset);
        auto valid =
            type == TypeId{} ? Result<void>::Success() : References().CheckClass(type, key.type);
        if (valid) {
            continue;
        }

        if (valid.Error() != ErrorCode::TypeMismatch) {
            return valid;
        }

        if (auto pushed = rejected.TryPushBack(static_cast<uint32>(index)); !pushed) {
            return pushed;
        }

        CountRejected();
    }

    return Result<void>::Success();
}

Result<void> NetValueOps::DequantizeEntries(const NetValueNode& node, const uint8* entries,
                                            usize count, void* value) noexcept {
    // 값과 달리 키는 null로 바꿀 수 없다. 둘이면 키가 겹쳐 필드 전체를 잃고, 하나여도 없던 키가
    // 생긴다. 그 원소만 뺀다.
    Array<uint32> rejected(NetAllocator());
    if (IsMapOrSetForm(node.form)) {
        if (auto found = FindRejectedKeys(node, entries, count, rejected); !found) {
            return found;
        }
    }

    struct Fill {
        NetValueOps& ops;
        const NetValueNode& node;
        const uint8* entries;
        Span<const uint32> rejected;
        usize skipped = 0;
    } fill{*this, node, entries, rejected.View()};

    const RuntimeContainerOps::FillFunction fillEntry = [](void* user, usize index, void* key,
                                                           void* element) noexcept -> Result<void> {
        auto& source = *static_cast<Fill*>(user);
        // 앞의 원소부터 차례로 불린다.
        while (source.skipped < source.rejected.Size() &&
               source.rejected[source.skipped] == index + source.skipped) {
            ++source.skipped;
        }

        const uint8* entry = source.entries + (index + source.skipped) * source.node.entrySize;
        void* const parts[] = {key, element};
        const uint32 first = source.node.childCount == 1 ? 1 : 0;
        for (uint32 child = 0; child < source.node.childCount; ++child) {
            const NetValueNode& part = source.ops.Child(source.node, child);
            if (auto done =
                    source.ops.Dequantize(part, entry + part.stateOffset, parts[first + child]);
                !done) {
                return done;
            }
        }

        return Result<void>::Success();
    };

    const usize kept = count - rejected.Size();
    Allocator& elements =
        context_.valueAllocator != nullptr ? *context_.valueAllocator : NetAllocator();
    return node.container->replaceOwned != nullptr
               ? node.container->replaceOwned(value, Owner(), kept, elements, &fill, fillEntry)
               : node.container->replace(value, kept, elements, &fill, fillEntry);
}

bool NetValueOps::IsSameEntry(const NetValueNode& node, const uint8* left,
                              const uint8* right) const noexcept {
    for (uint32 child = 0; child < node.childCount; ++child) {
        const NetValueNode& part = Child(node, child);
        if (!IsSame(part, left + part.stateOffset, right + part.stateOffset)) {
            return false;
        }
    }

    return true;
}

bool NetValueOps::IsSame(const NetValueNode& node, const uint8* left,
                         const uint8* right) const noexcept {
    if (!node.hasBlocks) {
        return platform::MemoryCompare(left, right, node.stateSize) == 0;
    }

    const auto sameEntries = [&](const uint8* a, const uint8* b, usize count) noexcept {
        for (usize index = 0; index < count; ++index) {
            const usize offset = index * node.entrySize;
            if (!IsSameEntry(node, a + offset, b + offset)) {
                return false;
            }
        }

        return true;
    };

    const auto sameBytes = [](const NetStateBlock* a, const NetStateBlock* b) noexcept {
        if (a == nullptr || b == nullptr) {
            return a == b;
        }

        return a->size == b->size && platform::MemoryCompare(a->Data(), b->Data(), a->size) == 0;
    };

    switch (node.form) {
    case NetValueForm::Struct:
        return sameEntries(left, right, 1);
    case NetValueForm::Optional:
        // 값이 없는 쪽의 원소 칸은 0이다.
        return Load<uint8>(left) == Load<uint8>(right) && sameEntries(left, right, 1);
    case NetValueForm::FixedArray:
        return sameEntries(left, right, node.maxCount);
    case NetValueForm::SoftObject: {
        const auto a = Load<NetSoftCell>(left);
        const auto b = Load<NetSoftCell>(right);
        return a.asset == b.asset && sameBytes(a.path, b.path);
    }
    case NetValueForm::List:
    case NetValueForm::Set:
    case NetValueForm::Map:
    case NetValueForm::KeyedMap: // 이력은 값이 아니다
    case NetValueForm::KeyedSet: {
        const auto* a = Load<NetStateBlock*>(left);
        const auto* b = Load<NetStateBlock*>(right);
        if (a == nullptr || b == nullptr) {
            return a == b;
        }

        return a->count == b->count && sameEntries(a->Data(), b->Data(), a->count);
    }
    default:
        return sameBytes(Load<NetStateBlock*>(left), Load<NetStateBlock*>(right));
    }
}

bool NetValueOps::DropObjects(const NetValueNode& node, uint8* cell) noexcept {
    if (!node.hasObjects) {
        return false;
    }

    if (node.form == NetValueForm::Object) {
        const auto reference = Load<NetObjectReference>(cell);
        if (reference.IsNull() || References().HasObject(reference)) {
            return false;
        }

        Store(cell, NetObjectReference{});
        return true;
    }

    uint8* entries = cell;
    usize count = node.form == NetValueForm::FixedArray ? node.maxCount : 1;
    if (node.form != NetValueForm::Struct && node.form != NetValueForm::Optional &&
        node.form != NetValueForm::FixedArray) {
        auto* block = Load<NetStateBlock*>(cell);
        entries = block != nullptr ? block->Data() : nullptr;
        count = block != nullptr ? block->count : 0;
    }

    bool dropped = false;
    for (usize index = 0; index < count; ++index) {
        for (uint32 child = 0; child < node.childCount; ++child) {
            const NetValueNode& part = Child(node, child);
            dropped =
                DropObjects(part, entries + index * node.entrySize + part.stateOffset) || dropped;
        }
    }

    if (dropped && IsKeyedForm(node.form)) {
        RaiseFloor(cell, context_.revision); // 원소의 순번 대신 전체를 다시 싣는다
    }

    return dropped;
}

void NetValueOps::Release(const NetValueNode& node, uint8* cell) noexcept {
    if (!node.hasBlocks) {
        return;
    }

    const auto releaseEntries = [&](uint8* entries, usize count) noexcept {
        for (usize index = 0; index < count; ++index) {
            for (uint32 child = 0; child < node.childCount; ++child) {
                const NetValueNode& part = Child(node, child);
                Release(part, entries + index * node.entrySize + part.stateOffset);
            }
        }
    };

    switch (node.form) {
    case NetValueForm::Struct:
    case NetValueForm::Optional:
        releaseEntries(cell, 1);
        return;
    case NetValueForm::FixedArray:
        releaseEntries(cell, node.maxCount);
        return;
    case NetValueForm::KeyedMap:
    case NetValueForm::KeyedSet:
        ReleaseHistory(node, cell);
        break;
    default:
        break;
    }

    uint8* slot = node.form == NetValueForm::SoftObject ? cell + offsetof(NetSoftCell, path) : cell;
    auto* block = Load<NetStateBlock*>(slot);
    if (block == nullptr) {
        return;
    }

    // 문자열은 자식이 없다.
    releaseEntries(block->Data(), node.childCount != 0 ? block->count : 0);
    FreeBlock(block);
    Store<NetStateBlock*>(slot, nullptr);
}

} // namespace rocks::net

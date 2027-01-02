#include <NetReplication/NetSchema.h>

#include "NetExactReals.h"
#include "NetReplicationLog.h"
#include "NetSchemaBuilder.h"
#include "NetSchemaHash.h"
#include "NetStateWire.h"
#include "NetValueOps.h"

#include <Core/Error.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetReplicationStats.h>
#include <Platform/Fatal.h>

namespace rocks::net {
namespace {

// 새 값을 만드는 칸이다. 대부분의 필드는 할당 없이 여기에 든다. 이보다 큰 필드는 평범하지 않다.
class ScratchCell {
public:
    ScratchCell(Allocator& allocator, usize size) noexcept : large_(allocator), size_(size) {
    }

    Result<uint8*> TryPrepare() noexcept {
        if (size_ <= sizeof(small_)) {
            return Result<uint8*>::Success(small_);
        }

        // 상태 정렬을 지키도록 word로 받는다.
        if (auto sized = large_.TryResize((size_ + sizeof(uint64) - 1) / sizeof(uint64)); !sized) {
            return Result<uint8*>::Failure(sized.Error());
        }

        return Result<uint8*>::Success(reinterpret_cast<uint8*>(large_.Data()));
    }

private:
    alignas(NetStateAlignment) uint8 small_[NetPlainStateBytes] = {};
    Array<uint64> large_;
    usize size_;
};

Span<const NetValueNode> MembersOf(Span<const NetValueNode> nodes,
                                   const NetValueNode& node) noexcept {
    return nodes.Slice(node.firstChild, node.childCount);
}

} // namespace

NetSchema::NetSchema(Allocator& allocator) noexcept
    : allocator_(&allocator), name_(allocator), fieldNames_(allocator), fields_(allocator),
      nodes_(allocator), groups_(allocator), choices_(allocator), initialState_(allocator),
      counters_(allocator) {
}

Result<UniquePtr<NetSchema>> NetSchema::TryMake(const NetSchemaSource& source,
                                                NetSchemaFailure* failure) noexcept {
    using Made = Result<UniquePtr<NetSchema>>;
    Allocator& allocator = NetAllocator();
    NetSchemaFailure ignored;
    NetSchemaFailure& reported = failure != nullptr ? *failure : ignored;
    reported = NetSchemaFailure{};
    auto schema = UniquePtr<NetSchema>::TryMake(allocator, allocator);
    if (!schema) {
        return schema;
    }

    NetSchema& made = *schema.Value();
    auto built = Result<void>::Success();
    WithExactReals([&]() noexcept { built = NetSchemaBuilder(made, reported).Build(source); });
    if (!built) {
        return Made::Failure(built.Error());
    }

    if (auto sized = made.initialState_.TryResize(made.stateSize_ / sizeof(uint64)); !sized) {
        return Made::Failure(sized.Error());
    }

    const NetValueContext context;
    NetValueOps ops(made.nodes_.View(), allocator, context);
    auto* initial = reinterpret_cast<uint8*>(made.initialState_.Data());
    WithExactReals([&]() noexcept {
        for (const NetSchemaField& field : made.fields_) {
            const NetValueNode& node = made.nodes_[field.node];
            ops.Initialize(node, initial + node.stateOffset);
        }
    });

    WithExactReals([&]() noexcept { made.hash_ = HashNetSchema(made); });
    return schema;
}

uint32 NetSchema::FieldHash(usize field) const noexcept {
    uint32 hash = 0;
    WithExactReals([&]() noexcept { hash = ShortSchemaHash(HashNetSchemaField(*this, field)); });
    return hash;
}

void NetSchema::InitializeState(Span<uint8> state) const noexcept {
    ROCKS_ASSERT(state.Size() >= stateSize_);
    // 처음 상태는 상태 밖 블록이 없다.
    platform::MemoryCopy(state.Data(), initialState_.Data(), stateSize_);
}

void NetSchema::ReleaseState(Span<uint8> state) const noexcept {
    ROCKS_ASSERT(state.Size() >= stateSize_);
    const NetValueContext context;
    NetValueOps ops(nodes_.View(), *allocator_, context);
    for (const NetSchemaField& field : fields_) {
        const NetValueNode& node = nodes_[field.node];
        ops.Release(node, state.Data() + node.stateOffset);
    }

    platform::MemoryZero(state.Data(), stateSize_);
}

bool NetSchema::Adopt(const NetValueNode& node, uint8* cell, uint8* scratch) const noexcept {
    const NetValueContext context;
    NetValueOps ops(nodes_.View(), *allocator_, context);
    if (ops.IsSame(node, cell, scratch)) {
        ops.Release(node, scratch);
        return false;
    }

    ops.Release(node, cell);
    platform::MemoryCopy(cell, scratch, node.stateSize);
    return true;
}

uint64 NetSchema::ChangedUnits(usize field, const uint8* before,
                               const uint8* after) const noexcept {
    if (fields_[field].unitCount == 0) {
        return NetAllUnits;
    }

    const NetValueContext context;
    const NetValueOps ops(nodes_.View(), *allocator_, context);
    uint64 units = 0;
    for (const NetValueNode& member : MembersOf(nodes_.View(), FieldNode(field))) {
        const uint64 unit = uint64{1} << member.unit;
        if ((units & unit) == 0 &&
            !ops.IsSame(member, before + member.stateOffset, after + member.stateOffset)) {
            units |= unit;
        }
    }

    return units;
}

Result<bool> NetSchema::Quantize(usize field, const void* value, Span<uint8> state,
                                 const NetValueContext& context, uint64* units) const noexcept {
    ROCKS_ASSERT(state.Size() >= stateSize_);
    const NetValueNode& node = FieldNode(field);
    ScratchCell scratch(*allocator_, node.stateSize);
    auto cell = scratch.TryPrepare();
    if (!cell) {
        return Result<bool>::Failure(cell.Error());
    }

    NetValueOps ops(nodes_.View(), *allocator_, context);
    if (auto done = ops.Quantize(node, MemberOf(fields_[field], value), cell.Value()); !done) {
        ops.Release(node, cell.Value());
        if (done.Error() != ErrorCode::OutOfMemory) {
            ReportRejected(field, done.Error(), context);
        }

        return Result<bool>::Failure(done.Error());
    }

    if (ops.Clamped()) {
        NoteClamped(field, context);
    }

    uint8* target = state.Data() + node.stateOffset;
    if (units != nullptr) {
        *units = ChangedUnits(field, target, cell.Value());
    }

    return IsKeyedForm(node.form) ? ops.AdoptKeyed(node, target, cell.Value())
                                  : Result<bool>::Success(Adopt(node, target, cell.Value()));
}

bool NetSchema::QuantizePlain(usize field, const void* value, const NetReferenceCodec* known,
                              NetPlainCell& made) const noexcept {
    ROCKS_ASSERT(field < 64 && (plainFields_ >> field & 1) != 0);
    const NetValueNode& node = FieldNode(field);
    platform::MemoryZero(made.bytes, node.stateSize);
    made.targets.Clear();
    made.clamped = false;
    const NetValueContext context{.targets = &made.targets};
    NetValueOps ops(nodes_.View(), *allocator_, context);
    ops.ReadTablesOnly(known);
    if (!ops.Quantize(node, MemberOf(fields_[field], value), made.bytes)) {
        if (!ops.NeedsTables()) {
            platform::Fatal("A network field marked as plain could not be quantized");
        }

        return false;
    }

    made.clamped = ops.Clamped();
    return true;
}

bool NetSchema::AdoptPlain(usize field, const NetPlainCell& made, Span<uint8> state,
                           uint64* units) const noexcept {
    ROCKS_ASSERT(state.Size() >= stateSize_);
    const NetValueNode& node = FieldNode(field);
    uint8* target = state.Data() + node.stateOffset;
    if (platform::MemoryCompare(target, made.bytes, node.stateSize) == 0) {
        return false;
    }

    if (units != nullptr) {
        *units = ChangedUnits(field, target, made.bytes);
    }

    platform::MemoryCopy(target, made.bytes, node.stateSize);
    return true;
}

bool NetSchema::DropObjects(usize field, Span<uint8> state,
                            const NetValueContext& context) const noexcept {
    ROCKS_ASSERT(state.Size() >= stateSize_);
    const NetValueNode& node = FieldNode(field);
    return NetValueOps(nodes_.View(), *allocator_, context)
        .DropObjects(node, state.Data() + node.stateOffset);
}

Result<void> NetSchema::Dequantize(usize field, Span<const uint8> state, void* value,
                                   const NetValueContext& context) const noexcept {
    ROCKS_ASSERT(state.Size() >= stateSize_);
    return DequantizeCell(field, state.Data() + FieldNode(field).stateOffset, value, context);
}

Result<void> NetSchema::DequantizeCell(usize field, const uint8* cell, void* value,
                                       const NetValueContext& context) const noexcept {
    const NetValueNode& node = FieldNode(field);
    const NetSchemaField& target = fields_[field];
    NetValueOps ops(nodes_.View(), *allocator_, context);
    void* const member = target.memberAddress != nullptr ? target.memberAddress(value) : value;
    auto done = Result<void>::Success();
    WithExactReals([&]() noexcept { done = ops.Dequantize(node, cell, member); });
    return done;
}

bool NetSchema::Settle(usize field, void* value, const NetValueContext& context) const noexcept {
    const NetValueNode& node = FieldNode(field);
    const NetSchemaField& target = fields_[field];
    void* const member = target.memberAddress != nullptr ? target.memberAddress(value) : value;
    NetValueOps ops(nodes_.View(), *allocator_, context);
    bool changed = false;
    WithExactReals([&]() noexcept { changed = ops.Settle(node, member); });
    if (ops.Clamped()) {
        NoteClamped(field, context); // 줄인 뒤에는 Quantize가 알 수 없다
    }

    return changed;
}

Result<void> NetSchema::CopyRenumbered(usize field, Span<const uint8> from, Span<uint8> state,
                                       const NetValueContext& context) const noexcept {
    ROCKS_ASSERT(from.Size() >= stateSize_ && state.Size() >= stateSize_);
    const NetValueNode& node = FieldNode(field);
    ScratchCell scratch(*allocator_, node.stateSize);
    auto cell = scratch.TryPrepare();
    if (!cell) {
        return Result<void>::Failure(cell.Error());
    }

    NetValueOps ops(nodes_.View(), *allocator_, context);
    auto made = ops.Copy(node, from.Data() + node.stateOffset, cell.Value());
    made = made ? ops.Renumber(node, cell.Value()) : Move(made);
    if (!made) {
        ops.Release(node, cell.Value());
        return made;
    }

    uint8* const target = state.Data() + node.stateOffset;
    ops.Release(node, target);
    platform::MemoryCopy(target, cell.Value(), node.stateSize);
    return made;
}

void NetSchema::Write(usize field, Span<const uint8> state, NetBitWriter& writer,
                      NetAudience audience, const NetValueContext& context) const noexcept {
    ROCKS_ASSERT(state.Size() >= stateSize_);
    const NetValueNode& node = FieldNode(field);
    NetValueOps ops(nodes_.View(), *allocator_, context);
    WithExactReals(
        [&]() noexcept { ops.Write(node, state.Data() + node.stateOffset, writer, audience); });
}

void NetSchema::WriteSince(usize field, Span<const uint8> state, uint32 since, NetBitWriter& writer,
                           NetAudience audience, const NetValueContext& context) const noexcept {
    ROCKS_ASSERT(state.Size() >= stateSize_);
    const NetValueNode& node = FieldNode(field);
    const uint8* cell = state.Data() + node.stateOffset;
    NetValueOps ops(nodes_.View(), *allocator_, context);
    WithExactReals([&]() noexcept {
        if (IsKeyedForm(node.form)) {
            ops.WriteKeyed(node, cell, since, writer, audience);
        } else {
            ops.Write(node, cell, writer, audience);
        }
    });
}

void NetSchema::WriteUpdate(usize field, Span<const uint8> state, uint64 units, uint32 since,
                            NetBitWriter& writer, NetAudience audience,
                            const NetValueContext& context) const noexcept {
    const NetSchemaField& schemaField = fields_[field];
    if (schemaField.unitCount == 0) {
        WriteSince(field, state, since, writer, audience, context);
        return;
    }

    ROCKS_ASSERT(state.Size() >= stateSize_);
    ROCKS_ASSERT(units != 0 && (units & ~schemaField.Units()) == 0);
    WriteFieldMask(writer, NetFieldMask{.words = {units}}, schemaField.unitCount);
    const NetValueNode& node = FieldNode(field);
    const uint8* cell = state.Data() + node.stateOffset;
    NetValueOps ops(nodes_.View(), *allocator_, context);
    WithExactReals([&]() noexcept {
        for (const NetValueNode& member : MembersOf(nodes_.View(), node)) {
            if ((units >> member.unit & 1) != 0) {
                ops.Write(member, cell + member.stateOffset, writer, audience);
            }
        }
    });
}

void NetSchema::ResendWhole(usize field, Span<uint8> state, uint32 revision) const noexcept {
    ROCKS_ASSERT(state.Size() >= stateSize_);
    const NetValueNode& node = FieldNode(field);
    if (IsKeyedForm(node.form)) {
        NetValueOps::RaiseFloor(state.Data() + node.stateOffset, revision);
    }
}

Result<bool> NetSchema::Read(usize field, NetBitReader& reader, Span<uint8> state,
                             NetAudience audience, const NetValueContext& context) const noexcept {
    ROCKS_ASSERT(state.Size() >= stateSize_);
    const NetValueNode& node = FieldNode(field);
    NetValueOps ops(nodes_.View(), *allocator_, context);
    if (IsKeyedForm(node.form)) {
        auto changed = Result<bool>::Success(false);
        WithExactReals([&]() noexcept {
            changed = ops.ReadKeyed(node, reader, state.Data() + node.stateOffset, audience);
        });
        if (changed && reader.HasFailed()) {
            return Result<bool>::Failure(ErrorCode::CorruptData);
        }

        if (!changed) {
            reader.MarkFailed();
        }

        return changed;
    }

    ScratchCell scratch(*allocator_, node.stateSize);
    auto cell = scratch.TryPrepare();
    if (!cell) {
        reader.MarkFailed();
        return Result<bool>::Failure(cell.Error());
    }

    auto done = Result<void>::Success();
    WithExactReals([&]() noexcept { done = ops.Read(node, reader, cell.Value(), audience); });
    if (!done || reader.HasFailed()) {
        ops.Release(node, cell.Value());
        reader.MarkFailed(); // 할당 실패도 값 중간에 멈춘 것이라 이어 읽을 수 없다
        return Result<bool>::Failure(done ? ErrorCode::CorruptData : done.Error());
    }

    return Result<bool>::Success(Adopt(node, state.Data() + node.stateOffset, cell.Value()));
}

Result<bool> NetSchema::ReadUpdate(usize field, NetBitReader& reader, Span<uint8> state,
                                   NetAudience audience, const NetValueContext& context,
                                   bool isFirst) const noexcept {
    const NetSchemaField& schemaField = fields_[field];
    if (schemaField.unitCount == 0) {
        return Read(field, reader, state, audience, context);
    }

    ROCKS_ASSERT(state.Size() >= stateSize_);
    const uint64 units = ReadFieldMask(reader, schemaField.unitCount).words[0];
    // 모르는 값에서 일부만 바꾸면 서버가 한 번도 갖지 않은 값이 된다.
    if (reader.HasFailed() || units == 0 || (isFirst && units != schemaField.Units())) {
        reader.MarkFailed();
        return Result<bool>::Failure(ErrorCode::CorruptData);
    }

    const NetValueNode& node = FieldNode(field);
    ScratchCell scratch(*allocator_, node.stateSize);
    auto cell = scratch.TryPrepare();
    if (!cell) {
        reader.MarkFailed();
        return Result<bool>::Failure(cell.Error());
    }

    NetValueOps ops(nodes_.View(), *allocator_, context);
    const Span<const NetValueNode> members = MembersOf(nodes_.View(), node);
    auto done = Result<void>::Success();
    WithExactReals([&]() noexcept {
        for (const NetValueNode& member : members) {
            if (done && !reader.HasFailed() && (units >> member.unit & 1) != 0) {
                done = ops.Read(member, reader, cell.Value() + member.stateOffset, audience);
            }
        }
    });
    if (!done || reader.HasFailed()) {
        ops.Release(node, cell.Value()); // 읽지 않은 멤버는 0이라 놓을 것이 없다
        reader.MarkFailed();
        return Result<bool>::Failure(done ? ErrorCode::CorruptData : done.Error());
    }

    // 모두 읽은 뒤에 옮긴다. 여기서부터는 실패하지 않는다.
    uint8* target = state.Data() + node.stateOffset;
    bool changed = false;
    for (const NetValueNode& member : members) {
        if ((units >> member.unit & 1) != 0) {
            changed =
                Adopt(member, target + member.stateOffset, cell.Value() + member.stateOffset) ||
                changed;
        }
    }

    return Result<bool>::Success(changed);
}

bool NetSchema::FindBytes(usize field, Span<const uint8> state,
                          Span<const uint8>& bytes) const noexcept {
    ROCKS_ASSERT(state.Size() >= stateSize_);
    const NetValueNode& node = FieldNode(field);
    if (node.form != NetValueForm::List || node.entrySize != 1 ||
        nodes_[node.firstChild].kind != ValueKind::UInt8 || nodes_[node.firstChild].minimum != 0) {
        return false;
    }

    const NetStateBlock* block = nullptr;
    platform::MemoryCopy(&block, state.Data() + node.stateOffset, sizeof(block));
    bytes = block != nullptr ? Span<const uint8>(block->Data(), block->count) : Span<const uint8>();
    return true;
}

bool NetSchema::IsSame(usize field, Span<const uint8> left,
                       Span<const uint8> right) const noexcept {
    ROCKS_ASSERT(left.Size() >= stateSize_ && right.Size() >= stateSize_);
    const NetValueNode& node = FieldNode(field);
    const NetValueContext context;
    const NetValueOps ops(nodes_.View(), *allocator_, context);
    return ops.IsSame(node, left.Data() + node.stateOffset, right.Data() + node.stateOffset);
}

Result<bool> NetSchema::Matches(usize field, const void* value, Span<const uint8> state,
                                const NetValueContext& context) const noexcept {
    ROCKS_ASSERT(state.Size() >= stateSize_);
    const NetValueNode& node = FieldNode(field);
    ScratchCell scratch(*allocator_, node.stateSize);
    auto cell = scratch.TryPrepare();
    if (!cell) {
        return Result<bool>::Failure(cell.Error());
    }

    NetValueOps ops(nodes_.View(), *allocator_, context);
    const auto done = ops.Quantize(node, MemberOf(fields_[field], value), cell.Value());
    const bool same = done && ops.IsSame(node, state.Data() + node.stateOffset, cell.Value());
    ops.Release(node, cell.Value());
    return done ? Result<bool>::Success(same) : Result<bool>::Failure(done.Error());
}

uint64 NetSchema::CountMissed(usize field) const noexcept {
    return platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(
        &counters_[field * CounterCount + 2], 1);
}

uint64 NetSchema::ClampedCount(usize field) const noexcept {
    return platform::AtomicRef<uint64>(counters_[field * CounterCount])
        .Load<platform::MemoryOrder::Relaxed>();
}

uint64 NetSchema::RejectedCount(usize field) const noexcept {
    return platform::AtomicRef<uint64>(counters_[field * CounterCount + 1])
        .Load<platform::MemoryOrder::Relaxed>();
}

void NetSchema::NoteClamped(usize field, const NetValueContext& context) const noexcept {
    const uint64 before = platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(
        &counters_[field * CounterCount], 1);
    if (context.stats != nullptr) {
        context.stats->Add(StatQuantizeClamped);
    }

#if !ROCKS_BUILD_RELEASE
    if (before == 0) {
        Log::Warning(LogNetRepl,
                     "Field {Field} of {Type} is outside its network range and was clamped",
                     fields_[field].name, name_.View());
    }
#else
    (void)before;
#endif
}

void NetSchema::ReportRejected(usize field, ErrorCode error,
                               const NetValueContext& context) const noexcept {
    const uint64 before = platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(
        &counters_[field * CounterCount + 1], 1);
    if (context.stats != nullptr) {
        context.stats->Add(StatQuantizeRejected);
    }

#if !ROCKS_BUILD_RELEASE
    if (before == 0) {
        Log::Warning(LogNetRepl, "Field {Field} of {Type} cannot be replicated: {Error}",
                     fields_[field].name, name_.View(), ErrorCodeName(error));
    }
#else
    (void)before;
    (void)error;
#endif
}

} // namespace rocks::net

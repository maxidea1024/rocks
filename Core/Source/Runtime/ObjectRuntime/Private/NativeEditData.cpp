#include <Object/NativeEditData.h>

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>

// native 편집 데이터 writer와 노드 목록 블록이다(Docs/Design/ChangeNotification.ko.md CN-D30,
// Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.6절 2).
namespace rocks {

Result<void> NativeEditDataWriter::Write(Span<const uint8> bytes) noexcept {
    return out_.TryAppend(bytes);
}

Result<void> NativeEditDataWriter::Reserve(usize additional) noexcept {
    if (additional > NumericLimits<usize>::Max() - out_.Size()) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    return out_.TryReserve(out_.Size() + additional);
}

Result<bool> HasNativeEditData(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle node) noexcept {
    auto lease = registry.AcquireType(access, node);
    if (!lease) {
        return Result<bool>::Failure(lease.Error());
    }

#if ROCKS_WITH_EDITOR_DATA
    return Result<bool>::Success(lease.Value().Ops().editHooks.writeNativeEditData != nullptr);
#else
    return Result<bool>::Success(false);
#endif
}

#if ROCKS_WITH_EDITOR_DATA

namespace {

constexpr LogCategory LogNativeEditData{"Object.NativeEditData"};

// 블록 형식 판이다(40.6절 2 — 메모리·같은 프로세스 전용).
constexpr uint32 NativeEditBlockVersion = 1;
// 블록 머리(판·레코드 수)와 레코드 고정 부분(색인·형 이름 길이·데이터 길이)의 byte 수다.
constexpr usize NativeEditBlockHeaderBytes = 8;
constexpr usize NativeEditFieldBytes = 4;

Result<void> AppendNativeEditUint32(Array<uint8>& out, uint32 value) noexcept {
    const uint8 bytes[NativeEditFieldBytes] = {
        static_cast<uint8>(value), static_cast<uint8>(value >> 8), static_cast<uint8>(value >> 16),
        static_cast<uint8>(value >> 24)};
    return out.TryAppend(Span<const uint8>(bytes, NativeEditFieldBytes));
}

void PatchNativeEditUint32(Array<uint8>& out, usize at, uint32 value) noexcept {
    out[at] = static_cast<uint8>(value);
    out[at + 1] = static_cast<uint8>(value >> 8);
    out[at + 2] = static_cast<uint8>(value >> 16);
    out[at + 3] = static_cast<uint8>(value >> 24);
}

// 블록을 앞에서부터 읽는 cursor다(넘치면 거짓 — 위치는 그대로).
struct NativeEditBlockCursor {
    Span<const uint8> block;
    usize at = 0;

    bool ReadUint32(uint32& value) noexcept {
        if (block.Size() - at < NativeEditFieldBytes) {
            return false;
        }

        value = static_cast<uint32>(block[at]) | (static_cast<uint32>(block[at + 1]) << 8) |
                (static_cast<uint32>(block[at + 2]) << 16) |
                (static_cast<uint32>(block[at + 3]) << 24);
        at += NativeEditFieldBytes;
        return true;
    }

    bool ReadBytes(usize count, Span<const uint8>& bytes) noexcept {
        if (block.Size() - at < count) {
            return false;
        }

        bytes = block.Slice(at, count);
        at += count;
        return true;
    }
};

StringView NativeEditTypeName(const TypeLease& lease) noexcept {
    const Span<const char> name = lease.Schema().name;
    return StringView(name.Data(), name.Size());
}

// 블록 형식 오류를 알린다(CorruptData).
Result<void> NativeEditBlockCorrupt(StringView reason) noexcept {
    Log::Error(LogNativeEditData, "The native edit data block is corrupt: {Reason}", reason);
    return Result<void>::Failure(ErrorCode::CorruptData);
}

} // namespace

Result<void> WriteNodeNativeEditData(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     ObjectHandle node, NativeEditDataPurpose purpose,
                                     Array<uint8>& out) noexcept {
    auto lease = registry.AcquireType(access, node);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const RuntimeTypeOps::EditHookOps& hooks = lease.Value().Ops().editHooks;
    if (hooks.writeNativeEditData == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto borrowed = registry.Resolve<Object>(access, node);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto target = borrowed.Value().Get();
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    const usize start = out.Size();
    Result<void> written = Result<void>::Success();
    {
        NativeEditDataWriter writer(out, purpose);
        ObjectAccessScope scope(access);
        written = hooks.writeNativeEditData(*target.Value(), writer);
    }

    if (!written) {
        Log::Error(LogNativeEditData,
                   "The native edit data of {Type} #{Slot} could not be written ({Error})",
                   NativeEditTypeName(lease.Value()), node.slot, ErrorCodeName(written.Error()));
        // 줄이기는 실패하지 않는다(저장소를 유지한다).
        (void)out.TryResize(start);
        return written;
    }

    return Result<void>::Success();
}

Result<void> ReadNodeNativeEditData(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle node, NativeEditDataPurpose purpose,
                                    Span<const uint8> bytes) noexcept {
    auto lease = registry.AcquireType(access, node);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const StringView typeName = NativeEditTypeName(lease.Value());
    const RuntimeTypeOps::EditHookOps& hooks = lease.Value().Ops().editHooks;
    if (hooks.readNativeEditData == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto borrowed = registry.Resolve<Object>(access, node);
    if (!borrowed) {
        Log::Error(LogNativeEditData,
                   "The native edit data of {Type} #{Slot} has no object to read into ({Error})",
                   typeName, node.slot, ErrorCodeName(borrowed.Error()));
        return Result<void>::Failure(borrowed.Error());
    }

    auto target = borrowed.Value().Get();
    if (!target) {
        Log::Error(LogNativeEditData,
                   "The native edit data of {Type} #{Slot} has no object to read into ({Error})",
                   typeName, node.slot, ErrorCodeName(target.Error()));
        return Result<void>::Failure(target.Error());
    }

    Result<void> read = Result<void>::Success();
    {
        NativeEditDataReader reader(bytes, purpose);
        ObjectAccessScope scope(access);
        read = hooks.readNativeEditData(*target.Value(), reader);
    }

    if (!read) {
        Log::Error(LogNativeEditData,
                   "The native edit data of {Type} #{Slot} could not be read ({Error})", typeName,
                   node.slot, ErrorCodeName(read.Error()));
        return read;
    }

    return Result<void>::Success();
}

Result<void> AppendNativeEditData(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  Span<const ObjectHandle> nodes, Array<uint8>& out,
                                  NativeEditDataPurpose purpose) noexcept {
    const usize start = out.Size();
    // 줄이기는 실패하지 않는다(저장소를 유지한다).
    auto fail = [&out, start](ErrorCode error) noexcept {
        (void)out.TryResize(start);
        return Result<void>::Failure(error);
    };

    uint32 records = 0;
    for (usize index = 0; index < nodes.Size(); ++index) {
        auto lease = registry.AcquireType(access, nodes[index]);
        if (!lease) {
            return fail(lease.Error());
        }

        if (lease.Value().Ops().editHooks.writeNativeEditData == nullptr) {
            continue;
        }

        // 첫 레코드 앞에 블록 머리(판·레코드 수 — 수는 끝에 채운다)를 둔다.
        if (records == 0) {
            if (auto header = AppendNativeEditUint32(out, NativeEditBlockVersion); !header) {
                return fail(header.Error());
            }

            if (auto count = AppendNativeEditUint32(out, 0); !count) {
                return fail(count.Error());
            }
        }

        const StringView typeName = NativeEditTypeName(lease.Value());
        if (index > NumericLimits<uint32>::Max() ||
            typeName.ByteCount() > NumericLimits<uint32>::Max()) {
            Log::Error(LogNativeEditData,
                       "The native edit data of {Type} #{Slot} cannot be recorded: node {Index} or "
                       "its type name ({Bytes} bytes) is larger than a block record holds",
                       typeName, nodes[index].slot, index, typeName.ByteCount());
            return fail(ErrorCode::CapacityExceeded);
        }

        Result<void> fixed = AppendNativeEditUint32(out, static_cast<uint32>(index));
        if (fixed) {
            fixed = AppendNativeEditUint32(out, static_cast<uint32>(typeName.ByteCount()));
        }

        if (fixed) {
            fixed = out.TryAppend(Span<const uint8>(reinterpret_cast<const uint8*>(typeName.Data()),
                                                    typeName.ByteCount()));
        }

        if (fixed) {
            fixed = AppendNativeEditUint32(out, 0);
        }

        if (!fixed) {
            return fail(fixed.Error());
        }

        const usize lengthAt = out.Size() - NativeEditFieldBytes;
        if (auto written = WriteNodeNativeEditData(registry, access, nodes[index], purpose, out);
            !written) {
            return fail(written.Error());
        }

        const usize dataBytes = out.Size() - lengthAt - NativeEditFieldBytes;
        if (dataBytes > NumericLimits<uint32>::Max()) {
            Log::Error(LogNativeEditData,
                       "The native edit data of {Type} #{Slot} is larger than a block record "
                       "holds ({Bytes} bytes)",
                       typeName, nodes[index].slot, dataBytes);
            return fail(ErrorCode::CapacityExceeded);
        }

        PatchNativeEditUint32(out, lengthAt, static_cast<uint32>(dataBytes));
        ++records;
    }

    if (records != 0) {
        PatchNativeEditUint32(out, start + NativeEditFieldBytes, records);
    }

    return Result<void>::Success();
}

Result<void> ApplyNativeEditData(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 Span<const ObjectHandle> nodes, Span<const uint8> block,
                                 NativeEditDataPurpose purpose) noexcept {
    if (block.Size() == 0) {
        return Result<void>::Success();
    }

    NativeEditBlockCursor cursor{block};
    uint32 version = 0;
    uint32 records = 0;
    if (block.Size() < NativeEditBlockHeaderBytes || !cursor.ReadUint32(version) ||
        !cursor.ReadUint32(records)) {
        return NativeEditBlockCorrupt("the header is truncated");
    }

    if (version != NativeEditBlockVersion) {
        Log::Error(LogNativeEditData,
                   "The native edit data block has format version {Version}; this build reads "
                   "version {Expected}",
                   version, NativeEditBlockVersion);
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    ErrorCode firstError = ErrorCode::None;
    auto note = [&firstError](ErrorCode error) noexcept {
        firstError = firstError == ErrorCode::None ? error : firstError;
    };

    // 노드 색인은 늘 올라간다(Append가 노드 순서로 쓴다 — 같은 노드가 두 번이면 손상이다).
    uint32 previousIndex = 0;
    bool readAny = false;
    for (uint32 record = 0; record < records; ++record) {
        uint32 index = 0;
        uint32 nameBytes = 0;
        uint32 dataBytes = 0;
        Span<const uint8> name;
        Span<const uint8> data;
        if (!cursor.ReadUint32(index) || !cursor.ReadUint32(nameBytes) ||
            !cursor.ReadBytes(nameBytes, name) || !cursor.ReadUint32(dataBytes) ||
            !cursor.ReadBytes(dataBytes, data)) {
            // 레코드 경계를 잃으면 뒤 레코드도 읽을 수 없다.
            (void)NativeEditBlockCorrupt("a record is truncated");
            note(ErrorCode::CorruptData);
            return Result<void>::Failure(firstError);
        }

        const StringView recorded(reinterpret_cast<const char*>(name.Data()), name.Size());
        if (readAny && index <= previousIndex) {
            Log::Error(LogNativeEditData,
                       "The native edit data record of {Type} names node {Index} after node "
                       "{Previous}; records must name nodes in increasing order",
                       recorded, index, previousIndex);
            note(ErrorCode::CorruptData);
            continue;
        }

        readAny = true;
        previousIndex = index;
        if (index >= nodes.Size()) {
            Log::Error(LogNativeEditData,
                       "The native edit data record of {Type} names node {Index} of {Count}",
                       recorded, index, nodes.Size());
            note(ErrorCode::CorruptData);
            continue;
        }

        // 복제 쪽이 찾지 못한 노드다(40.8절 2 — 찾는 쪽이 원인을 따로 알린다).
        if (nodes[index].IsNull()) {
            Log::Error(LogNativeEditData,
                       "The native edit data record of {Type} names node {Index}, which was not "
                       "found in the copy",
                       recorded, index);
            note(ErrorCode::NotFound);
            continue;
        }

        auto lease = registry.AcquireType(access, nodes[index]);
        if (!lease) {
            Log::Error(LogNativeEditData,
                       "The native edit data of {Type} #{Slot} has no object to read into "
                       "({Error})",
                       recorded, nodes[index].slot, ErrorCodeName(lease.Error()));
            note(lease.Error());
            continue;
        }

        const StringView current = NativeEditTypeName(lease.Value());
        if (current != recorded || lease.Value().Ops().editHooks.readNativeEditData == nullptr) {
            Log::Error(LogNativeEditData,
                       "The native edit data recorded for {Type} cannot be read by #{Slot} of type "
                       "{Current}",
                       recorded, nodes[index].slot, current);
            note(ErrorCode::CorruptData);
            continue;
        }

        if (auto read = ReadNodeNativeEditData(registry, access, nodes[index], purpose, data);
            !read) {
            note(read.Error());
        }
    }

    if (cursor.at != block.Size()) {
        (void)NativeEditBlockCorrupt("bytes remain after the last record");
        note(ErrorCode::CorruptData);
    }

    return firstError == ErrorCode::None ? Result<void>::Success()
                                         : Result<void>::Failure(firstError);
}

#endif

} // namespace rocks

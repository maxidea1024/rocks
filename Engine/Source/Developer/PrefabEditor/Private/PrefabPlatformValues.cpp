#include "PrefabPlatformValues.h"

#include <AssetRuntime/PerPlatformResolver.h>
#include <Base/NumericLimits.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Platform/Memory.h>
#include <Serialization/MapWire.h>
#include <Serialization/Record.h>

#include "PrefabOverrideOrder.h"
#include "PrefabOverrideRenumber.h"

namespace rocks::prefab_editor_detail {

namespace {

// 저장된 Record 안의 값을 바꾸는 문맥이다.
struct PlatformRecordState {
    Allocator& allocator;
    const NamePool& names;
    Name profile;
};

// path가 플랫폼별 값 필드까지 가면 그 앞부분의 단계 수와 타입이다(아니면 0).
usize PlatformPrefix(const TypeLease& lease, Span<const Guid> path, TypeId& type) noexcept {
    StructView view{};
    for (usize step = 0; step < path.Size(); ++step) {
        const bool isTop = step == 0;
        const usize index = isTop ? lease.FieldIndex(path[step]) : view.FieldIndex(path[step]);
        if (index == TypeLease::NoField) {
            return 0;
        }

        view = isTop ? lease.FieldStruct(index) : view.FieldStruct(index);
        if (view.IsEmpty()) {
            return 0;
        }

        if (IsPerPlatformType(view.Schema().id)) {
            type = view.Schema().id;
            return step + 1;
        }
    }

    return 0;
}

// wire 값 하나를 읽어 넘긴다(플랫폼별 값의 값 종류 셋).
Result<void> SkipPlatformValue(ArchiveReader& reader, uint32 wireType) noexcept {
    ErrorCode error = ErrorCode::None;
    switch (static_cast<WireType>(wireType)) {
    case WireType::Bool: {
        auto read = reader.ReadBool();
        error = read ? ErrorCode::None : read.Error();
        break;
    }
    case WireType::F32: {
        auto read = reader.ReadF32();
        error = read ? ErrorCode::None : read.Error();
        break;
    }
    case WireType::I64: {
        auto read = reader.ReadI64();
        error = read ? ErrorCode::None : read.Error();
        break;
    }
    default:
        error = ErrorCode::CorruptData;
        break;
    }

    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

// 플랫폼별 값 Record 하나의 기본값 자리에 대상 프로파일의 값을 쓴다. 다른 struct는 그대로 둔다.
Result<void> ResolvePlatformRecord(void* user, Guid type, Span<uint8> record) noexcept {
    if (!IsPerPlatformType(type)) {
        return Result<void>::Success();
    }

    const auto& state = *static_cast<const PlatformRecordState*>(user);
    const Span<const uint8> bytes(record.Data(), record.Size());
    auto header = ReadRecordHeader(bytes);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    const uint32 version = header.Value().schemaVersion;
    auto opened = RecordReader::Open(state.allocator, bytes, type, version, version);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    const PerPlatformFields fields = PerPlatformFieldsOf(type);
    auto overridden = opened.Value().Find(fields.perPlatform);
    if (!overridden) {
        return overridden.Error() == ErrorCode::NotFound
                   ? Result<void>::Success()
                   : Result<void>::Failure(overridden.Error());
    }

    // 추가 record와 통째 값은 모든 멤버를 적으므로 기본값이 없으면 손상이다.
    auto fallback = opened.Value().Find(fields.defaultValue);
    if (!fallback) {
        return Result<void>::Failure(
            fallback.Error() == ErrorCode::NotFound ? ErrorCode::CorruptData : fallback.Error());
    }

    const uint32 valueWire = fallback.Value().wireType;
    const usize valueBytes = fallback.Value().payload.Size();
    const Span<const uint8> table = overridden.Value().payload;
    auto map = MapWireReader::OpenField(opened.Value(), overridden.Value(),
                                        static_cast<uint32>(WireType::String), valueWire,
                                        NumericLimits<uint32>::Max());
    if (!map) {
        return Result<void>::Failure(map.Error());
    }

    ArchiveReader& entries = map.Value().Entries();
    for (uint32 index = 0; index < map.Value().Count(); ++index) {
        auto text = entries.ReadStringView();
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        const usize begin = entries.Position();
        if (auto skipped = SkipPlatformValue(entries, valueWire); !skipped) {
            return skipped;
        }

        // 이름 비교는 pool의 규칙이다(대소문자를 가리지 않는다). pool에 없는 이름은 대상일 수 없다.
        auto name = state.names.TryFind(text.Value());
        if (!name && name.Error() != ErrorCode::NotFound) {
            return Result<void>::Failure(name.Error());
        }

        if (!name || !(name.Value() == state.profile)) {
            continue;
        }

        if (entries.Position() - begin != valueBytes) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        uint8* target = record.Data() + (fallback.Value().payload.Data() - bytes.Data());
        platform::MemoryCopy(target, table.Data() + begin, valueBytes);
        return Result<void>::Success();
    }

    return map.Value().Finish();
}

} // namespace

PrefabPlatformValues::PrefabPlatformValues(Allocator& allocator, TypeRegistry& types,
                                           NamePool& names, StringView profileId) noexcept
    : allocator_(allocator), types_(types), names_(names), profileId_(profileId), rows_(allocator),
      reads_(allocator) {
}

bool PrefabPlatformValues::RowLess(const Row& left, const Row& right) noexcept {
    return left.address != right.address ? left.address < right.address
                                         : OverridePathLess(left.path.View(), right.path.View());
}

Result<void> PrefabPlatformValues::Collect(const PrefabOverrideSet& set,
                                           const PrefabArchetype& expanded) noexcept {
    reads_.Clear();
    rows_.Clear();
    if (profileId_.IsEmpty() || (set.values.IsEmpty() && set.keys.IsEmpty())) {
        return Result<void>::Success();
    }

    PrefabNodeTypeTable nodeTypes(allocator_);
    if (auto read = nodeTypes.Read(types_, expanded); !read) {
        return read;
    }

    const auto note = [&](uint32 address, Span<const Guid> path) noexcept -> Result<void> {
        if (address == 0 || address > set.addresses.Size()) {
            return Result<void>::Success();
        }

        auto node = expanded.FindNode(set.addresses[address - 1]);
        if (!node) {
            return node.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                       : Result<void>::Failure(node.Error());
        }

        TypeId type{};
        const usize prefix = PlatformPrefix(nodeTypes.Type(node.Value()), path, type);
        // 플랫폼별 값을 통째로 적은 항목은 payload를 고친다.
        if (prefix == 0 || prefix == path.Size()) {
            return Result<void>::Success();
        }

        Row row(allocator_);
        row.address = address;
        row.node = node.Value();
        row.type = type;
        if (auto copied = row.path.TryAppend(path.Slice(0, prefix)); !copied) {
            return copied;
        }

        return rows_.TryPushBack(Move(row));
    };
    for (const PrefabValueOverride& value : set.values) {
        if (auto noted = note(value.address, value.path.View()); !noted) {
            return noted;
        }
    }

    for (const PrefabKeyOverride& key : set.keys) {
        if (auto noted = note(key.address, key.path.View()); !noted) {
            return noted;
        }
    }

    // 한 값의 항목이 여럿이면 한 번만 읽는다.
    rows_.Sort(&RowLess);
    usize kept = 0;
    for (usize index = 0; index < rows_.Size(); ++index) {
        if (kept != 0 && !RowLess(rows_[kept - 1], rows_[index])) {
            continue;
        }

        if (kept != index) {
            rows_[kept] = Move(rows_[index]);
        }

        ++kept;
    }

    while (rows_.Size() > kept) {
        (void)rows_.TryPopBack();
    }

    if (auto reserved = reads_.TryReserve(rows_.Size()); !reserved) {
        return reserved;
    }

    for (const Row& row : rows_) {
        PrefabPlatformRead read;
        read.node = row.node;
        read.path = row.path.View();
        read.type = row.type;
        (void)reads_.TryPushBack(read);
    }

    return Result<void>::Success();
}

usize PrefabPlatformValues::RowOf(uint32 address, Span<const Guid> path) const noexcept {
    // path보다 뒤인 첫 자리의 앞이다. 접두는 그 확장보다 바로 앞에 온다.
    usize low = 0;
    usize high = rows_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const Row& row = rows_[middle];
        const bool isAfter = row.address != address ? address < row.address
                                                    : OverridePathLess(path, row.path.View());
        if (isAfter) {
            high = middle;
        } else {
            low = middle + 1;
        }
    }

    if (low == 0) {
        return rows_.Size();
    }

    const Row& found = rows_[low - 1];
    return found.address == address && OverridePathStartsWith(path, found.path.View())
               ? low - 1
               : rows_.Size();
}

Result<void> PrefabPlatformValues::ResolvePayload(Name profile, uint32 wireType,
                                                  Array<uint8>& payload) noexcept {
    PlatformRecordState state{allocator_, names_, profile};
    auto rewritten =
        RewriteWireRecords(allocator_, wireType, payload.View(), &ResolvePlatformRecord, &state);
    if (!rewritten) {
        return Result<void>::Failure(rewritten.Error());
    }

    // 보지 못한 자리에 플랫폼별 값이 있으면 대상과 다른 값이 쿠킹된다. 덮어쓴 값에는 묶음 배열을
    // 저장하지 않으므로 정상 데이터에는 없다.
    return rewritten.Value().opaque == 0 ? Result<void>::Success()
                                         : Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> PrefabPlatformValues::Apply(PrefabOverrideSet& set) noexcept {
    if (profileId_.IsEmpty()) {
        return Result<void>::Success();
    }

    // 덮어쓴 값의 이름이 pool에 없을 수 있어 여기서는 프로파일 이름을 넣어 둔다.
    auto profile = names_.TryIntern(profileId_);
    if (!profile) {
        return Result<void>::Failure(profile.Error());
    }

    for (PrefabValueOverride& value : set.values) {
        if (auto resolved = ResolvePayload(profile.Value(), value.wireType, value.payload);
            !resolved) {
            return resolved;
        }
    }

    for (PrefabAddedNode& node : set.added) {
        // 중첩 인스턴스는 record가 없다.
        if (node.record.IsEmpty()) {
            continue;
        }

        if (auto resolved =
                ResolvePayload(profile.Value(), static_cast<uint32>(WireType::Record), node.record);
            !resolved) {
            return resolved;
        }
    }

    if (rows_.IsEmpty()) {
        return Result<void>::Success();
    }

    Allocator& setAllocator = set.values.GetAllocator();
    Array<PrefabValueOverride> values(setAllocator);
    Array<PrefabKeyOverride> keys(setAllocator);
    if (auto reserved = values.TryReserve(set.values.Size() + rows_.Size()); !reserved) {
        return reserved;
    }

    for (PrefabValueOverride& value : set.values) {
        if (RowOf(value.address, value.path.View()) == rows_.Size()) {
            (void)values.TryPushBack(Move(value));
        }
    }

    for (usize index = 0; index < rows_.Size(); ++index) {
        const Row& row = rows_[index];
        const PrefabPlatformRead& read = reads_[index];
        PrefabValueOverride value(setAllocator);
        value.address = row.address;
        value.wireType = read.wireType;
        const Guid fallback = PerPlatformFieldsOf(row.type).defaultValue;
        if (!value.path.TryAppend(row.path.View()) || !value.path.TryPushBack(fallback) ||
            !value.payload.TryAppend(Span<const uint8>(read.bytes, read.byteCount))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        (void)values.TryPushBack(Move(value));
    }

    if (auto reserved = keys.TryReserve(set.keys.Size()); !reserved) {
        return reserved;
    }

    for (PrefabKeyOverride& key : set.keys) {
        if (RowOf(key.address, key.path.View()) == rows_.Size()) {
            (void)keys.TryPushBack(Move(key));
        }
    }

    values.Sort(&ValueOverrideLess);
    set.values = Move(values);
    set.keys = Move(keys);
    return Result<void>::Success();
}

} // namespace rocks::prefab_editor_detail

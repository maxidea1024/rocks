#include "GraphEvents.h"
#include "GraphSaveInternal.h"

#include <ObjectSerialization/ObjectRecord.h>
#include <Serialization/TextWire.h>

// 게시된 객체 하나의 전부 저장 Record와 Record 단위 조회다(Docs/Design/Prefab/10-Pf4Override.ko.md
// 13.4절). encode는 그래프 저장과 같은 필드 루프(EncodeObjectFields)를 쓰고 참조 번호만 콜백이
// 정한다. 조회·다시 쓰기는 wire만 보고 Record를 따라간다(스키마 없이 — Record는 자기 기술적이다).
namespace rocks {
namespace {

using namespace graph_detail;

constexpr uint32 Wire(WireType type) noexcept {
    return static_cast<uint32>(type);
}

// encode 문맥이다(StandaloneEncodeContext와 같은 꼴에 참조 번호 콜백). 강한 참조는 생존·기대 형식
// 검사 뒤 콜백 번호, weak는 죽었으면 0이고 살아 있으면 같은 검사 뒤 콜백 번호다.
class ObjectRecordEncodeContext final : public FieldEncodeContext {
public:
    ObjectRecordEncodeContext(Allocator& allocator, ObjectRegistry& registry,
                              const ObjectAccessContext& access, Budget& budget,
                              const ObjectRecordOptions& options,
                              const ObjectRecordReferences& references, TypeId type) noexcept
        : FieldEncodeContext(options.policy, options.hooks, ReferenceWire), registry_(registry),
          access_(access), budget_(budget), references_(references), events_(options.events),
          scratch_(allocator, budget), observation_(allocator, budget, false) {
        SetNames(registry.Names());
        SetObject(type, 0);
    }

    bool WritesEventBindings() const noexcept override {
        return events_;
    }

    Result<void> Spend(uint64 work) noexcept override {
        return budget_.Spend(work);
    }

    Result<void> ReserveApply(uint64) noexcept override {
        return Result<void>::Success();
    }

    Allocator& Scratch() noexcept override {
        return scratch_;
    }

    Allocator& ObservationScratch() noexcept override {
        return observation_;
    }

    Result<void> AddFields(usize count) noexcept override {
        return budget_.AddFields(count);
    }

    Result<void> AddElements(usize count) noexcept override {
        return budget_.AddElements(count);
    }

    Result<TypeLease> AcquireClassReference(TypeId type, TypeId base) noexcept override {
        return detail::CheckClassReferenceLease(registry_.AcquireRegisteredType(access_, type),
                                                base, nullptr);
    }

    RecordLimits NestedRecordLimits() const noexcept override {
        RecordLimits limits = budget_.Record();
        limits.archive.maxTotalBytes = budget_.limits.maxValueBytes;
        return limits;
    }

protected:
    Result<void> WriteReferenceWire(ArchiveWriter& out, ObjectHandle target,
                                    const ReferenceExpectation& expectation) noexcept override {
        if (target == ObjectHandle{}) {
            return out.WriteU32(0);
        }

        if (target.IsNull()) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        if (!registry_.OwnsHandle(target)) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        auto actual = registry_.AcquireType(access_, target);
        if (!actual) {
            return Result<void>::Failure(actual.Error());
        }

        return WriteChecked(out, target, actual.Value(), expectation, false);
    }

    Result<void> WriteWeakReferenceWire(ArchiveWriter& out, ObjectHandle target,
                                        const ReferenceExpectation& expectation) noexcept override {
        if (target.IsNull()) {
            return out.WriteU32(0);
        }

        if (!registry_.OwnsHandle(target)) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        auto actual = registry_.AcquireType(access_, target);
        if (!actual) {
            const bool dead =
                actual.Error() == ErrorCode::StaleHandle || actual.Error() == ErrorCode::Destroyed;
            return dead ? out.WriteU32(0) : Result<void>::Failure(actual.Error());
        }

        return WriteChecked(out, target, actual.Value(), expectation, true);
    }

private:
    // 기대 형식 검사(그래프 저장과 같은 native 상속·schema 참조 계약) 뒤 콜백 번호를 쓴다.
    Result<void> WriteChecked(ArchiveWriter& out, ObjectHandle target, const TypeLease& actual,
                              const ReferenceExpectation& expectation, bool weak) noexcept {
        if (auto spent = budget_.Spend(1); !spent) {
            return spent;
        }

        if (expectation.staticNative && !actual.IsNativeA(expectation.staticNative)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        if (expectation.schemaType != Guid{}) {
            auto expected = registry_.AcquireReferenceTargetType(access_, expectation.schemaType);
            if (!expected) {
                return Result<void>::Failure(expected.Error());
            }

            if (!actual.SatisfiesReference(expected.Value())) {
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }
        }

        auto number = references_.number(target, weak, references_.user);
        if (!number) {
            return Result<void>::Failure(number.Error());
        }

        return out.WriteU32(number.Value());
    }

    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    Budget& budget_;
    const ObjectRecordReferences& references_;
    bool events_;
    BudgetAllocator scratch_;
    BudgetAllocator observation_;
};

// 객체 하나의 필드 루프 쪽 일이다(lease만 돌려준다 — 외부 참조 위치 표가 없다).
class LeaseSink final : public ObjectFieldSink {
public:
    explicit LeaseSink(const TypeLease& lease) noexcept : lease_(lease) {
    }

    const TypeLease& Lease() noexcept override {
        return lease_;
    }

private:
    const TypeLease& lease_;
};

// 스키마 없이 Record를 따라가는 읽기의 한도다: 입력 크기 안이면 무엇이든 읽는다(입력은 이미 검증된
// 그래프·수집 결과 — 손상은 CorruptData로 끝난다).
ArchiveLimits WalkLimits(usize bytes) noexcept {
    ArchiveLimits limits;
    limits.maxTotalBytes = bytes;
    limits.maxValueBytes = bytes;
    limits.maxOperations = NumericLimits<uint64>::Max();
    limits.maxWork = NumericLimits<uint64>::Max();
    return limits;
}

// 스키마 없는 Record 읽기의 필드 수 한도다(Record 하나 — 그래프 누계 기본값과 같다).
constexpr uint32 WalkMaxFields = 1024 * 1024;

Result<RecordReader> OpenWalk(Allocator& allocator, Span<const uint8> record) noexcept {
    auto header = ReadRecordHeader(record);
    if (!header) {
        return Result<RecordReader>::Failure(header.Error());
    }

    return RecordReader::Open(allocator, record, header.Value().schema,
                              header.Value().schemaVersion, header.Value().schemaVersion,
                              {WalkLimits(record.Size()), WalkMaxFields});
}

// reader의 지금 위치부터 자리 값 하나를 읽고 그 byte 범위를 돌려준다(원본 안). Record·
// InstancedStruct는 원소·Map 값 자리 배치(u64 길이 + 내용)이고 범위는 내용이다.
Result<Span<const uint8>> SliceSlotValue(ArchiveReader& reader, Span<const uint8> source,
                                         uint32 wire) noexcept {
    using Out = Result<Span<const uint8>>;
    const usize start = reader.Position();
    Result<void> read = Result<void>::Success();
    switch (static_cast<WireType>(wire)) {
    case WireType::Bool: {
        auto value = reader.ReadBool();
        read = value ? Result<void>::Success() : Result<void>::Failure(value.Error());
        break;
    }
    case WireType::U32:
    case WireType::F32: {
        auto value = reader.ReadRaw(4);
        read = value ? Result<void>::Success() : Result<void>::Failure(value.Error());
        break;
    }
    case WireType::U64:
    case WireType::I64:
    case WireType::F64: {
        auto value = reader.ReadRaw(8);
        read = value ? Result<void>::Success() : Result<void>::Failure(value.Error());
        break;
    }
    case WireType::Guid: {
        auto value = reader.ReadRaw(16);
        read = value ? Result<void>::Success() : Result<void>::Failure(value.Error());
        break;
    }
    case WireType::String:
    case WireType::Bytes: {
        auto value = reader.ReadBytes();
        read = value ? Result<void>::Success() : Result<void>::Failure(value.Error());
        break;
    }
    case WireType::SoftObjectReference: {
        auto asset = reader.ReadRaw(16);
        if (!asset) {
            return Out::Failure(asset.Error());
        }

        auto path = reader.ReadBytes();
        read = path ? Result<void>::Success() : Result<void>::Failure(path.Error());
        break;
    }
    case WireType::Text: {
        auto value = ReadTextWire(reader);
        read = value ? Result<void>::Success() : Result<void>::Failure(value.Error());
        break;
    }
    case WireType::Record:
    case WireType::InstancedStruct: {
        auto length = reader.ReadU64();
        if (!length) {
            return Out::Failure(length.Error());
        }

        if (length.Value() > reader.Remaining()) {
            return Out::Failure(ErrorCode::CorruptData);
        }

        const usize content = reader.Position();
        auto skipped = reader.ReadRaw(static_cast<usize>(length.Value()));
        if (!skipped) {
            return Out::Failure(skipped.Error());
        }

        return Out::Success(
            Span<const uint8>(source.Data() + content, static_cast<usize>(length.Value())));
    }
    default:
        return Out::Failure(ErrorCode::Unsupported);
    }

    if (!read) {
        return Out::Failure(read.Error() == ErrorCode::InvalidArgument ? ErrorCode::CorruptData
                                                                       : read.Error());
    }

    return Out::Success(Span<const uint8>(source.Data() + start, reader.Position() - start));
}

bool IsKeyWire(uint32 wire) noexcept {
    switch (static_cast<WireType>(wire)) {
    case WireType::Bool:
    case WireType::U32:
    case WireType::U64:
    case WireType::I64:
    case WireType::Guid:
    case WireType::String:
    case WireType::Bytes:
    case WireType::SoftObjectReference:
        return true;
    default:
        return false;
    }
}

bool IsSingleMapValueWire(uint32 wire) noexcept {
    switch (static_cast<WireType>(wire)) {
    case WireType::F32:
    case WireType::F64:
    case WireType::Text:
        return true;
    default:
        return IsKeyWire(wire);
    }
}

// RewriteRecordGuids의 상태다.
struct GuidRewrite {
    Allocator& scratch;
    uint8* base;
    TypeId structType;
    Guid field;
    Result<Guid> (*map)(Guid value, void* user) noexcept;
    void* user;
    usize changed = 0;
};

Result<void> RewriteRecord(GuidRewrite& state, Span<const uint8> record, uint32 depth) noexcept;

// 담긴 struct 내용(0 byte = 비어 있음, 아니면 Record 하나)이다.
Result<void> RewriteInstanced(GuidRewrite& state, Span<const uint8> content,
                              uint32 depth) noexcept {
    if (content.IsEmpty()) {
        return Result<void>::Success();
    }

    return RewriteRecord(state, content, depth);
}

// 필드 값 하나 안의 Record를 찾아 내려간다(wire로 배치를 안다).
Result<void> RewriteValue(GuidRewrite& state, uint32 wire, Span<const uint8> payload,
                          uint32 depth) noexcept {
    switch (static_cast<WireType>(wire)) {
    case WireType::Record:
        return RewriteRecord(state, payload, depth);
    case WireType::InstancedStruct:
        return RewriteInstanced(state, payload, depth);
    case WireType::RecordList:
    case WireType::Optional:
    case WireType::Map:
    case WireType::ValueArray:
        break;
    default:
        return Result<void>::Success();
    }

    auto created = ArchiveReader::Create(payload, WalkLimits(payload.Size()));
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    ArchiveReader& reader = created.Value();
    // 받지 않는 자리 wire(Unsupported)도 이 경로에서는 손상이다(다시 쓰기는 wire를 해석만 한다).
    const auto corrupt = [](ErrorCode code) noexcept {
        return Result<void>::Failure(code == ErrorCode::InvalidArgument ||
                                             code == ErrorCode::Unsupported
                                         ? ErrorCode::CorruptData
                                         : code);
    };
    switch (static_cast<WireType>(wire)) {
    case WireType::RecordList: {
        auto count = reader.ReadU32();
        if (!count) {
            return corrupt(count.Error());
        }

        for (uint32 index = 0; index < count.Value(); ++index) {
            auto item = SliceSlotValue(reader, payload, Wire(WireType::Record));
            if (!item) {
                return corrupt(item.Error());
            }

            if (auto rewritten = RewriteRecord(state, item.Value(), depth); !rewritten) {
                return rewritten;
            }
        }

        break;
    }
    case WireType::Optional: {
        // present는 0·1만 받는다(OptionalWire와 같은 엄격한 읽기).
        auto present = reader.ReadBool();
        if (!present) {
            return corrupt(present.Error());
        }

        if (!present.Value()) {
            break;
        }

        auto inner = reader.ReadU32();
        if (!inner) {
            return corrupt(inner.Error());
        }

        // Optional 내부 Record는 길이 prefix 없이 남은 byte 전부다. 단일 값 내부는 Record가 없다.
        if (inner.Value() != Wire(WireType::Record)) {
            return Result<void>::Success();
        }

        return RewriteRecord(state,
                             Span<const uint8>(payload.Data() + reader.Position(),
                                               payload.Size() - reader.Position()),
                             depth);
    }
    case WireType::Map: {
        auto keyWire = reader.ReadU32();
        auto valueWire = keyWire ? reader.ReadU32() : Result<uint32>::Failure(keyWire.Error());
        auto count = valueWire ? reader.ReadU32() : Result<uint32>::Failure(valueWire.Error());
        if (!count) {
            return corrupt(count.Error());
        }

        const bool record = valueWire.Value() == Wire(WireType::Record) ||
                            valueWire.Value() == Wire(WireType::InstancedStruct);
        if (!record) {
            return Result<void>::Success();
        }

        for (uint32 index = 0; index < count.Value(); ++index) {
            auto key = SliceSlotValue(reader, payload, keyWire.Value());
            if (!key) {
                return corrupt(key.Error());
            }

            auto value = SliceSlotValue(reader, payload, valueWire.Value());
            if (!value) {
                return corrupt(value.Error());
            }

            if (auto rewritten = RewriteInstanced(state, value.Value(), depth); !rewritten) {
                return rewritten;
            }
        }

        break;
    }
    case WireType::ValueArray: {
        auto elementWire = reader.ReadU32();
        auto count = elementWire ? reader.ReadU32() : Result<uint32>::Failure(elementWire.Error());
        if (!count) {
            return corrupt(count.Error());
        }

        if (elementWire.Value() != Wire(WireType::InstancedStruct)) {
            return Result<void>::Success();
        }

        for (uint32 index = 0; index < count.Value(); ++index) {
            auto element = SliceSlotValue(reader, payload, elementWire.Value());
            if (!element) {
                return corrupt(element.Error());
            }

            if (auto rewritten = RewriteInstanced(state, element.Value(), depth); !rewritten) {
                return rewritten;
            }
        }

        break;
    }
    default:
        break;
    }

    return Result<void>::Success();
}

Result<void> RewriteRecord(GuidRewrite& state, Span<const uint8> record, uint32 depth) noexcept {
    if (depth > MaxStructDepth) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    auto header = ReadRecordHeader(record);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    auto opened = OpenWalk(state.scratch, record);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    const bool target = header.Value().schema == state.structType;
    RecordReader& reader = opened.Value();
    for (;;) {
        auto field = reader.Next();
        if (!field) {
            if (field.Error() == ErrorCode::NotFound) {
                break;
            }

            return Result<void>::Failure(field.Error());
        }

        const FieldView& view = field.Value();
        if (target && view.id == state.field && view.wireType == Wire(WireType::Guid) &&
            view.payload.Size() == sizeof(Guid)) {
            auto created = ArchiveReader::Create(view.payload, WalkLimits(view.payload.Size()));
            if (!created) {
                return Result<void>::Failure(created.Error());
            }

            auto value = created.Value().ReadGuid();
            if (!value) {
                return Result<void>::Failure(value.Error());
            }

            auto mapped = state.map(value.Value(), state.user);
            if (!mapped) {
                return Result<void>::Failure(mapped.Error());
            }

            if (!(mapped.Value() == value.Value())) {
                // 같은 16 byte 자리를 Guid wire 표현으로 덮어쓴다(원본 버퍼는 쓰기 가능 — 호출자가
                // 넘긴 record 안이다).
                ArchiveWriter writer(state.scratch);
                if (auto written = writer.WriteGuid(mapped.Value()); !written) {
                    return written;
                }

                uint8* at = state.base + static_cast<usize>(view.payload.Data() - state.base);
                const Span<const uint8> bytes = writer.View();
                for (usize index = 0; index < bytes.Size(); ++index) {
                    at[index] = bytes[index];
                }

                ++state.changed;
            }

            continue;
        }

        if (auto rewritten = RewriteValue(state, view.wireType, view.payload, depth + 1);
            !rewritten) {
            return rewritten;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<Array<uint8>> EncodeObjectRecord(Allocator& allocator, ObjectRegistry& registry,
                                        const ObjectAccessContext& access, ObjectHandle object,
                                        const ObjectRecordReferences& references,
                                        const ObjectRecordOptions& options) noexcept {
    using Out = Result<Array<uint8>>;
    if (references.number == nullptr) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto budget = Budget::Create(allocator, options.limits);
    if (!budget) {
        return Out::Failure(budget.Error());
    }

    // encode 동안 객체를 고정한다(그래프 저장 SaveNodeFields와 같다).
    auto pin = registry.PinForEncode(access, object);
    if (!pin) {
        return Out::Failure(pin.Error());
    }

    auto lease = registry.AcquireType(access, object);
    if (!lease) {
        return Out::Failure(lease.Error());
    }

    if (auto layout = ValidateLayout(lease.Value(), budget.Value()); !layout) {
        return Out::Failure(layout.Error());
    }

    const TypeSchema& schema = lease.Value().Schema();
    Array<bool> visit(allocator);
    if (!options.skipFields.IsEmpty()) {
        if (auto reserved = visit.TryReserve(schema.fields.Size()); !reserved) {
            return Out::Failure(reserved.Error());
        }

        for (const FieldSchema& field : schema.fields) {
            bool skipped = false;
            for (const Guid& id : options.skipFields) {
                skipped = skipped || id == field.id;
            }

            (void)visit.TryPushBack(!skipped);
        }
    }

    if (auto counted = budget.Value().AddFields(schema.fields.Size()); !counted) {
        return Out::Failure(counted.Error());
    }

    ObjectRecordEncodeContext context(allocator, registry, access, budget.Value(), options,
                                      references, schema.id);
    RecordLimits limits = budget.Value().Record();
    RecordBuilder record(allocator, schema.id, schema.version, limits);
    LeaseSink sink(lease.Value());
    usize payloadBytes = 0;
    auto encoded = EncodeObjectFields(allocator, &registry, access, object, budget.Value(),
                                      limits.archive.maxTotalBytes, context, record, sink,
                                      payloadBytes, visit.View());
    if (!encoded) {
        return Out::Failure(encoded.Error());
    }

    return record.Build();
}

Result<void> RecordUnitIndex::Open(Span<const uint8> record) noexcept {
    ready_ = false;
    record_ = {};
    for (usize level = 0; level < MaxPropertyPathSteps; ++level) {
        readers_[level].Reset();
        spans_[level] = {};
    }

    if (!record.IsEmpty()) {
        auto opened = OpenWalk(scratch_, record);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        readers_[0].Emplace(Move(opened.Value()));
        spans_[0] = record;
        ++opened_;
    }

    record_ = record;
    ready_ = true;
    return Result<void>::Success();
}

Result<void> RecordUnitIndex::Find(Span<const Guid> path, RecordUnit& unit, bool& found) noexcept {
    found = false;
    unit = {};
    if (!ready_ || path.IsEmpty() || path.Size() > MaxPropertyPathSteps) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (record_.IsEmpty()) {
        return Result<void>::Success();
    }

    Span<const uint8> current = record_;
    for (usize step = 0; step < path.Size(); ++step) {
        // 같은 범위를 이미 열었으면 다시 쓴다(범위는 원본 record 안이라 주소로 같음을 본다).
        const bool same = readers_[step].HasValue() && spans_[step].Data() == current.Data() &&
                          spans_[step].Size() == current.Size();
        if (!same) {
            auto opened = OpenWalk(scratch_, current);
            if (!opened) {
                return Result<void>::Failure(opened.Error());
            }

            readers_[step].Emplace(Move(opened.Value()));
            spans_[step] = current;
            ++opened_;
        }

        auto field = readers_[step]->Find(path[step]);
        if (!field) {
            if (field.Error() == ErrorCode::NotFound) {
                return Result<void>::Success();
            }

            return Result<void>::Failure(field.Error());
        }

        if (step + 1 == path.Size()) {
            unit.wireType = field.Value().wireType;
            unit.payload = field.Value().payload;
            found = true;
            return Result<void>::Success();
        }

        if (field.Value().wireType != Wire(WireType::Record)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        // payload는 원본 record 안이다.
        current = field.Value().payload;
    }

    return Result<void>::Success();
}

Result<void> FindRecordUnit(Allocator& scratch, Span<const uint8> record, Span<const Guid> path,
                            RecordUnit& unit, bool& found) noexcept {
    found = false;
    unit = {};
    if (path.IsEmpty() || path.Size() > MaxPropertyPathSteps) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 빈 byte는 Record가 아니다(색인의 "기준 없음" 빈 record와 다르다).
    if (record.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    RecordUnitIndex index(scratch);
    if (auto opened = index.Open(record); !opened) {
        return opened;
    }

    return index.Find(path, unit, found);
}

Result<void> ReadKeyedEntries(uint32 wireType, Span<const uint8> payload,
                              KeyedEntries& out) noexcept {
    out.entries.Clear();
    out.keyWire = 0;
    out.valueWire = 0;
    const bool map = wireType == Wire(WireType::Map);
    if (!map && wireType != Wire(WireType::Set)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto created = ArchiveReader::Create(payload, WalkLimits(payload.Size()));
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    ArchiveReader& reader = created.Value();
    const auto fail = [&](ErrorCode code) noexcept {
        out.entries.Clear();
        return Result<void>::Failure(code == ErrorCode::InvalidArgument ? ErrorCode::CorruptData
                                                                        : code);
    };
    auto keyWire = reader.ReadU32();
    if (!keyWire) {
        return fail(keyWire.Error());
    }

    uint32 valueWire = 0;
    if (map) {
        auto read = reader.ReadU32();
        if (!read) {
            return fail(read.Error());
        }

        valueWire = read.Value();
    }

    if (!IsKeyWire(keyWire.Value()) || (map && !IsSingleMapValueWire(valueWire))) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto count = reader.ReadU32();
    if (!count) {
        return fail(count.Error());
    }

    // 원소마다 최소 1 byte라 남은 byte보다 많은 수는 손상이다(할당 전에 거른다).
    if (count.Value() > reader.Remaining()) {
        return fail(ErrorCode::CorruptData);
    }

    if (auto reserved = out.entries.TryReserve(count.Value()); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < count.Value(); ++index) {
        KeyedEntry entry;
        auto key = SliceSlotValue(reader, payload, keyWire.Value());
        if (!key) {
            return fail(key.Error());
        }

        entry.key = key.Value();
        if (map) {
            auto value = SliceSlotValue(reader, payload, valueWire);
            if (!value) {
                return fail(value.Error());
            }

            entry.value = value.Value();
        }

        (void)out.entries.TryPushBack(entry);
    }

    if (!reader.AtEnd()) {
        return fail(ErrorCode::CorruptData);
    }

    out.keyWire = keyWire.Value();
    out.valueWire = valueWire;
    return Result<void>::Success();
}

Result<usize> RewriteRecordGuids(Allocator& scratch, Span<uint8> record, TypeId structType,
                                 Guid field, Result<Guid> (*map)(Guid value, void* user) noexcept,
                                 void* user) noexcept {
    if (map == nullptr || structType == TypeId{} || field == Guid{}) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    GuidRewrite state{scratch, record.Data(), structType, field, map, user};
    if (auto rewritten = RewriteRecord(state, Span<const uint8>(record.Data(), record.Size()), 0);
        !rewritten) {
        return Result<usize>::Failure(rewritten.Error());
    }

    return Result<usize>::Success(state.changed);
}

Result<usize> RewriteWireValueGuids(Allocator& scratch, uint32 wireType, Span<uint8> payload,
                                    TypeId structType, Guid field,
                                    Result<Guid> (*map)(Guid value, void* user) noexcept,
                                    void* user) noexcept {
    if (map == nullptr || structType == TypeId{} || field == Guid{}) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    GuidRewrite state{scratch, payload.Data(), structType, field, map, user};
    if (auto rewritten =
            RewriteValue(state, wireType, Span<const uint8>(payload.Data(), payload.Size()), 0);
        !rewritten) {
        return Result<usize>::Failure(rewritten.Error());
    }

    return Result<usize>::Success(state.changed);
}

Result<void> ReadRecordEventBindings(Allocator& scratch, uint32 wireType, Span<const uint8> payload,
                                     Array<RecordEventBinding>& out) noexcept {
    out.Clear();
    if (wireType != Wire(WireType::RecordList)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto created = ArchiveReader::Create(payload, WalkLimits(payload.Size()));
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    // 형식 위반은 모두 손상이다(바인딩 기록은 그래프 저장이 쓴 고정 형식이다).
    auto fail = [&](ErrorCode code) noexcept {
        out.Clear();
        return Result<void>::Failure(code == ErrorCode::OutOfMemory ? code
                                                                    : ErrorCode::CorruptData);
    };
    ArchiveReader& reader = created.Value();
    auto count = reader.ReadU32();
    if (!count) {
        return fail(count.Error());
    }

    for (uint32 index = 0; index < count.Value(); ++index) {
        auto item = SliceSlotValue(reader, payload, Wire(WireType::Record));
        if (!item) {
            return fail(item.Error());
        }

        auto header = ReadRecordHeader(item.Value());
        if (!header || !(header.Value().schema == EventBindingRecordType) ||
            header.Value().schemaVersion != EventBindingRecordVersion) {
            return fail(ErrorCode::CorruptData);
        }

        auto record = OpenWalk(scratch, item.Value());
        if (!record) {
            return fail(record.Error());
        }

        RecordEventBinding binding;
        bool hasTarget = false;
        bool hasFunction = false;
        for (usize stored = 0; stored < record.Value().FieldCount(); ++stored) {
            auto member = record.Value().Next();
            if (!member) {
                return fail(member.Error());
            }

            const FieldView& view = member.Value();
            auto value = ArchiveReader::Create(view.payload, WalkLimits(view.payload.Size()));
            if (!value) {
                return fail(value.Error());
            }

            if (view.id == EventBindingTargetMember && !hasTarget &&
                view.wireType == Wire(WireType::U32)) {
                auto target = value.Value().ReadU32();
                if (!target) {
                    return fail(target.Error());
                }

                binding.target = target.Value();
                hasTarget = true;
            } else if (view.id == EventBindingFunctionMember && !hasFunction &&
                       view.wireType == Wire(WireType::Guid)) {
                auto function = value.Value().ReadGuid();
                if (!function) {
                    return fail(function.Error());
                }

                binding.function = function.Value();
                hasFunction = true;
            } else {
                return fail(ErrorCode::CorruptData);
            }

            if (!value.Value().AtEnd()) {
                return fail(ErrorCode::CorruptData);
            }
        }

        if (!hasTarget || !hasFunction || binding.function == Guid{}) {
            return fail(ErrorCode::CorruptData);
        }

        if (!out.TryPushBack(binding)) {
            return fail(ErrorCode::OutOfMemory);
        }
    }

    if (!reader.AtEnd()) {
        return fail(ErrorCode::CorruptData);
    }

    return Result<void>::Success();
}

} // namespace rocks

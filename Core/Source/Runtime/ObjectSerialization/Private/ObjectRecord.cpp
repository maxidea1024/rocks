#include "GraphEvents.h"
#include "GraphSaveInternal.h"

#include <Base/Endian.h>
#include <Object/GeneratedFieldCodec.h>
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

// PropertyBag 값 내용(리플렉션 B9n — 버전 + 서술 + 배치 Record, 길이 prefix 없음)의 Record 범위다
// (빈 묶음은 빈 범위). 형식이 맞지 않거나 버전이 다르면 CorruptData, 서술 수 상한을 넘으면
// CapacityExceeded다. schema 없는 걷기가 InstancedStruct 내용처럼 그 Record로 내려간다.
Result<Span<const uint8>> PropertyBagRecordOf(Span<const uint8> content) noexcept {
    using Out = Result<Span<const uint8>>;
    auto created = ArchiveReader::Create(content, WalkLimits(content.Size()));
    if (!created) {
        return Out::Failure(created.Error());
    }

    auto wire = ReadPropertyBagField(created.Value(), static_cast<uint32>(MaxPropertyBagProperties),
                                     nullptr);
    if (!wire) {
        return Out::Failure(wire.Error() == ErrorCode::InvalidArgument ? ErrorCode::CorruptData
                                                                       : wire.Error());
    }

    if (wire.Value().version != PropertyBagFormatVersion) {
        return Out::Failure(ErrorCode::CorruptData);
    }

    return Out::Success(wire.Value().record);
}

// reader의 지금 위치부터 자리 값 하나를 읽고 그 byte 범위를 돌려준다(원본 안). Record·
// InstancedStruct·PropertyBag은 원소·Map 값 자리 배치(u64 길이 + 내용)이고 범위는 내용이다.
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
    case WireType::InstancedStruct:
    case WireType::PropertyBag: {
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

// 담긴 내용 하나다: PropertyBag(wire 19)은 묶음 Record, 그 밖은 InstancedStruct 내용이다.
Result<void> RewriteContent(GuidRewrite& state, uint32 wire, Span<const uint8> content,
                            uint32 depth) noexcept {
    if (wire != Wire(WireType::PropertyBag)) {
        return RewriteInstanced(state, content, depth);
    }

    auto record = PropertyBagRecordOf(content);
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    return RewriteInstanced(state, record.Value(), depth);
}

// 필드 값 하나 안의 Record를 찾아 내려간다(wire로 배치를 안다).
Result<void> RewriteValue(GuidRewrite& state, uint32 wire, Span<const uint8> payload,
                          uint32 depth) noexcept {
    switch (static_cast<WireType>(wire)) {
    case WireType::Record:
        return RewriteRecord(state, payload, depth);
    case WireType::InstancedStruct:
    case WireType::PropertyBag:
        return RewriteContent(state, wire, payload, depth);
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
                            valueWire.Value() == Wire(WireType::InstancedStruct) ||
                            valueWire.Value() == Wire(WireType::PropertyBag);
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

            if (auto rewritten = RewriteContent(state, valueWire.Value(), value.Value(), depth);
                !rewritten) {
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

        if (elementWire.Value() != Wire(WireType::InstancedStruct) &&
            elementWire.Value() != Wire(WireType::PropertyBag)) {
            return Result<void>::Success();
        }

        for (uint32 index = 0; index < count.Value(); ++index) {
            auto element = SliceSlotValue(reader, payload, elementWire.Value());
            if (!element) {
                return corrupt(element.Error());
            }

            if (auto rewritten = RewriteContent(state, elementWire.Value(), element.Value(), depth);
                !rewritten) {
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

// RewriteRecordReferences·RewriteUnitReferences의 상태다.
// 바꿀 참조 자리 하나다(버퍼 안 위치와 새 번호 — 걷기가 모두 성공한 뒤에 쓴다).
struct PendingReference {
    usize offset = 0;
    uint32 value = 0;
};

struct ReferenceRewrite {
    ReferenceRewrite(Allocator& scratch_, TypeRegistry& types_, const uint8* base_,
                     ReferenceNumberMap map_, void* user_) noexcept
        : scratch(scratch_), types(types_), base(base_), map(map_), user(user_), pending(scratch_) {
    }

    Allocator& scratch;
    TypeRegistry& types;
    const uint8* base;
    ReferenceNumberMap map;
    void* user;
    ReferenceRewriteResult result;
    Array<PendingReference> pending;
    // 지금 걷는 자리를 감싼 버전이 다른 Record 수다(0이 아니면 바꾼 참조를 따로 센다).
    uint32 mismatchedDepth = 0;
    // 자리 걷기(Visit 입구)의 콜백이다(null이면 다시 쓰기만 한다).
    ReferenceSlotVisit visit = nullptr;
    void* visitUser = nullptr;
    // 지금 자리까지의 필드 경로다(stepCount는 논리 깊이 — MaxPropertyPathSteps를 넘을 수 있다).
    PathStep steps[MaxPropertyPathSteps]{};
    uint32 stepCount = 0;
    // 필드·Index 단계로 다시 찾을 수 없는 곳(Map 값·Optional·InstancedStruct·이벤트 바인딩)의
    // 깊이다.
    uint32 unaddressableDepth = 0;
    // 다음 RewriteReferenceSlot 자리가 weak인지다(RewriteElement가 정한다).
    bool weakSlot = false;
};

// 필드 단계 하나를 경로에 넣는다(넘친 단계는 세기만 한다).
void PushStep(ReferenceRewrite& state, Guid field) noexcept {
    if (state.stepCount < MaxPropertyPathSteps) {
        state.steps[state.stepCount] = PathStep{field, 0, PathSelector::None};
    }

    ++state.stepCount;
}

void PopStep(ReferenceRewrite& state) noexcept {
    --state.stepCount;
}

// 맨 끝 단계를 배열 원소 index로 둔다(넘친 단계면 아무것도 하지 않는다).
void SetStepIndex(ReferenceRewrite& state, uint32 index, PathSelector selector) noexcept {
    if (state.stepCount != 0 && state.stepCount <= MaxPropertyPathSteps) {
        PathStep& step = state.steps[state.stepCount - 1];
        step.index = index;
        step.selector = selector;
    }
}

// 모은 자리를 버퍼에 쓴다(걷기가 성공한 뒤 — 실패하면 버퍼는 그대로다).
void CommitReferences(const ReferenceRewrite& state, Span<uint8> buffer) noexcept {
    for (const PendingReference& slot : state.pending) {
        StoreLittleEndian<uint32>(buffer.Data() + slot.offset, slot.value);
    }
}

// 걷는 Record의 스키마다(객체 타입 lease 또는 struct view — 하나만 쓴다).
struct WalkSchema {
    const TypeLease* lease = nullptr;
    StructView view{};

    const TypeSchema& Schema() const noexcept {
        return lease != nullptr ? lease->Schema() : view.Schema();
    }

    usize FieldIndex(Guid id) const noexcept {
        return lease != nullptr ? lease->FieldIndex(id) : view.FieldIndex(id);
    }

    StructView FieldStruct(usize index) const noexcept {
        return lease != nullptr ? lease->FieldStruct(index) : view.FieldStruct(index);
    }
};

// 원본 안 읽기 실패의 오류다(받지 않는 자리 wire도 손상 — RewriteValue와 같다).
ErrorCode WalkError(ErrorCode code) noexcept {
    return code == ErrorCode::InvalidArgument || code == ErrorCode::Unsupported
               ? ErrorCode::CorruptData
               : code;
}

// 버퍼 안 U32 참조 자리 하나의 map 결과를 모은다(0은 null — map을 부르지 않는다).
Result<void> RewriteReferenceSlot(ReferenceRewrite& state, Span<const uint8> slot) noexcept {
    if (slot.Size() != sizeof(uint32)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const uint32 value = LoadLittleEndian<uint32>(slot.Data());
    if (value == 0) {
        return Result<void>::Success();
    }

    if (state.visit != nullptr) {
        ReferenceSlotInfo info;
        info.number = value;
        info.path = Span<const PathStep>(state.steps, state.stepCount < MaxPropertyPathSteps
                                                          ? state.stepCount
                                                          : MaxPropertyPathSteps);
        info.weak = state.weakSlot;
        info.addressable = state.unaddressableDepth == 0 && state.stepCount != 0 &&
                           state.stepCount <= MaxPropertyPathSteps;
        if (auto visited = state.visit(info, state.visitUser); !visited) {
            return visited;
        }
    }

    auto mapped = state.map(value, state.user);
    if (!mapped) {
        return Result<void>::Failure(mapped.Error());
    }

    if (mapped.Value() != value) {
        const PendingReference pending{static_cast<usize>(slot.Data() - state.base),
                                       mapped.Value()};
        if (auto pushed = state.pending.TryPushBack(pending); !pushed) {
            return pushed;
        }

        ++state.result.changed;
        if (state.mismatchedDepth != 0) {
            ++state.result.changedInMismatched;
        }
    }

    return Result<void>::Success();
}

Result<void> RewriteSchemaRecord(ReferenceRewrite& state, const WalkSchema& schema,
                                 Span<const uint8> record, uint32 depth) noexcept;
// 연 Record의 필드를 걷는다(RewriteSchemaRecord의 몸통).
Result<void> RewriteSchemaFields(ReferenceRewrite& state, const WalkSchema& schema,
                                 RecordReader& reader, uint32 depth) noexcept;

// struct 값 Record 하나다(view가 비면 — 등록 해제 — 풀 수 없는 자리로 센다).
Result<void> RewriteStructRecord(ReferenceRewrite& state, StructView view, Span<const uint8> record,
                                 uint32 depth) noexcept {
    if (view.IsEmpty()) {
        ++state.result.unknownMembers;
        return Result<void>::Success();
    }

    auto header = ReadRecordHeader(record);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    if (!(header.Value().schema == view.Schema().id)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return RewriteSchemaRecord(state, WalkSchema{nullptr, view}, record, depth);
}

// 담긴 struct 내용(0 byte = 비어 있음, 아니면 그 struct의 Record)이다. 타입은 헤더가 정한다 —
// 등록되지 않았으면 풀 수 없는 자리로 센다.
Result<void> RewriteInstancedReferences(ReferenceRewrite& state, Span<const uint8> content,
                                        uint32 depth) noexcept {
    if (content.IsEmpty()) {
        return Result<void>::Success();
    }

    auto header = ReadRecordHeader(content);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    auto lease = state.types.AcquireValueType(header.Value().schema, TypeKind::Struct);
    if (!lease) {
        if (lease.Error() == ErrorCode::NotFound) {
            ++state.result.unknownMembers;
            return Result<void>::Success();
        }

        // 헤더가 struct가 아닌 타입(클래스 등)이면 내용 byte가 손상이다(InstancedStruct는 struct만
        // 담는다).
        return Result<void>::Failure(
            lease.Error() == ErrorCode::TypeMismatch ? ErrorCode::CorruptData : lease.Error());
    }

    // 담긴 struct 안 자리는 필드 경로로 다시 찾을 수 없다(타입이 값마다 다르다).
    ++state.unaddressableDepth;
    auto walked =
        RewriteSchemaRecord(state, WalkSchema{nullptr, lease.Value().Struct()}, content, depth);
    --state.unaddressableDepth;
    return walked;
}

// PropertyBag 값 내용(리플렉션 B9n — 버전 + 서술 + 배치 Record, 길이 prefix 없음)이다. 배치 ID는
// 저장된 schema가 아니라 서술에서 다시 계산해 맞춰 보고(다르면 CorruptData), 배치는 decode
// 1단계와 같이 배치 표 Acquire로 연다(생성 스레드면 없을 때 등록 — 결과가 그 배치를 쥔 값이 지금
// 살아 있는지에 달리지 않는다). 서술 대상이 등록되지 않았거나 생성 스레드 밖에서 배치가 없으면
// 풀 수 없는 자리로 세고, 서술 규칙 위반은 CorruptData다.
Result<void> RewritePropertyBagReferences(ReferenceRewrite& state, Span<const uint8> content,
                                          uint32 depth) noexcept {
    auto created = ArchiveReader::Create(content, WalkLimits(content.Size()));
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    Array<PropertyBagWireDesc> stored(state.scratch);
    auto wire = ReadPropertyBagField(created.Value(), static_cast<uint32>(MaxPropertyBagProperties),
                                     &stored);
    if (!wire) {
        return Result<void>::Failure(WalkError(wire.Error()));
    }

    if (wire.Value().version != PropertyBagFormatVersion) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (wire.Value().IsEmpty()) {
        return Result<void>::Success();
    }

    Array<PropertyBagPropertyDesc> descs(state.scratch);
    auto layoutId = detail::CopyPropertyBagWireDescs(state.scratch, stored.View(), descs);
    if (!layoutId) {
        return Result<void>::Failure(layoutId.Error());
    }

    if (!(layoutId.Value() == wire.Value().schema)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    // 배치 struct는 TypeRegistry 일반 조회에서 숨김이라 배치 표로 연다.
    PropertyBagError reason = PropertyBagError::None;
    auto lease = state.types.PropertyBags().Acquire(descs.View(), &reason);
    if (!lease) {
        const ErrorCode error = lease.Error();
        if ((error == ErrorCode::NotFound && reason == PropertyBagError::TypeNotFound) ||
            (error == ErrorCode::WrongThread && reason == PropertyBagError::LayoutNotRegistered)) {
            ++state.result.unknownMembers;
            return Result<void>::Success();
        }

        return Result<void>::Failure(
            detail::PropertyBagDescriptorViolation(error) ? ErrorCode::CorruptData : error);
    }

    // 묶음 안 자리는 필드 경로로 다시 찾을 수 없다(배치가 값마다 다르다 — InstancedStruct 내용과
    // 같다. 경로의 묶음 멤버 단계는 FieldId가 서술 id라 필드·Index 단계만으로 이어지지 않는다).
    ++state.unaddressableDepth;
    auto walked = RewriteSchemaRecord(state, WalkSchema{nullptr, lease.Value().Struct()},
                                      wire.Value().record, depth);
    --state.unaddressableDepth;
    return walked;
}

// 이벤트 필드 바인딩 기록(RecordList — ReadRecordEventBindings 형식)의 대상 번호다.
Result<void> RewriteBindingTargets(ReferenceRewrite& state, Span<const uint8> payload) noexcept {
    auto created = ArchiveReader::Create(payload, WalkLimits(payload.Size()));
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    ArchiveReader& reader = created.Value();
    auto count = reader.ReadU32();
    if (!count) {
        return Result<void>::Failure(WalkError(count.Error()));
    }

    for (uint32 index = 0; index < count.Value(); ++index) {
        auto item = SliceSlotValue(reader, payload, Wire(WireType::Record));
        if (!item) {
            return Result<void>::Failure(WalkError(item.Error()));
        }

        auto record = OpenWalk(state.scratch, item.Value());
        if (!record) {
            return Result<void>::Failure(record.Error());
        }

        for (;;) {
            auto member = record.Value().Next();
            if (!member) {
                if (member.Error() == ErrorCode::NotFound) {
                    break;
                }

                return Result<void>::Failure(member.Error());
            }

            const FieldView& view = member.Value();
            if (view.id == EventBindingTargetMember && view.wireType == Wire(WireType::U32)) {
                state.weakSlot = false;
                ++state.unaddressableDepth;
                auto rewritten = RewriteReferenceSlot(state, view.payload);
                --state.unaddressableDepth;
                if (!rewritten) {
                    return rewritten;
                }
            }
        }
    }

    return Result<void>::Success();
}

// 원소 kind(배열·정적 배열·Map 값 자리)의 값 하나다: 참조는 U32 자리, struct는 Record 내용,
// InstancedStruct·PropertyBag은 담긴 내용이다(그 밖은 참조가 없다).
Result<void> RewriteElement(ReferenceRewrite& state, ValueKind kind, StructView nested,
                            Span<const uint8> value, uint32 depth) noexcept {
    switch (kind) {
    case ValueKind::ObjectReference:
    case ValueKind::WeakObjectReference:
        state.weakSlot = kind == ValueKind::WeakObjectReference;
        return RewriteReferenceSlot(state, value);
    case ValueKind::Struct:
        return RewriteStructRecord(state, nested, value, depth);
    case ValueKind::InstancedStruct:
        return RewriteInstancedReferences(state, value, depth);
    case ValueKind::PropertyBag:
        return RewritePropertyBagReferences(state, value, depth);
    default:
        return Result<void>::Success();
    }
}

// 원소 kind가 참조를 담을 수 있는지다.
bool ElementMayReference(ValueKind kind) noexcept {
    return kind == ValueKind::ObjectReference || kind == ValueKind::WeakObjectReference ||
           kind == ValueKind::Struct || kind == ValueKind::InstancedStruct ||
           kind == ValueKind::PropertyBag;
}

// 배열·정적 배열 필드 값이다(struct 원소는 RecordList, 그 밖은 ValueArray).
Result<void> RewriteArrayReferences(ReferenceRewrite& state, const FieldSchema& field,
                                    StructView nested, Span<const uint8> payload,
                                    uint32 depth) noexcept {
    if (!ElementMayReference(field.element.kind)) {
        return Result<void>::Success();
    }

    auto created = ArchiveReader::Create(payload, WalkLimits(payload.Size()));
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    ArchiveReader& reader = created.Value();
    uint32 elementWire = Wire(WireType::Record);
    if (field.element.kind != ValueKind::Struct) {
        auto stored = reader.ReadU32();
        if (!stored) {
            return Result<void>::Failure(WalkError(stored.Error()));
        }

        auto expected = detail::FieldWireType(field.element.kind, Wire(WireType::U32));
        if (!expected || expected.Value() != stored.Value()) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        elementWire = stored.Value();
    }

    auto count = reader.ReadU32();
    if (!count) {
        return Result<void>::Failure(WalkError(count.Error()));
    }

    for (uint32 index = 0; index < count.Value(); ++index) {
        auto element = SliceSlotValue(reader, payload, elementWire);
        if (!element) {
            return Result<void>::Failure(WalkError(element.Error()));
        }

        SetStepIndex(state, index, PathSelector::Index);
        if (auto rewritten =
                RewriteElement(state, field.element.kind, nested, element.Value(), depth);
            !rewritten) {
            return rewritten;
        }
    }

    SetStepIndex(state, 0, PathSelector::None);
    return Result<void>::Success();
}

// Optional 필드 값이다(참조는 Optional 내부가 될 수 없다 — struct 내부만 내려간다. InstancedStruct·
// PropertyBag 내부도 지금 형질 표상 올 수 없지만 방어로 받는다 — 리플렉션 B9n4).
Result<void> RewriteOptionalReferences(ReferenceRewrite& state, const FieldSchema& field,
                                       StructView nested, Span<const uint8> payload,
                                       uint32 depth) noexcept {
    if (field.element.kind != ValueKind::Struct && !ValueKindHoldsContent(field.element.kind)) {
        return Result<void>::Success();
    }

    auto created = ArchiveReader::Create(payload, WalkLimits(payload.Size()));
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    ArchiveReader& reader = created.Value();
    auto present = reader.ReadBool();
    if (!present) {
        return Result<void>::Failure(WalkError(present.Error()));
    }

    if (!present.Value()) {
        return Result<void>::Success();
    }

    auto inner = reader.ReadU32();
    if (!inner) {
        return Result<void>::Failure(WalkError(inner.Error()));
    }

    auto expected = detail::FieldWireType(field.element.kind, Wire(WireType::U32));
    if (!expected || expected.Value() != inner.Value()) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    // Optional 내부 값은 길이 prefix 없이 남은 byte 전부다.
    const Span<const uint8> rest(payload.Data() + reader.Position(),
                                 payload.Size() - reader.Position());
    ++state.unaddressableDepth;
    auto walked = RewriteElement(state, field.element.kind, nested, rest, depth);
    --state.unaddressableDepth;
    return walked;
}

// Map 필드 값이다(값 자리만 — 키는 참조가 될 수 없다).
Result<void> RewriteMapReferences(ReferenceRewrite& state, const FieldSchema& field,
                                  StructView nested, Span<const uint8> payload,
                                  uint32 depth) noexcept {
    if (!ElementMayReference(field.element.kind)) {
        return Result<void>::Success();
    }

    auto created = ArchiveReader::Create(payload, WalkLimits(payload.Size()));
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    ArchiveReader& reader = created.Value();
    auto keyWire = reader.ReadU32();
    auto valueWire = keyWire ? reader.ReadU32() : Result<uint32>::Failure(keyWire.Error());
    auto count = valueWire ? reader.ReadU32() : Result<uint32>::Failure(valueWire.Error());
    if (!count) {
        return Result<void>::Failure(WalkError(count.Error()));
    }

    auto expected = detail::FieldWireType(field.element.kind, Wire(WireType::U32));
    auto expectedKey = detail::FieldWireType(field.key.kind, Wire(WireType::U32));
    if (!expected || expected.Value() != valueWire.Value() || !expectedKey ||
        expectedKey.Value() != keyWire.Value()) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    for (uint32 index = 0; index < count.Value(); ++index) {
        auto key = SliceSlotValue(reader, payload, keyWire.Value());
        if (!key) {
            return Result<void>::Failure(WalkError(key.Error()));
        }

        auto value = SliceSlotValue(reader, payload, valueWire.Value());
        if (!value) {
            return Result<void>::Failure(WalkError(value.Error()));
        }

        ++state.unaddressableDepth;
        auto rewritten = RewriteElement(state, field.element.kind, nested, value.Value(), depth);
        --state.unaddressableDepth;
        if (!rewritten) {
            return rewritten;
        }
    }

    return Result<void>::Success();
}

// field 값 하나(wire·payload — 필드 값 배치)다. 스키마 wire와 다르면 TypeMismatch다.
Result<void> RewriteFieldReferences(ReferenceRewrite& state, const FieldSchema& field,
                                    StructView nested, uint32 wire, Span<const uint8> payload,
                                    uint32 depth) noexcept {
    if (IsEventField(field)) {
        if (wire != Wire(WireType::RecordList)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        return RewriteBindingTargets(state, payload);
    }

    auto expected = detail::FieldWireType(field, Wire(WireType::U32));
    if (!expected) {
        // 수동 codec 필드: 참조 간선을 서술하면 그 안 번호를 찾을 수 없다.
        if (field.kind == FieldKind::ObjectReference) {
            ++state.result.unknownMembers;
        }

        return Result<void>::Success();
    }

    if (expected.Value() != wire) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    switch (field.value.kind) {
    case ValueKind::ObjectReference:
    case ValueKind::WeakObjectReference:
    case ValueKind::Struct:
    case ValueKind::InstancedStruct:
    case ValueKind::PropertyBag:
        return RewriteElement(state, field.value.kind, nested, payload, depth);
    case ValueKind::Array:
    case ValueKind::StaticArray:
        return RewriteArrayReferences(state, field, nested, payload, depth);
    case ValueKind::Optional:
        return RewriteOptionalReferences(state, field, nested, payload, depth);
    case ValueKind::Map:
        return RewriteMapReferences(state, field, nested, payload, depth);
    default:
        return Result<void>::Success();
    }
}

// Map 필드 값 하나(PrefabKeyOverride value 배치)다. 끝 필드가 Map이 아니면 InvalidArgument, 값
// wire가 스키마와 다르면 TypeMismatch다.
Result<void> RewriteMapValueReferences(ReferenceRewrite& state, const FieldSchema& field,
                                       StructView nested, uint32 wire,
                                       Span<const uint8> value) noexcept {
    if (field.value.kind != ValueKind::Map) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto expected = detail::FieldWireType(field.element.kind, Wire(WireType::U32));
    if (!expected || expected.Value() != wire) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    ++state.unaddressableDepth;
    auto walked = RewriteElement(state, field.element.kind, nested, value, 0);
    --state.unaddressableDepth;
    return walked;
}

// Record 헤더 schema의 등록 타입 lease다: 객체 타입(Class)이 먼저이고, 아니면 값 struct다.
Result<TypeLease> AcquireRecordType(TypeRegistry& types, TypeId schema) noexcept {
    auto lease = types.Acquire(schema);
    if (lease || lease.Error() != ErrorCode::TypeMismatch) {
        return lease;
    }

    return types.AcquireValueType(schema, TypeKind::Struct);
}

Result<void> RewriteSchemaRecord(ReferenceRewrite& state, const WalkSchema& schema,
                                 Span<const uint8> record, uint32 depth) noexcept {
    if (depth > MaxStructDepth) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    auto opened = OpenWalk(state.scratch, record);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    // 옛 버전 Record는 지금 스키마로 걷는다 — 같은 필드 ID의 종류가 바뀌었을 수 있어 세고, 그
    // 안에서 바꾼 참조를 따로 센다(지금 참조인 자리가 그 버전에서는 정수였을 수 있다).
    const TypeSchema& owner = schema.Schema();
    RecordReader& reader = opened.Value();
    const bool mismatched = reader.SchemaVersion() != owner.version;
    if (mismatched) {
        ++state.result.versionMismatches;
        ++state.mismatchedDepth;
    }

    auto walked = RewriteSchemaFields(state, schema, reader, depth);
    if (mismatched) {
        --state.mismatchedDepth;
    }

    return walked;
}

Result<void> RewriteSchemaFields(ReferenceRewrite& state, const WalkSchema& schema,
                                 RecordReader& reader, uint32 depth) noexcept {
    const TypeSchema& owner = schema.Schema();
    for (;;) {
        auto field = reader.Next();
        if (!field) {
            if (field.Error() == ErrorCode::NotFound) {
                break;
            }

            return Result<void>::Failure(field.Error());
        }

        const FieldView& view = field.Value();
        const usize index = schema.FieldIndex(view.id);
        if (index == TypeLease::NoField) {
            ++state.result.unknownMembers;
            continue;
        }

        PushStep(state, view.id);
        auto rewritten =
            RewriteFieldReferences(state, owner.fields[index], schema.FieldStruct(index),
                                   view.wireType, view.payload, depth + 1);
        PopStep(state);
        if (!rewritten) {
            return rewritten;
        }
    }

    return Result<void>::Success();
}

// ScanWireNumbers·ScanWireSoftReferences·RewriteWireTextIds·ScanWireTexts의 상태다. number가 있으면
// 0이 아닌 U32 자리를, soft가 있으면 null이 아닌 SoftObjectReference 값을 넘기고, text가 있으면
// Localized Text id를 바꾸고, textVisit가 있으면 Localized·CodeLiteral Text 값을 넘긴다(읽기만).
// Soft·Text 걷기는 Set 원소와 Map 키도 본다(WalksKeys — 참조 번호는 키가 될 수 없어
// 숫자 걷기는 보지 않는다).
struct WireScan {
    Allocator& scratch;
    WireNumberVisit number = nullptr;
    WireSoftVisit soft = nullptr;
    void* user = nullptr;
    // 넘긴 자리 수와 걸을 수 없는 자리 수다.
    usize visited = 0;
    usize opaque = 0;
    // 있으면 Soft 값 asset을 바꾼다(RewriteWireSoftReferences — 걷는 payload의 시작과 그 쓸 수 있는
    // 같은 byte다).
    WireSoftRemap remap = nullptr;
    // 있으면 에셋 문구(Localized) Text id를 바꾼다(RewriteWireTextIds — readBase·writeBase를 같이
    // 쓴다).
    WireTextRemap text = nullptr;
    // 있으면 에셋 문구·코드 문구 Text 값을 넘긴다(ScanWireTexts — 읽기만 한다).
    WireTextVisit textVisit = nullptr;
    // 있으면 0이 아닌 Guid 값을 넘긴다(ScanWireGuids).
    WireGuidVisit guid = nullptr;
    // 있으면 Record마다 부른다(RewriteWireRecords — readBase·writeBase를 같이 쓴다).
    WireRecordVisit record = nullptr;
    // 있으면 Record마다 부른다(ScanWireRecords — 읽기만 한다).
    WireRecordScanVisit recordVisit = nullptr;
    const uint8* readBase = nullptr;
    uint8* writeBase = nullptr;
    usize rewritten = 0;
};

// Set 원소·Map 키까지 내려가는 걷기인지다. Soft 값은 키가 될 수 있다. Text는 리플렉션 키 종류가
// 아니지만 wire는 막지 않으므로 방어로 걷는다(숫자 걷기는 보지 않는다).
bool WalksKeys(const WireScan& state) noexcept {
    return state.soft != nullptr || state.text != nullptr || state.textVisit != nullptr ||
           state.guid != nullptr;
}

Result<void> ScanWireRecord(WireScan& state, Span<const uint8> record, uint32 depth) noexcept;

// U32 자리 하나다(0은 null·정수 0 — 넘기지 않는다).
Result<void> ScanWireNumberSlot(WireScan& state, Span<const uint8> slot) noexcept {
    if (slot.Size() != sizeof(uint32)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (state.number == nullptr) {
        return Result<void>::Success();
    }

    const uint32 value = LoadLittleEndian<uint32>(slot.Data());
    if (value == 0) {
        return Result<void>::Success();
    }

    ++state.visited;
    return state.number(value, state.user);
}

// Guid 값 하나다(0은 넘기지 않는다).
Result<void> ScanWireGuidSlot(WireScan& state, Span<const uint8> slot) noexcept {
    if (state.guid == nullptr) {
        return Result<void>::Success();
    }

    if (slot.Size() != 2 * sizeof(uint64)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const Guid value{LoadLittleEndian<uint64>(slot.Data()),
                     LoadLittleEndian<uint64>(slot.Data() + sizeof(uint64))};
    if (value == Guid{}) {
        return Result<void>::Success();
    }

    ++state.visited;
    return state.guid(value, state.user);
}

// SoftObjectReference 값 하나다(Guid asset + String 경로 — 남는 byte는 손상, null은 넘기지 않는다).
Result<void> ScanWireSoftSlot(WireScan& state, Span<const uint8> slot) noexcept {
    if (state.soft == nullptr) {
        return Result<void>::Success();
    }

    auto created = ArchiveReader::Create(slot, WalkLimits(slot.Size()));
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    ArchiveReader& reader = created.Value();
    auto asset = reader.ReadGuid();
    auto path = asset ? reader.ReadStringView() : Result<StringView>::Failure(asset.Error());
    if (!path) {
        return Result<void>::Failure(WalkError(path.Error()));
    }

    if (reader.Position() != slot.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const AssetId id{asset.Value()};
    if (id.IsNull() && path.Value().ByteCount() == 0) {
        return Result<void>::Success();
    }

    ++state.visited;
    if (state.remap != nullptr) {
        const AssetId mapped = state.remap(state.user, id);
        if (!(mapped == id)) {
            uint8* at = state.writeBase + (slot.Data() - state.readBase);
            StoreLittleEndian<uint64>(at, mapped.value.high);
            StoreLittleEndian<uint64>(at + sizeof(uint64), mapped.value.low);
            ++state.rewritten;
        }
    }

    return state.soft(id, path.Value(), state.user);
}

Result<void> ScanWireValue(WireScan& state, uint32 wire, Span<const uint8> payload,
                           uint32 depth) noexcept;

// Text 값 하나다(RewriteWireTextIds — Localized만 id를 바꾼다, ScanWireTexts — Localized·
// CodeLiteral을 넘긴다, 남는 byte는 손상). remap이 null id를 돌려주면 InvalidArgument다.
Result<void> ScanWireTextSlot(WireScan& state, Span<const uint8> slot) noexcept {
    if (state.text == nullptr && state.textVisit == nullptr) {
        return Result<void>::Success();
    }

    auto created = ArchiveReader::Create(slot, WalkLimits(slot.Size()));
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    ArchiveReader& reader = created.Value();
    auto value = ReadTextWire(reader);
    if (!value) {
        // 읽기 상한이 자리 크기라 길이 칸이 자리를 넘으면(CapacityExceeded) 곧 손상이다.
        const ErrorCode code = value.Error() == ErrorCode::CapacityExceeded
                                   ? ErrorCode::CorruptData
                                   : WalkError(value.Error());
        return Result<void>::Failure(code);
    }

    if (reader.Position() != slot.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (state.textVisit != nullptr) {
        const TextWireForm form = value.Value().form;
        if (form != TextWireForm::Localized && form != TextWireForm::CodeLiteral) {
            return Result<void>::Success();
        }

        ++state.visited;
        return state.textVisit(state.user, value.Value());
    }

    if (value.Value().form != TextWireForm::Localized) {
        return Result<void>::Success();
    }

    const Guid id = value.Value().textId;
    const Guid mapped = state.text(state.user, id);
    if (mapped == Guid{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!(mapped == id)) {
        // Localized 형식은 형태 byte 다음이 id 16 byte다(Serialization TextWire.h).
        uint8* at = state.writeBase + (slot.Data() - state.readBase) + TextWireIdOffset;
        StoreLittleEndian<uint64>(at, mapped.high);
        StoreLittleEndian<uint64>(at + sizeof(uint64), mapped.low);
        ++state.rewritten;
    }

    return Result<void>::Success();
}

// 원소·Map 값 자리 count개를 걷는다(keyWire가 0이 아니면 항목마다 키를 먼저 자른다 — Soft·Text
// 걷기면 키도 본다). 자를 수 없는 wire면 걸을 수 없는 자리로 세고 그 컨테이너를 멈춘다.
Result<void> ScanWireSlots(WireScan& state, ArchiveReader& reader, Span<const uint8> payload,
                           uint32 keyWire, uint32 valueWire, uint32 count, uint32 depth) noexcept {
    for (uint32 index = 0; index < count; ++index) {
        if (keyWire != 0) {
            auto key = SliceSlotValue(reader, payload, keyWire);
            if (!key) {
                if (key.Error() == ErrorCode::Unsupported) {
                    ++state.opaque;
                    return Result<void>::Success();
                }

                return Result<void>::Failure(WalkError(key.Error()));
            }

            if (WalksKeys(state)) {
                if (auto scanned = ScanWireValue(state, keyWire, key.Value(), depth); !scanned) {
                    return scanned;
                }
            }
        }

        auto value = SliceSlotValue(reader, payload, valueWire);
        if (!value) {
            if (value.Error() == ErrorCode::Unsupported) {
                ++state.opaque;
                return Result<void>::Success();
            }

            return Result<void>::Failure(WalkError(value.Error()));
        }

        // 자리 범위는 Record·InstancedStruct·PropertyBag이면 내용이라 필드 값 배치와 같다.
        if (auto scanned = ScanWireValue(state, valueWire, value.Value(), depth); !scanned) {
            return scanned;
        }
    }

    return Result<void>::Success();
}

// 필드 값 배치의 값 하나다.
Result<void> ScanWireValue(WireScan& state, uint32 wire, Span<const uint8> payload,
                           uint32 depth) noexcept {
    switch (static_cast<WireType>(wire)) {
    case WireType::U32:
        return ScanWireNumberSlot(state, payload);
    case WireType::SoftObjectReference:
        return ScanWireSoftSlot(state, payload);
    case WireType::Guid:
        return ScanWireGuidSlot(state, payload);
    case WireType::Bool:
    case WireType::U64:
    case WireType::I64:
    case WireType::F32:
    case WireType::F64:
    case WireType::String:
        return Result<void>::Success();
    case WireType::Text:
        return ScanWireTextSlot(state, payload);
    case WireType::Set:
        // Set 원소는 키라 숫자 걷기는 보지 않는다.
        if (!WalksKeys(state)) {
            return Result<void>::Success();
        }

        break;
    case WireType::Record:
        return ScanWireRecord(state, payload, depth);
    case WireType::InstancedStruct:
        return payload.IsEmpty() ? Result<void>::Success() : ScanWireRecord(state, payload, depth);
    case WireType::PropertyBag: {
        auto record = PropertyBagRecordOf(payload);
        if (!record) {
            return Result<void>::Failure(record.Error());
        }

        return record.Value().IsEmpty() ? Result<void>::Success()
                                        : ScanWireRecord(state, record.Value(), depth);
    }
    case WireType::RecordList:
    case WireType::Optional:
    case WireType::Map:
    case WireType::ValueArray:
        break;
    case WireType::Bytes:
        // 수동 codec 값일 수 있어 안을 볼 수 없다. struct Record는 들지 않는다.
        state.opaque += state.recordVisit == nullptr ? 1 : 0;
        return Result<void>::Success();
    default:
        // 모르는 tag는 안을 볼 수 없다.
        ++state.opaque;
        return Result<void>::Success();
    }

    auto created = ArchiveReader::Create(payload, WalkLimits(payload.Size()));
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    ArchiveReader& reader = created.Value();
    switch (static_cast<WireType>(wire)) {
    case WireType::RecordList: {
        auto count = reader.ReadU32();
        if (!count) {
            return Result<void>::Failure(WalkError(count.Error()));
        }

        return ScanWireSlots(state, reader, payload, 0, Wire(WireType::Record), count.Value(),
                             depth);
    }
    case WireType::Optional: {
        auto present = reader.ReadBool();
        if (!present) {
            return Result<void>::Failure(WalkError(present.Error()));
        }

        if (!present.Value()) {
            return Result<void>::Success();
        }

        auto inner = reader.ReadU32();
        if (!inner) {
            return Result<void>::Failure(WalkError(inner.Error()));
        }

        // Optional 내부 값은 길이 prefix 없이 남은 byte 전부다(필드 값 배치).
        return ScanWireValue(state, inner.Value(),
                             Span<const uint8>(payload.Data() + reader.Position(),
                                               payload.Size() - reader.Position()),
                             depth);
    }
    case WireType::Map: {
        auto keyWire = reader.ReadU32();
        auto valueWire = keyWire ? reader.ReadU32() : Result<uint32>::Failure(keyWire.Error());
        auto count = valueWire ? reader.ReadU32() : Result<uint32>::Failure(valueWire.Error());
        if (!count) {
            return Result<void>::Failure(WalkError(count.Error()));
        }

        // 키 wire 0은 손상이다(0은 "키 없음" 표지로 쓴다).
        if (keyWire.Value() == 0) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        return ScanWireSlots(state, reader, payload, keyWire.Value(), valueWire.Value(),
                             count.Value(), depth);
    }
    default: {
        // ValueArray·Set: 원소 wire tag + count + 원소들.
        auto elementWire = reader.ReadU32();
        auto count = elementWire ? reader.ReadU32() : Result<uint32>::Failure(elementWire.Error());
        if (!count) {
            return Result<void>::Failure(WalkError(count.Error()));
        }

        return ScanWireSlots(state, reader, payload, 0, elementWire.Value(), count.Value(), depth);
    }
    }
}

Result<void> ScanWireRecord(WireScan& state, Span<const uint8> record, uint32 depth) noexcept {
    if (depth > MaxStructDepth) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    auto opened = OpenWalk(state.scratch, record);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    if (state.record != nullptr) {
        auto header = ReadRecordHeader(record);
        if (!header) {
            return Result<void>::Failure(header.Error());
        }

        ++state.visited;
        const Span<uint8> writable(state.writeBase + (record.Data() - state.readBase),
                                   record.Size());
        if (auto visited = state.record(state.user, header.Value().schema, writable); !visited) {
            return visited;
        }
    }

    if (state.recordVisit != nullptr) {
        auto header = ReadRecordHeader(record);
        if (!header) {
            return Result<void>::Failure(header.Error());
        }

        ++state.visited;
        if (auto visited = state.recordVisit(state.user, header.Value().schema, record); !visited) {
            return visited;
        }
    }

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
        if (auto scanned = ScanWireValue(state, view.wireType, view.payload, depth + 1); !scanned) {
            return scanned;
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

namespace {

// RewriteRecordReferences·VisitRecordReferenceSlots의 걷기다(state를 준비한 뒤).
Result<void> WalkRecordReferences(ReferenceRewrite& state, TypeRegistry& types,
                                  Span<const uint8> bytes) noexcept {
    auto header = ReadRecordHeader(bytes);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    auto lease = AcquireRecordType(types, header.Value().schema);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const WalkSchema schema = lease.Value().Kind() == TypeKind::Struct
                                  ? WalkSchema{nullptr, lease.Value().Struct()}
                                  : WalkSchema{&lease.Value(), StructView{}};
    return RewriteSchemaRecord(state, schema, bytes, 0);
}

// RewriteUnitReferences·VisitUnitReferenceSlots의 걷기다(state를 준비한 뒤 — 경로 단계를 넣는다).
Result<void> WalkUnitReferences(ReferenceRewrite& state, const TypeLease& lease,
                                Span<const Guid> path, ReferenceUnitSlot slot, uint32 wireType,
                                Span<const uint8> bytes) noexcept {
    if (path.IsEmpty() || path.Size() > MaxPropertyPathSteps) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 경로를 스키마로 푼다(중간 단계는 struct 멤버로 내려간다).
    WalkSchema schema{&lease, StructView{}};
    for (usize step = 0;; ++step) {
        const usize index = schema.FieldIndex(path[step]);
        if (index == TypeLease::NoField) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        const FieldSchema& field = schema.Schema().fields[index];
        const StructView nested = schema.FieldStruct(index);
        PushStep(state, path[step]);
        if (step + 1 < path.Size()) {
            if (field.value.kind != ValueKind::Struct || nested.IsEmpty()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            schema = WalkSchema{nullptr, nested};
            continue;
        }

        return slot == ReferenceUnitSlot::Whole
                   ? RewriteFieldReferences(state, field, nested, wireType, bytes, 0)
                   : RewriteMapValueReferences(state, field, nested, wireType, bytes);
    }
}

// 자리 걷기 입구의 번호 콜백이다(바꾸지 않는다).
Result<uint32> KeepReferenceNumber(uint32 wire, void*) noexcept {
    return Result<uint32>::Success(wire);
}

} // namespace

Result<ReferenceRewriteResult> RewriteRecordReferences(Allocator& scratch, TypeRegistry& types,
                                                       Span<uint8> record, ReferenceNumberMap map,
                                                       void* user) noexcept {
    using Out = Result<ReferenceRewriteResult>;
    if (map == nullptr) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    ReferenceRewrite state(scratch, types, record.Data(), map, user);
    if (auto walked =
            WalkRecordReferences(state, types, Span<const uint8>(record.Data(), record.Size()));
        !walked) {
        return Out::Failure(walked.Error());
    }

    CommitReferences(state, record);
    return Out::Success(state.result);
}

Result<ReferenceRewriteResult> RewriteUnitReferences(Allocator& scratch, TypeRegistry& types,
                                                     const TypeLease& lease, Span<const Guid> path,
                                                     ReferenceUnitSlot slot, uint32 wireType,
                                                     Span<uint8> payload, ReferenceNumberMap map,
                                                     void* user) noexcept {
    using Out = Result<ReferenceRewriteResult>;
    if (map == nullptr) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    ReferenceRewrite state(scratch, types, payload.Data(), map, user);
    if (auto walked = WalkUnitReferences(state, lease, path, slot, wireType,
                                         Span<const uint8>(payload.Data(), payload.Size()));
        !walked) {
        return Out::Failure(walked.Error());
    }

    CommitReferences(state, payload);
    return Out::Success(state.result);
}

Result<ReferenceRewriteResult> VisitRecordReferenceSlots(Allocator& scratch, TypeRegistry& types,
                                                         Span<const uint8> record,
                                                         ReferenceSlotVisit visit,
                                                         void* user) noexcept {
    using Out = Result<ReferenceRewriteResult>;
    if (visit == nullptr) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    ReferenceRewrite state(scratch, types, record.Data(), &KeepReferenceNumber, nullptr);
    state.visit = visit;
    state.visitUser = user;
    if (auto walked = WalkRecordReferences(state, types, record); !walked) {
        return Out::Failure(walked.Error());
    }

    return Out::Success(state.result);
}

Result<ReferenceRewriteResult>
VisitUnitReferenceSlots(Allocator& scratch, TypeRegistry& types, const TypeLease& lease,
                        Span<const Guid> path, ReferenceUnitSlot slot, uint32 wireType,
                        Span<const uint8> payload, ReferenceSlotVisit visit, void* user) noexcept {
    using Out = Result<ReferenceRewriteResult>;
    if (visit == nullptr) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    ReferenceRewrite state(scratch, types, payload.Data(), &KeepReferenceNumber, nullptr);
    state.visit = visit;
    state.visitUser = user;
    if (auto walked = WalkUnitReferences(state, lease, path, slot, wireType, payload); !walked) {
        return Out::Failure(walked.Error());
    }

    return Out::Success(state.result);
}

Result<WireNumberScan> ScanWireNumbers(Allocator& scratch, uint32 wireType,
                                       Span<const uint8> payload, WireNumberVisit visit,
                                       void* user) noexcept {
    if (visit == nullptr) {
        return Result<WireNumberScan>::Failure(ErrorCode::InvalidArgument);
    }

    WireScan state{scratch};
    state.number = visit;
    state.user = user;
    if (auto scanned = ScanWireValue(state, wireType, payload, 0); !scanned) {
        return Result<WireNumberScan>::Failure(scanned.Error());
    }

    WireNumberScan result;
    result.numbers = state.visited;
    result.opaque = state.opaque;
    return Result<WireNumberScan>::Success(result);
}

Result<WireSoftScan> ScanWireSoftReferences(Allocator& scratch, uint32 wireType,
                                            Span<const uint8> payload, WireSoftVisit visit,
                                            void* user) noexcept {
    if (visit == nullptr) {
        return Result<WireSoftScan>::Failure(ErrorCode::InvalidArgument);
    }

    WireScan state{scratch};
    state.soft = visit;
    state.user = user;
    if (auto scanned = ScanWireValue(state, wireType, payload, 0); !scanned) {
        return Result<WireSoftScan>::Failure(scanned.Error());
    }

    WireSoftScan result;
    result.values = state.visited;
    result.opaque = state.opaque;
    return Result<WireSoftScan>::Success(result);
}

Result<WireGuidScan> ScanWireGuids(Allocator& scratch, uint32 wireType, Span<const uint8> payload,
                                   WireGuidVisit visit, void* user) noexcept {
    if (visit == nullptr) {
        return Result<WireGuidScan>::Failure(ErrorCode::InvalidArgument);
    }

    WireScan state{scratch};
    state.guid = visit;
    state.user = user;
    if (auto scanned = ScanWireValue(state, wireType, payload, 0); !scanned) {
        return Result<WireGuidScan>::Failure(scanned.Error());
    }

    WireGuidScan result;
    result.values = state.visited;
    result.opaque = state.opaque;
    return Result<WireGuidScan>::Success(result);
}

namespace {

// 다시 쓰기 걷기의 Soft 방문이다(바꾸기는 ScanWireSoftSlot이 한다 — 방문 자체는 할 일이 없다).
Result<void> IgnoreRewrittenSoftValue(AssetId, StringView, void*) noexcept {
    return Result<void>::Success();
}

} // namespace

Result<WireSoftRewrite> RewriteWireSoftReferences(Allocator& scratch, uint32 wireType,
                                                  Span<uint8> payload, WireSoftRemap remap,
                                                  void* user) noexcept {
    if (remap == nullptr) {
        return Result<WireSoftRewrite>::Failure(ErrorCode::InvalidArgument);
    }

    WireScan state{scratch};
    state.soft = &IgnoreRewrittenSoftValue;
    state.user = user;
    state.remap = remap;
    state.readBase = payload.Data();
    state.writeBase = payload.Data();
    const Span<const uint8> view(payload.Data(), payload.Size());
    if (auto scanned = ScanWireValue(state, wireType, view, 0); !scanned) {
        return Result<WireSoftRewrite>::Failure(scanned.Error());
    }

    WireSoftRewrite result;
    result.rewritten = state.rewritten;
    result.opaque = state.opaque;
    return Result<WireSoftRewrite>::Success(result);
}

Result<WireTextRewrite> RewriteWireTextIds(Allocator& scratch, uint32 wireType, Span<uint8> payload,
                                           WireTextRemap remap, void* user) noexcept {
    if (remap == nullptr) {
        return Result<WireTextRewrite>::Failure(ErrorCode::InvalidArgument);
    }

    WireScan state{scratch};
    state.text = remap;
    state.user = user;
    state.readBase = payload.Data();
    state.writeBase = payload.Data();
    const Span<const uint8> view(payload.Data(), payload.Size());
    if (auto scanned = ScanWireValue(state, wireType, view, 0); !scanned) {
        return Result<WireTextRewrite>::Failure(scanned.Error());
    }

    WireTextRewrite result;
    result.rewritten = state.rewritten;
    result.opaque = state.opaque;
    return Result<WireTextRewrite>::Success(result);
}

Result<WireRecordRewrite> RewriteWireRecords(Allocator& scratch, uint32 wireType,
                                             Span<uint8> payload, WireRecordVisit visit,
                                             void* user) noexcept {
    if (visit == nullptr) {
        return Result<WireRecordRewrite>::Failure(ErrorCode::InvalidArgument);
    }

    WireScan state{scratch};
    state.record = visit;
    state.user = user;
    state.readBase = payload.Data();
    state.writeBase = payload.Data();
    const Span<const uint8> view(payload.Data(), payload.Size());
    if (auto scanned = ScanWireValue(state, wireType, view, 0); !scanned) {
        return Result<WireRecordRewrite>::Failure(scanned.Error());
    }

    WireRecordRewrite result;
    result.visited = state.visited;
    result.opaque = state.opaque;
    return Result<WireRecordRewrite>::Success(result);
}

Result<WireRecordScan> ScanWireRecords(Allocator& scratch, uint32 wireType,
                                       Span<const uint8> payload, WireRecordScanVisit visit,
                                       void* user) noexcept {
    if (visit == nullptr) {
        return Result<WireRecordScan>::Failure(ErrorCode::InvalidArgument);
    }

    WireScan state{scratch};
    state.recordVisit = visit;
    state.user = user;
    if (auto scanned = ScanWireValue(state, wireType, payload, 0); !scanned) {
        return Result<WireRecordScan>::Failure(scanned.Error());
    }

    WireRecordScan result;
    result.visited = state.visited;
    result.opaque = state.opaque;
    return Result<WireRecordScan>::Success(result);
}

Result<WireTextScan> ScanWireTexts(Allocator& scratch, uint32 wireType, Span<const uint8> payload,
                                   WireTextVisit visit, void* user) noexcept {
    if (visit == nullptr) {
        return Result<WireTextScan>::Failure(ErrorCode::InvalidArgument);
    }

    WireScan state{scratch};
    state.textVisit = visit;
    state.user = user;
    if (auto scanned = ScanWireValue(state, wireType, payload, 0); !scanned) {
        return Result<WireTextScan>::Failure(scanned.Error());
    }

    WireTextScan result;
    result.visited = state.visited;
    result.opaque = state.opaque;
    return Result<WireTextScan>::Success(result);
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

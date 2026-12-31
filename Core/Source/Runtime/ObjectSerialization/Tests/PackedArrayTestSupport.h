#pragma once

#include <Core/Memory/SystemAllocator.h>
#include <Object/ConstructionContext.h>
#include <Object/ModuleRegistration.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ReflectionTestFixtures/ReflectionFixture.generated.h>
#include <Serialization/PackedRecordsReader.h>
#include <Serialization/PackedRecordsWriter.h>
#include <Serialization/RecordList.h>
#include <TestSupport/Test.h>

#include "GraphTestSupport.h"

// 묶음 배열(WireType::PackedRecords) 읽기 시험의 공용 타입과 도구다(Docs/Design/
// PackedStructArray.ko.md 7절). 같은 구성과 값을 묶음과 RecordList로 각각 저장해 읽은 결과를
// 견준다. GeneratedType 특수화는 생성 코드와 같은 모양으로 손으로 썼다.
namespace packed_array_fixture {

using namespace rocks;
using reflection_fixture::TextureGroup;

struct Plate {
    float width = 1.0f;
    float height = 2.0f;
};

// 숫자 잎 전부와 중첩 struct, 그리고 묶음에 담을 수 없는 멤버(label)를 함께 담는다. 지정할 수 없게
// 바뀐 struct도 저장된 묶음을 읽어야 한다.
struct Spot {
    explicit Spot(Allocator& allocator) noexcept : label(allocator) {
    }

    float x = 3.0f;
    double y = 4.0;
    bool on = true;
    uint32 count = 5;
    uint64 mask = 6;
    int64 offset = -7;
    int16 small = 8;
    TextureGroup group = TextureGroup::EightBitData;
    Plate plate;
    String label;
    uint32 scratch = 9;
    uint16 once = 10;
    uint32 note = 11;
};

struct Link {
    ObjectRef<Object> target;
    float weight = 1.0f;
};

struct Inner {
    explicit Inner(Allocator& allocator) noexcept : items(allocator) {
    }

    Array<Plate> items;
};

struct Holder final : Object {
    explicit Holder(Allocator& allocator) noexcept
        : spots(allocator), plates(allocator), links(allocator), inner(allocator),
          session(allocator) {
        ++Constructed;
    }

    void Trace(TraceVisitor& visitor) const noexcept {
        links.Trace(visitor);
    }

    static inline uint32 Constructed = 0;
    Array<Spot> spots;
    Array<Plate> plates;
    StructRefArray<Link> links;
    Inner inner;
    Plate fixed[2];
    // 복제하지 않는 배열이다.
    Array<Plate> session;
};

constexpr TypeId HolderId{0x50414b, 1};
constexpr TypeId PlateId{0x50414b, 2};
constexpr TypeId SpotId{0x50414b, 3};
constexpr TypeId LinkId{0x50414b, 4};
constexpr TypeId InnerId{0x50414b, 5};

constexpr Guid WidthId{0x504146, 1};
constexpr Guid HeightId{0x504146, 2};
constexpr Guid XId{0x504146, 3};
constexpr Guid YId{0x504146, 4};
constexpr Guid OnId{0x504146, 5};
constexpr Guid CountId{0x504146, 6};
constexpr Guid MaskId{0x504146, 7};
constexpr Guid OffsetId{0x504146, 8};
constexpr Guid SmallId{0x504146, 9};
constexpr Guid GroupId{0x504146, 10};
constexpr Guid PlateFieldId{0x504146, 11};
constexpr Guid LabelId{0x504146, 12};
constexpr Guid ScratchId{0x504146, 13};
constexpr Guid OnceId{0x504146, 14};
constexpr Guid NoteId{0x504146, 15};
constexpr Guid TargetId{0x504146, 16};
constexpr Guid WeightId{0x504146, 17};
constexpr Guid ItemsId{0x504146, 18};
constexpr Guid SpotsId{0x504146, 19};
constexpr Guid PlatesId{0x504146, 20};
constexpr Guid LinksId{0x504146, 21};
constexpr Guid InnerFieldId{0x504146, 22};
constexpr Guid FixedId{0x504146, 23};
constexpr Guid SessionId{0x504146, 24};
constexpr Guid UnknownId{0x504146, 99};

inline Span<const char> Chars(const char* text) noexcept {
    usize bytes = 0;
    while (text[bytes] != '\0') {
        ++bytes;
    }

    return Span<const char>(text, bytes);
}

inline FieldSchema Scalar(Guid id, const char* name, ValueKind kind, TypeId type = {},
                          FieldFlags flags = FieldFlags::None) noexcept {
    FieldSchema field;
    field.id = id;
    field.kind = kind == ValueKind::ObjectReference ? FieldKind::ObjectReference : FieldKind::Value;
    field.flags = static_cast<uint32>(flags);
    field.name = Chars(name);
    field.value = ValueType{kind, type};
    return field;
}

inline FieldSchema StructArray(Guid id, const char* name, TypeId type,
                               ValueKind container = ValueKind::Array,
                               uint32 maxElements = DefaultMaxElements,
                               FieldFlags flags = FieldFlags::None) noexcept {
    FieldSchema field;
    field.id = id;
    field.kind = FieldKind::Value;
    field.flags = static_cast<uint32>(flags);
    field.name = Chars(name);
    field.value = ValueType{container, {}};
    field.element = ValueType{ValueKind::Struct, type};
    field.maxElements = maxElements;
    return field;
}

// 키가 uint32이고 값이 struct인 Map 필드다.
inline FieldSchema StructMap(Guid id, const char* name, TypeId type,
                             FieldFlags flags = FieldFlags::None) noexcept {
    FieldSchema field = StructArray(id, name, type, ValueKind::Map, DefaultMaxElements, flags);
    field.key = ValueType{ValueKind::UInt32, {}};
    return field;
}

template <class S>
RuntimeStructOps MakeStructOps(Span<const RuntimeStructFieldOps> fields) noexcept {
    RuntimeStructOps ops = MakeRuntimeStructOps<S>();
    if (GeneratedType<S>::ContainsStrongReference) {
        ops.trace = [](const void* value, TraceVisitor& visitor) noexcept {
            GeneratedType<S>::Trace(*static_cast<const S*>(value), visitor);
        };
    }

    ops.fields = fields;
    return ops;
}

template <auto Member>
RuntimeFieldOps ClassCodecField(Guid id, const void* valueNative) noexcept {
    using O = typename detail::StructMemberPointer<decltype(Member)>::Owner;
    RuntimeFieldOps ops;
    ops.fieldId = id;
    ops.encode =
        +[](const RuntimeFieldOps&, ObjectRegistry* registry, const ObjectAccessContext& access,
            ObjectHandle object, ArchiveWriter& out, FieldEncodeContext& context) noexcept {
            return detail::EncodeGeneratedField<O>(registry, access, object, Member, out, context);
        };
    ops.decode = +[](const RuntimeFieldOps&, ConstructionContext* construction, ObjectHandle object,
                     const FieldView& field, FieldDecodeContext& context) noexcept {
        return detail::DecodeGeneratedField<O>(construction, object, Member, field, context);
    };
    ops.valueNativeType = valueNative;
    return ops;
}

} // namespace packed_array_fixture

namespace rocks {

template <>
struct GeneratedType<packed_array_fixture::Plate> {
    static constexpr bool ContainsStrongReference = false;
    static constexpr bool ContainsReferenceArray = false;

    static constexpr TypeId Id() noexcept {
        return packed_array_fixture::PlateId;
    }

    static const TypeSchema& Schema() noexcept {
        using namespace packed_array_fixture;
        static const FieldSchema fields[] = {Scalar(WidthId, "width", ValueKind::Float32),
                                             Scalar(HeightId, "height", ValueKind::Float32)};
        static const TypeSchema schema{Id(), 1, fields, {"Plate", 6}};
        return schema;
    }

    static void Trace(const packed_array_fixture::Plate&, TraceVisitor&) noexcept {
    }

    static RuntimeStructOps Ops() noexcept {
        using namespace packed_array_fixture;
        static const RuntimeStructFieldOps fields[] = {
            detail::StructFieldOps<Plate, &Plate::width>(WidthId),
            detail::StructFieldOps<Plate, &Plate::height>(HeightId)};
        return MakeStructOps<Plate>(fields);
    }
};

template <>
struct GeneratedType<packed_array_fixture::Spot> {
    static constexpr bool ContainsStrongReference = false;
    static constexpr bool ContainsReferenceArray = false;

    static constexpr TypeId Id() noexcept {
        return packed_array_fixture::SpotId;
    }

    static const TypeSchema& Schema() noexcept {
        using namespace packed_array_fixture;
        static const FieldSchema fields[] = {
            Scalar(XId, "x", ValueKind::Float32),
            Scalar(YId, "y", ValueKind::Float64),
            Scalar(OnId, "on", ValueKind::Bool),
            Scalar(CountId, "count", ValueKind::UInt32),
            Scalar(MaskId, "mask", ValueKind::UInt64),
            Scalar(OffsetId, "offset", ValueKind::Int64),
            Scalar(SmallId, "small", ValueKind::Int16),
            Scalar(GroupId, "group", ValueKind::Enum, TypeIdOf<TextureGroup>()),
            Scalar(PlateFieldId, "plate", ValueKind::Struct, PlateId),
            Scalar(LabelId, "label", ValueKind::Utf8String),
            Scalar(ScratchId, "scratch", ValueKind::UInt32, {}, FieldFlags::Transient),
            Scalar(OnceId, "once", ValueKind::UInt16, {}, FieldFlags::DuplicateTransient),
            Scalar(NoteId, "note", ValueKind::UInt32, {}, FieldFlags::EditorOnly)};
        static const TypeSchema schema{Id(), 1, fields, {"Spot", 4}};
        return schema;
    }

    static void Trace(const packed_array_fixture::Spot&, TraceVisitor&) noexcept {
    }

    static RuntimeStructOps Ops() noexcept {
        using namespace packed_array_fixture;
        static const RuntimeStructFieldOps fields[] = {
            detail::StructFieldOps<Spot, &Spot::x>(XId),
            detail::StructFieldOps<Spot, &Spot::y>(YId),
            detail::StructFieldOps<Spot, &Spot::on>(OnId),
            detail::StructFieldOps<Spot, &Spot::count>(CountId),
            detail::StructFieldOps<Spot, &Spot::mask>(MaskId),
            detail::StructFieldOps<Spot, &Spot::offset>(OffsetId),
            detail::StructFieldOps<Spot, &Spot::small>(SmallId),
            detail::StructFieldOps<Spot, &Spot::group>(GroupId),
            detail::StructFieldOps<Spot, &Spot::plate>(PlateFieldId),
            detail::StructFieldOps<Spot, &Spot::label>(LabelId),
            detail::StructFieldOps<Spot, &Spot::scratch>(ScratchId),
            detail::StructFieldOps<Spot, &Spot::once>(OnceId),
            detail::StructFieldOps<Spot, &Spot::note>(NoteId)};
        return MakeStructOps<Spot>(fields);
    }
};

template <>
struct GeneratedType<packed_array_fixture::Link> {
    static constexpr bool ContainsStrongReference = true;
    static constexpr bool ContainsReferenceArray = false;

    static constexpr TypeId Id() noexcept {
        return packed_array_fixture::LinkId;
    }

    static const TypeSchema& Schema() noexcept {
        using namespace packed_array_fixture;
        static const FieldSchema fields[] = {Scalar(TargetId, "target", ValueKind::ObjectReference),
                                             Scalar(WeightId, "weight", ValueKind::Float32)};
        static const TypeSchema schema{Id(), 1, fields, {"Link", 4}};
        return schema;
    }

    static void Trace(const packed_array_fixture::Link& value, TraceVisitor& visitor) noexcept {
        visitor.Visit(value.target);
    }

    static RuntimeStructOps Ops() noexcept {
        using namespace packed_array_fixture;
        static const RuntimeStructFieldOps fields[] = {
            detail::StructFieldOps<Link, &Link::target>(TargetId),
            detail::StructFieldOps<Link, &Link::weight>(WeightId)};
        return MakeStructOps<Link>(fields);
    }
};

template <>
struct GeneratedType<packed_array_fixture::Inner> {
    static constexpr bool ContainsStrongReference = false;
    static constexpr bool ContainsReferenceArray = false;

    static constexpr TypeId Id() noexcept {
        return packed_array_fixture::InnerId;
    }

    static const TypeSchema& Schema() noexcept {
        using namespace packed_array_fixture;
        static const FieldSchema fields[] = {StructArray(ItemsId, "items", PlateId)};
        static const TypeSchema schema{Id(), 1, fields, {"Inner", 5}};
        return schema;
    }

    static void Trace(const packed_array_fixture::Inner&, TraceVisitor&) noexcept {
    }

    static RuntimeStructOps Ops() noexcept {
        using namespace packed_array_fixture;
        static const RuntimeStructFieldOps fields[] = {
            detail::StructFieldOps<Inner, &Inner::items>(ItemsId)};
        return MakeStructOps<Inner>(fields);
    }
};

template <>
struct GeneratedType<packed_array_fixture::Holder> {
    static constexpr TypeId Id() noexcept {
        return packed_array_fixture::HolderId;
    }

    static const TypeSchema& Schema() noexcept {
        using namespace packed_array_fixture;
        static const FieldSchema fields[] = {
            StructArray(SpotsId, "spots", SpotId, ValueKind::Array, MaxArrayElements),
            StructArray(PlatesId, "plates", PlateId, ValueKind::Array, MaxArrayElements),
            StructArray(LinksId, "links", LinkId),
            Scalar(InnerFieldId, "inner", ValueKind::Struct, InnerId),
            StructArray(FixedId, "fixed", PlateId, ValueKind::StaticArray, 2),
            StructArray(SessionId, "session", PlateId, ValueKind::Array, DefaultMaxElements,
                        FieldFlags::DuplicateTransient)};
        static const TypeSchema schema{Id(), 1, fields, {"Holder", 6}};
        return schema;
    }

    static RuntimeTypeOps Ops() noexcept {
        using namespace packed_array_fixture;
        static const RuntimeFieldOps fields[] = {
            ClassCodecField<&Holder::spots>(SpotsId, NativeTypeKey<Spot>()),
            ClassCodecField<&Holder::plates>(PlatesId, NativeTypeKey<Plate>()),
            ClassCodecField<&Holder::links>(LinksId, NativeTypeKey<Link>()),
            ClassCodecField<&Holder::inner>(InnerFieldId, NativeTypeKey<Inner>()),
            ClassCodecField<&Holder::fixed>(FixedId, NativeTypeKey<Plate>()),
            ClassCodecField<&Holder::session>(SessionId, NativeTypeKey<Plate>())};
        auto ops = MakeRuntimeTypeOps<Holder>();
        ops.fields = fields;
        ops.completeFieldLayout = true;
        return ops;
    }
};

} // namespace rocks

namespace packed_array_fixture {

// 등록하는 struct의 버전, 이관 함수, 검증 hook을 바꾼다.
struct FixtureOptions {
    uint32 plateVersion = 1;
    RecordMigration plateMigrate = nullptr;
    uint32 spotVersion = 1;
    RecordMigration spotMigrate = nullptr;
    Result<void> (*validatePlate)(const void* value) noexcept = nullptr;
    Result<void> (*validateSpot)(const void* value) noexcept = nullptr;
};

// ReflectionTestFixtures 모듈의 타입을 모두 등록한다(TextureGroup이 든다).
bool RegisterReflectionFixtures(ModuleRegistration& registration) noexcept;

inline bool RegisterFixture(ModuleRegistration& registration,
                            const FixtureOptions& options) noexcept {
    if (!RegisterReflectionFixtures(registration)) {
        return false;
    }

    TypeSchema plate = GeneratedType<Plate>::Schema();
    plate.version = options.plateVersion;
    RuntimeStructOps plateOps = GeneratedType<Plate>::Ops();
    plateOps.migrate = options.plateMigrate;
    plateOps.validate = options.validatePlate;
    plateOps.validateTree = options.validatePlate;
    if (options.validatePlate != nullptr) {
        // hook struct의 등록은 복사도 요구한다.
        plateOps.copy = [](void* destination, const void* source, Allocator&) noexcept {
            *static_cast<Plate*>(destination) = *static_cast<const Plate*>(source);
            return Result<void>::Success();
        };
    }

    TypeSchema spot = GeneratedType<Spot>::Schema();
    spot.version = options.spotVersion;
    RuntimeStructOps spotOps = GeneratedType<Spot>::Ops();
    spotOps.migrate = options.spotMigrate;
    spotOps.validate = options.validateSpot;
    spotOps.validateTree = options.validateSpot;
    if (options.validateSpot != nullptr) {
        // 이 시험은 Spot 값을 복사하지 않는다.
        spotOps.copy = [](void*, const void*, Allocator&) noexcept {
            return Result<void>::Failure(ErrorCode::Unsupported);
        };
    }

    return registration.RegisterStructIfAbsent(plate, Move(plateOps)) &&
           registration.RegisterStructIfAbsent(spot, Move(spotOps)) &&
           registration.RegisterStructIfAbsent(GeneratedType<Link>::Schema(),
                                               GeneratedType<Link>::Ops()) &&
           registration.RegisterStructIfAbsent(GeneratedType<Inner>::Schema(),
                                               GeneratedType<Inner>::Ops()) &&
           registration.RegisterIfAbsent(GeneratedType<Holder>::Schema(),
                                         GeneratedType<Holder>::Ops());
}

// TypeRegistry 하나와 등록이다. 객체 Registry를 모두 Shutdown한 뒤 Close한다.
class Fixture {
public:
    explicit Fixture(Allocator& allocator, const FixtureOptions& options = {}) noexcept
        : types(allocator), registration(types, allocator) {
        ok = RegisterFixture(registration, options);
    }

    bool Close() noexcept {
        return registration.Unregister() && types.Shutdown();
    }

    TypeRegistry types;
    ModuleRegistration registration;
    bool ok = false;
};

// 진단을 기록한다(경로는 앞 네 단계).
class DiagnosticLog final : public FieldCodecHooks {
public:
    struct Entry {
        FieldDiagnosticKind kind = FieldDiagnosticKind::UnknownField;
        Guid field{};
        int64 value = 0;
        usize depth = 0;
        PathStep path[4] = {};
    };

    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
        if (count < 16) {
            Entry& entry = entries[count];
            entry.kind = diagnostic.kind;
            entry.field = diagnostic.field;
            entry.value = diagnostic.value;
            entry.depth = diagnostic.path.Size();
            for (usize step = 0; step < diagnostic.path.Size() && step < 4; ++step) {
                entry.path[step] = diagnostic.path[step];
            }
        }

        ++count;
        return Result<void>::Success();
    }

    Span<const TypeId> ObservedStructs() noexcept override {
        return observe;
    }

    Entry entries[16];
    usize count = 0;
    Span<const TypeId> observe{};
};

inline ArchiveLimits OpenLimits() noexcept {
    return {NumericLimits<usize>::Max(), NumericLimits<usize>::Max(), NumericLimits<uint64>::Max(),
            NumericLimits<uint64>::Max()};
}

// 구성과 원소 값을 쌓아 같은 배열을 묶음과 RecordList로 만든다. 단계가 하나라도 실패하면 ok가
// 거짓이다.
class PackedSample {
public:
    explicit PackedSample(Allocator& allocator) noexcept
        : layout(allocator), rows(allocator, OpenLimits()), allocator_(allocator) {
    }

    void Need(Result<void> step) noexcept {
        ok = ok && static_cast<bool>(step);
    }

    Array<uint8> Packed(uint32 count) noexcept {
        ArchiveWriter out(allocator_, OpenLimits());
        auto writer = PackedRecordsWriter::Begin(out, layout, count, NumericLimits<uint32>::Max(),
                                                 NumericLimits<usize>::Max());
        ok = ok && writer && out.WriteRaw(rows.View()) && writer.Value().End();
        return out.TakeBytes();
    }

    Array<uint8> Tagged(uint32 count) noexcept {
        const Array<uint8> packed = Packed(count);
        ArchiveWriter out(allocator_, OpenLimits());
        auto archive = ArchiveReader::Create(packed.View(), OpenLimits());
        if (!ok || !archive) {
            ok = false;
            return out.TakeBytes();
        }

        auto reader =
            PackedRecordsReader::Open(allocator_, Move(archive.Value()), MaxArrayElements);
        auto list = RecordListWriter::Begin(
            out, count,
            {MaxArrayElements, NumericLimits<usize>::Max(), NumericLimits<usize>::Max()});
        ok = reader && list;
        for (uint32 index = 0; ok && index < count; ++index) {
            ok = list.Value().BeginItem() && reader.Value().WriteItemRecord(index, out) &&
                 list.Value().EndItem();
        }

        ok = ok && list.Value().End();
        return out.TakeBytes();
    }

    PackedRecordLayout layout;
    ArchiveWriter rows;
    bool ok = true;

private:
    Allocator& allocator_;
};

// 배열 값 하나를 담은 Holder 그래프다. inner면 배열이 struct 필드(inner.items) 안에 있다.
inline Result<Array<uint8>> HolderGraph(Allocator& allocator, Guid field, WireType wire,
                                        Span<const uint8> payload, bool inner = false) noexcept {
    RecordBuilder holder(allocator, HolderId, 1, {OpenLimits(), 64});
    Result<void> added = Result<void>::Success();
    if (inner) {
        RecordBuilder nested(allocator, InnerId, 1, {OpenLimits(), 64});
        added = nested.AddField(ItemsId, static_cast<uint32>(wire), payload);
        auto built = nested.Build();
        if (!added || !built) {
            return Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
        }

        added = holder.AddField(InnerFieldId, static_cast<uint32>(WireType::Record),
                                built.Value().View());
    } else {
        added = holder.AddField(field, static_cast<uint32>(wire), payload);
    }

    auto record = holder.Build();
    if (!added || !record) {
        return Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
    }

    return test::graph::Single(allocator, HolderId, record.Value().View());
}

// 그래프를 새 Registry에 읽어 다시 저장한 byte다. 실패하면 읽기의 오류이고, 실패 뒤 객체가 남으면
// DependencyFailed다.
inline Result<Array<uint8>> LoadAndSave(Allocator& allocator, Fixture& fixture,
                                        Span<const uint8> graph,
                                        const ObjectGraphLoadOptions& options = {}) noexcept {
    ObjectRegistry objects(allocator, fixture.types, {0x50414b, 1});
    Result<Array<uint8>> result = Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
    {
        auto loaded = LoadObjectGraph(allocator, objects, fixture.types, objects.OwnerAccess(),
                                      graph, options);
        if (loaded) {
            result =
                SaveObjectGraph(allocator, objects, objects.OwnerAccess(), loaded.Value().Handle());
        } else {
            result = Result<Array<uint8>>::Failure(
                objects.Stats().liveObjects == 0 ? loaded.Error() : ErrorCode::DependencyFailed);
        }
    }

    if (!objects.Shutdown(objects.OwnerAccess())) {
        return Result<Array<uint8>>::Failure(ErrorCode::DependencyFailed);
    }

    return result;
}

// 두 결과가 같은 값이거나 같은 오류다.
inline bool SameOutcome(const Result<Array<uint8>>& left,
                        const Result<Array<uint8>>& right) noexcept {
    if (!left || !right) {
        return !left && !right && left.Error() == right.Error();
    }

    return test::graph::SameBytes(left.Value().View(), right.Value().View());
}

// 그래프를 읽어 root Holder를 check에 넘긴다.
template <class Check>
bool WithLoaded(Allocator& allocator, Fixture& fixture, Span<const uint8> graph,
                const ObjectGraphLoadOptions& options, Check&& check) noexcept {
    ObjectRegistry objects(allocator, fixture.types, {0x50414b, 2});
    bool passed = false;
    {
        auto loaded = LoadObjectGraph(allocator, objects, fixture.types, objects.OwnerAccess(),
                                      graph, options);
        if (loaded) {
            auto borrowed = objects.Resolve<Holder>(objects.OwnerAccess(), loaded.Value().Handle());
            if (borrowed) {
                auto value = borrowed.Value().Get();
                passed = value && check(*value.Value());
            }
        }
    }

    return objects.Shutdown(objects.OwnerAccess()) && passed;
}

} // namespace packed_array_fixture

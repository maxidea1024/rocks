#include <Base/InitializerList.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

#include "PackedArrayTestSupport.h"

// Packed를 지정할 수 있는 필드의 조건을 타입 등록이 지키는지 본다(Docs/Design/
// PackedStructArray.ko.md 2.2절). MetaCompiler를 거치지 않는 등록도 같은 규칙이다.
using namespace rocks;

namespace packed_array_registration_tests_file {

using namespace packed_array_fixture;

// GeneratedType를 특수화하므로 익명 namespace 밖에 둔다. 안에 두면 특수화가 이 파일 안의 것이 되어,
// 읽지 않는 형질 상수가 묶음 없는 빌드에서 -Wunused-const-variable에 걸린다.
struct Frame {
    Plate plate;
};

namespace {

struct PlateRack final : Object {
    explicit PlateRack(Allocator& allocator) noexcept : items(allocator) {
    }

    Array<Plate> items;
};

struct FrameRack final : Object {
    explicit FrameRack(Allocator& allocator) noexcept : items(allocator) {
    }

    Array<Frame> items;
};

// Packed를 달 수 없는 모양의 필드다.
struct SingleRack final : Object {
    Plate items;
};

struct FixedRack final : Object {
    Plate items[2];
};

struct TableRack final : Object {
    explicit TableRack(Allocator& allocator) noexcept : items(allocator) {
    }

    OrderedMap<uint32, Plate> items;
};

struct NumberRack final : Object {
    explicit NumberRack(Allocator& allocator) noexcept : items(allocator) {
    }

    Array<float> items;
};

constexpr TypeId FrameId{0x50524b, 1};
constexpr TypeId PlateRackId{0x50524b, 2};
constexpr TypeId FrameRackId{0x50524b, 3};
constexpr TypeId OtherRackId{0x50524b, 4};
constexpr Guid RackItemsId{0x505246, 1};
constexpr Guid FramePlateId{0x505246, 2};

} // namespace
} // namespace packed_array_registration_tests_file

namespace rocks {

template <>
struct GeneratedType<packed_array_registration_tests_file::Frame> {
    static constexpr bool ContainsStrongReference = false;
    static constexpr bool ContainsReferenceArray = false;

    static constexpr TypeId Id() noexcept {
        return packed_array_registration_tests_file::FrameId;
    }

    static const TypeSchema& Schema() noexcept {
        using namespace packed_array_registration_tests_file;
        static const FieldSchema fields[] = {
            Scalar(FramePlateId, "plate", ValueKind::Struct, PlateId)};
        static const TypeSchema schema{Id(), 1, fields, {"Frame", 5}};
        return schema;
    }

    static void Trace(const packed_array_registration_tests_file::Frame&, TraceVisitor&) noexcept {
    }

    static RuntimeStructOps Ops() noexcept {
        using namespace packed_array_registration_tests_file;
        static const RuntimeStructFieldOps fields[] = {
            detail::StructFieldOps<Frame, &Frame::plate>(FramePlateId)};
        return MakeStructOps<Frame>(fields);
    }
};

} // namespace rocks

namespace packed_array_registration_tests_file {
namespace {

constexpr ErrorCode Accepted = ErrorCode::AlreadyExists;

// 원소 Plate의 멤버를 plateFields로 바꿔 등록한 뒤, field를 가진 클래스의 등록 결과다. 앞 단계의
// 실패는 DependencyFailed다.
struct Case {
    Span<const FieldSchema> plateFields;
    Span<const RuntimeStructFieldOps> plateOps;
    FieldSchema field;
    // 참이면 원소가 Plate를 담은 Frame이다.
    bool nested = false;
};

// field 하나를 가진 클래스 Rack의 등록 결과다. 성공은 어떤 거부에도 쓰지 않는 값(Accepted)이다.
template <class Rack>
ErrorCode RegisterRack(ModuleRegistration& registration, TypeId id, const FieldSchema& field,
                       const void* element) noexcept {
    TypeSchema rack;
    rack.id = id;
    rack.fields = Span<const FieldSchema>(&field, 1);
    rack.name = Chars("Rack");
    const RuntimeFieldOps codec = ClassCodecField<&Rack::items>(RackItemsId, element);
    RuntimeTypeOps ops = MakeRuntimeTypeOps<Rack>();
    ops.fields = Span<const RuntimeFieldOps>(&codec, 1);
    ops.completeFieldLayout = true;
    auto registered = registration.RegisterIfAbsent(rack, Move(ops));
    return registered ? Accepted : registered.Error();
}

ErrorCode RegisterCase(Allocator& allocator, const Case& test) noexcept {
    TypeRegistry types(allocator);
    ErrorCode outcome = ErrorCode::DependencyFailed;
    {
        ModuleRegistration registration(types, allocator);
        TypeSchema plate = GeneratedType<Plate>::Schema();
        plate.fields = test.plateFields;
        const bool ready =
            RegisterReflectionFixtures(registration) &&
            registration.RegisterStructIfAbsent(plate, MakeStructOps<Plate>(test.plateOps)) &&
            registration.RegisterStructIfAbsent(GeneratedType<Frame>::Schema(),
                                                GeneratedType<Frame>::Ops());
        if (ready) {
            outcome = test.nested ? RegisterRack<FrameRack>(registration, FrameRackId, test.field,
                                                            NativeTypeKey<Frame>())
                                  : RegisterRack<PlateRack>(registration, PlateRackId, test.field,
                                                            NativeTypeKey<Plate>());
        }

        if (!registration.Unregister()) {
            return ErrorCode::DependencyFailed;
        }
    }

    return types.Shutdown() ? outcome : ErrorCode::DependencyFailed;
}

FieldSchema PackedField(TypeId element) noexcept {
    return StructArray(RackItemsId, "items", element, ValueKind::Array, DefaultMaxElements,
                       FieldFlags::Packed);
}

// 지정하지 않은 field는 등록되고, Packed를 더하면 거부되는지다.
template <class Rack>
bool RejectsOnlyPacked(Allocator& allocator, FieldSchema field, const void* element) noexcept {
    TypeRegistry types(allocator);
    bool rejected = false;
    {
        ModuleRegistration registration(types, allocator);
        const bool ready = RegisterReflectionFixtures(registration) &&
                           registration.RegisterStructIfAbsent(GeneratedType<Plate>::Schema(),
                                                               GeneratedType<Plate>::Ops());
        FieldSchema packed = field;
        packed.flags |= static_cast<uint32>(FieldFlags::Packed);
        rejected = ready &&
                   RegisterRack<Rack>(registration, OtherRackId, packed, element) ==
                       ErrorCode::InvalidArgument &&
                   RegisterRack<Rack>(registration, OtherRackId, field, element) == Accepted;
        rejected = registration.Unregister() && rejected;
    }

    return types.Shutdown() && rejected;
}

} // namespace

// 숫자만 담은 원소는 받고, 숫자가 아닌 멤버나 저장마다 빠질 수 있는 멤버가 있으면 안쪽 struct에
// 있어도 거부한다.
TEST(PackedArrayRegistration_ChecksEveryElementMember) {
    SystemAllocator allocator;
    const RuntimeStructFieldOps ops[] = {detail::StructFieldOps<Plate, &Plate::width>(WidthId),
                                         detail::StructFieldOps<Plate, &Plate::height>(HeightId)};
    auto outcome = [&](FieldSchema second, bool nested) noexcept {
        const FieldSchema fields[] = {Scalar(WidthId, "width", ValueKind::Float32), second};
        return RegisterCase(allocator,
                            {fields, ops, PackedField(nested ? FrameId : PlateId), nested});
    };
    for (bool nested : {false, true}) {
        for (ValueKind kind :
             {ValueKind::Bool, ValueKind::Int8, ValueKind::Int16, ValueKind::Int32,
              ValueKind::Int64, ValueKind::UInt8, ValueKind::UInt16, ValueKind::UInt32,
              ValueKind::UInt64, ValueKind::Float32, ValueKind::Float64}) {
            CHECK(outcome(Scalar(HeightId, "height", kind), nested) == Accepted);
        }

        for (ValueKind kind : {ValueKind::Guid, ValueKind::AssetId, ValueKind::Digest256,
                               ValueKind::Utf8String, ValueKind::Name, ValueKind::Text}) {
            CHECK(outcome(Scalar(HeightId, "height", kind), nested) == ErrorCode::InvalidArgument);
        }

        for (FieldFlags flag :
             {FieldFlags::Transient, FieldFlags::EditorOnly, FieldFlags::DuplicateTransient,
              FieldFlags::NonTryoutDuplicateTransient}) {
            CHECK(outcome(Scalar(HeightId, "height", ValueKind::Float32, {}, flag), nested) ==
                  ErrorCode::InvalidArgument);
        }

        // 저장 여부를 바꾸지 않는 플래그는 상관없다.
        CHECK(outcome(Scalar(HeightId, "height", ValueKind::Float32, {}, FieldFlags::ReadOnly),
                      nested) == Accepted);
        FieldSchema array = Scalar(HeightId, "height", ValueKind::Array);
        array.element = ValueType{ValueKind::Float32, {}};
        array.maxElements = 4;
        CHECK(outcome(array, nested) == ErrorCode::InvalidArgument);
    }
}

// 멤버가 없는 원소와 노드가 너무 많은 원소는 거부한다.
TEST(PackedArrayRegistration_ChecksTheLayoutSize) {
    SystemAllocator allocator;
    CHECK(RegisterCase(allocator, {{}, {}, PackedField(PlateId), false}) ==
          ErrorCode::InvalidArgument);

    Array<FieldSchema> fields(allocator);
    Array<RuntimeStructFieldOps> ops(allocator);
    Array<char> names(allocator);
    constexpr usize NameBytes = 5;
    REQUIRE(names.TryResize(MaxPackedRecordNodes * NameBytes));
    for (uint32 index = 0; index < MaxPackedRecordNodes; ++index) {
        char* name = names.Data() + index * NameBytes;
        uint32 rest = index;
        name[0] = 'f';
        for (usize digit = NameBytes - 1; digit > 0; --digit) {
            name[digit] = static_cast<char>('0' + rest % 10);
            rest /= 10;
        }

        const Guid id{0x505246, 100 + index};
        FieldSchema field = Scalar(id, "", ValueKind::Float32);
        field.name = Span<const char>(name, NameBytes);
        REQUIRE(fields.TryPushBack(field));
        REQUIRE(ops.TryPushBack(detail::StructFieldOps<Plate, &Plate::width>(id)));
    }

    // 원소 바로 아래 4,096개는 상한이고, Frame으로 감싸면 노드가 하나 더 있다.
    CHECK(RegisterCase(allocator, {fields.View(), ops.View(), PackedField(PlateId), false}) ==
          Accepted);
    CHECK(RegisterCase(allocator, {fields.View(), ops.View(), PackedField(FrameId), true}) ==
          ErrorCode::InvalidArgument);
}

// struct 원소의 가변 배열이 아닌 필드에는 지정할 수 없다. 지정만 빼면 모두 등록된다.
TEST(PackedArrayRegistration_AcceptsOnlyStructArrays) {
    SystemAllocator allocator;
    const void* const plate = NativeTypeKey<Plate>();
    CHECK(RejectsOnlyPacked<SingleRack>(
        allocator, Scalar(RackItemsId, "items", ValueKind::Struct, PlateId), plate));
    CHECK(RejectsOnlyPacked<FixedRack>(
        allocator, StructArray(RackItemsId, "items", PlateId, ValueKind::StaticArray, 2), plate));
    CHECK(RejectsOnlyPacked<TableRack>(allocator, StructMap(RackItemsId, "items", PlateId), plate));
    FieldSchema numbers = StructArray(RackItemsId, "items", {});
    numbers.element.kind = ValueKind::Float32;
    CHECK(RejectsOnlyPacked<NumberRack>(allocator, numbers, nullptr));
}

} // namespace packed_array_registration_tests_file

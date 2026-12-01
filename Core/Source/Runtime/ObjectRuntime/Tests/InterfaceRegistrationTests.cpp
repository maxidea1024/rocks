#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/Object.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// interface 등록 시험이다(Docs/Design/InterfaceReflection.ko.md IR-D3 — IF1a): 종류별 등록과
// 조회(AcquireValueType Interface·Acquire TypeMismatch), base interface 의존과 EditorOnly 상속,
// NativeOnly는 interface만, 거부 사례(칸·플래그·native 키·이름 공간·종류).
using namespace rocks;

namespace interface_registration_tests_file {

namespace {

struct IUsable {
    virtual void Use() noexcept = 0;

protected:
    ~IUsable() = default;
};

struct IReusable : IUsable {
protected:
    ~IReusable() = default;
};

struct IMarker {};

// 클래스 등록의 플래그 거부를 보는 최소 Object 타입이다.
struct PlainObject final : Object {
    void Trace(TraceVisitor&) const noexcept {
    }
};

constexpr TypeId UsableId{0x4946414345ULL, 1};
constexpr TypeId ReusableId{0x4946414345ULL, 2};
constexpr TypeId MarkerId{0x4946414345ULL, 3};

constexpr char UsableName[] = "IUsable";
constexpr char ReusableName[] = "IReusable";
constexpr char MarkerName[] = "IMarker";

TypeSchema InterfaceSchema(TypeId id, const char* name, usize nameSize, TypeId base = {},
                           uint32 flags = 0) noexcept {
    TypeSchema schema;
    schema.id = id;
    schema.name = {name, nameSize};
    schema.toolName = {name, nameSize};
    schema.baseType = base;
    schema.flags = flags;
    return schema;
}

template <class I>
RuntimeInterfaceOps InterfaceOps(const void* base = nullptr) noexcept {
    RuntimeInterfaceOps ops;
    ops.nativeType = NativeTypeKey<I>();
    ops.nativeBaseType = base;
    return ops;
}

} // namespace

// interface는 종류별로 등록하고 AcquireValueType(Interface)로 연다. 클래스 조회(Acquire)는
// TypeMismatch다. base interface는 의존으로 붙잡혀 그 Unregister는 Busy다.
TEST(InterfaceRegistration_RegistersAndAcquiresByKind) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        auto usable = types.RegisterInterface(
            InterfaceSchema(UsableId, UsableName, sizeof(UsableName) - 1), InterfaceOps<IUsable>());
        REQUIRE(usable);
        auto reusable = types.RegisterInterface(
            InterfaceSchema(ReusableId, ReusableName, sizeof(ReusableName) - 1, UsableId,
                            static_cast<uint32>(TypeFlags::NativeOnly)),
            InterfaceOps<IReusable>(NativeTypeKey<IUsable>()));
        REQUIRE(reusable);
        auto marker = types.RegisterInterface(
            InterfaceSchema(MarkerId, MarkerName, sizeof(MarkerName) - 1), InterfaceOps<IMarker>());
        REQUIRE(marker);

        {
            auto lease = types.AcquireValueType(ReusableId, TypeKind::Interface);
            REQUIRE(lease);
            CHECK(lease.Value().Kind() == TypeKind::Interface);
            CHECK(lease.Value().Schema().baseType == UsableId);
            CHECK(HasFlag(lease.Value().Schema().flags, TypeFlags::NativeOnly));
            CHECK(types.Acquire(ReusableId).Error() == ErrorCode::TypeMismatch);
            CHECK(types.AcquireValueType(ReusableId, TypeKind::Struct).Error() ==
                  ErrorCode::TypeMismatch);
        }

        CHECK(types.Unregister(usable.Value()).Error() == ErrorCode::Busy);
        REQUIRE(types.Unregister(reusable.Value()));
        REQUIRE(types.Unregister(usable.Value()));
        REQUIRE(types.Unregister(marker.Value()));
        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 거부: 칸이 비어 있지 않음·알 수 없는 플래그·native 키 없음·base 키 불일치·자기 base는
// InvalidArgument/TypeMismatch, 미등록 base는 NotFound, 같은 ID·native 키·도구 이름은
// AlreadyExists, base EditorOnly를 빠뜨리면 InvalidArgument, NativeOnly는 클래스에 쓸 수 없다.
TEST(InterfaceRegistration_Rejections) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        const TypeSchema usable = InterfaceSchema(UsableId, UsableName, sizeof(UsableName) - 1);

        TypeSchema withVersion = usable;
        withVersion.version = 0;
        CHECK(types.RegisterInterface(withVersion, InterfaceOps<IUsable>()).Error() ==
              ErrorCode::InvalidArgument);
        TypeSchema withFlag = usable;
        withFlag.flags = static_cast<uint32>(TypeFlags::Abstract);
        CHECK(types.RegisterInterface(withFlag, InterfaceOps<IUsable>()).Error() ==
              ErrorCode::InvalidArgument);
        TypeSchema withWithin = usable;
        withWithin.withinType = MarkerId;
        CHECK(types.RegisterInterface(withWithin, InterfaceOps<IUsable>()).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(types.RegisterInterface(usable, RuntimeInterfaceOps{}).Error() ==
              ErrorCode::InvalidArgument);
        TypeSchema self = usable;
        self.baseType = UsableId;
        CHECK(types.RegisterInterface(self, InterfaceOps<IUsable>(NativeTypeKey<IUsable>()))
                  .Error() == ErrorCode::InvalidArgument);
        const TypeSchema reusable =
            InterfaceSchema(ReusableId, ReusableName, sizeof(ReusableName) - 1, UsableId);
        CHECK(types.RegisterInterface(reusable, InterfaceOps<IReusable>()).Error() ==
              ErrorCode::InvalidArgument); // base가 있는데 base 키가 없다
        CHECK(types.RegisterInterface(reusable, InterfaceOps<IReusable>(NativeTypeKey<IUsable>()))
                  .Error() == ErrorCode::NotFound);

        auto base =
            types.RegisterInterface(InterfaceSchema(UsableId, UsableName, sizeof(UsableName) - 1,
                                                    {}, static_cast<uint32>(TypeFlags::EditorOnly)),
                                    InterfaceOps<IUsable>());
        REQUIRE(base);
        CHECK(types.RegisterInterface(reusable, InterfaceOps<IReusable>(NativeTypeKey<IMarker>()))
                  .Error() == ErrorCode::TypeMismatch);
        CHECK(types.RegisterInterface(reusable, InterfaceOps<IReusable>(NativeTypeKey<IUsable>()))
                  .Error() == ErrorCode::InvalidArgument); // EditorOnly 상속 빠짐
        CHECK(types.RegisterInterface(usable, InterfaceOps<IMarker>()).Error() ==
              ErrorCode::AlreadyExists); // 같은 ID
        CHECK(types
                  .RegisterInterface(InterfaceSchema(MarkerId, MarkerName, sizeof(MarkerName) - 1),
                                     InterfaceOps<IUsable>())
                  .Error() == ErrorCode::AlreadyExists); // 같은 native 키
        CHECK(types
                  .RegisterInterface(InterfaceSchema(MarkerId, UsableName, sizeof(UsableName) - 1),
                                     InterfaceOps<IMarker>())
                  .Error() == ErrorCode::AlreadyExists); // 같은 도구 이름

        // NativeOnly는 interface만 받는다(클래스 등록의 알 수 없는 플래그).
        TypeSchema classSchema;
        classSchema.id = MarkerId;
        classSchema.flags = static_cast<uint32>(TypeFlags::NativeOnly);
        CHECK(types.Register(classSchema, MakeRuntimeTypeOps<PlainObject>()).Error() ==
              ErrorCode::InvalidArgument);

        REQUIRE(types.Unregister(base.Value()));

        // NativeOnly도 상속된다(base NativeOnly 아래 NativeOnly가 아닌 파생은 InvalidArgument).
        auto nativeBase =
            types.RegisterInterface(InterfaceSchema(UsableId, UsableName, sizeof(UsableName) - 1,
                                                    {}, static_cast<uint32>(TypeFlags::NativeOnly)),
                                    InterfaceOps<IUsable>());
        REQUIRE(nativeBase);
        CHECK(types.RegisterInterface(reusable, InterfaceOps<IReusable>(NativeTypeKey<IUsable>()))
                  .Error() == ErrorCode::InvalidArgument);
        REQUIRE(types.Unregister(nativeBase.Value()));
        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 모듈 등록기: 처음은 등록하고(true), 같은 native interface가 이미 있으면 lease를 붙잡는다(false).
// 다른 native 키는 AlreadyExists다. 되돌리면 등록한 것만 해제한다.
TEST(InterfaceRegistration_ModuleRegistrationRegistersIfAbsent) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        const TypeSchema usable = InterfaceSchema(UsableId, UsableName, sizeof(UsableName) - 1);
        ModuleRegistration first(types, allocator);
        auto added = first.RegisterInterfaceIfAbsent(usable, InterfaceOps<IUsable>());
        REQUIRE(added);
        CHECK(added.Value());
        ModuleRegistration second(types, allocator);
        auto retained = second.RegisterInterfaceIfAbsent(usable, InterfaceOps<IUsable>());
        REQUIRE(retained);
        CHECK(!retained.Value());
        CHECK(second.RegisterInterfaceIfAbsent(usable, InterfaceOps<IMarker>()).Error() ==
              ErrorCode::AlreadyExists);
        REQUIRE(second.Unregister());
        REQUIRE(first.Unregister());
        CHECK(types.AcquireValueType(UsableId, TypeKind::Interface).Error() == ErrorCode::NotFound);
        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace interface_registration_tests_file

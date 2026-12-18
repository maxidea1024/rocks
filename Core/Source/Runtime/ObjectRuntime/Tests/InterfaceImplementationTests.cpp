#include <Core/Memory/SystemAllocator.h>
#include <Object/Interface.h>
#include <Object/Object.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// 클래스 interface 구현 표의 등록 검사 시험이다(Docs/Design/InterfaceReflection.ko.md IR-D5 —
// IF1b): 수동 스키마로 등록·조회·의존(interface Unregister Busy), 거부 사례마다(미등록 interface,
// interface가 아닌 타입, 플래그, 중복, offset 범위, slot 수, 조상 누락, EditorOnly, 상한, base 표
// 앞부분 불일치, interface 등록의 구현 표). 생성 코드 경로는 InterfaceCastTests가 본다.
using namespace rocks;

namespace interface_implementation_tests_file {

namespace {

struct IUsable {
    virtual int32 Use() noexcept = 0;

protected:
    ~IUsable() = default;
};

struct IReusable : IUsable {
protected:
    ~IReusable() = default;
};

struct IMarker {};

struct PlainObject final : Object {
    void Trace(TraceVisitor&) const noexcept {
    }
};

struct User : Object, IReusable {
    int32 Use() noexcept override {
        return 1;
    }

    void Trace(TraceVisitor&) const noexcept {
    }
};

struct UserChild final : User, IMarker {};

constexpr uint64 Domain = 0x494d504cULL;
constexpr TypeId UsableId{Domain, 1};
constexpr TypeId ReusableId{Domain, 2};
constexpr TypeId MarkerId{Domain, 3};
constexpr TypeId PlainId{Domain, 4};
constexpr TypeId UserId{Domain, 5};
constexpr TypeId ChildId{Domain, 6};
constexpr TypeId MissingId{Domain, 7};

constexpr char InterfaceName[] = "IFixture";

TypeSchema InterfaceSchema(TypeId id, TypeId base = {}, uint32 flags = 0) noexcept {
    TypeSchema schema;
    schema.id = id;
    schema.name = {InterfaceName, sizeof(InterfaceName) - 1};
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

TypeSchema ClassSchema(TypeId id, Span<const InterfaceImplSchema> interfaces, TypeId base = {},
                       uint32 flags = 0) noexcept {
    TypeSchema schema;
    schema.id = id;
    schema.baseType = base;
    schema.flags = flags;
    schema.interfaces = interfaces;
    return schema;
}

// 기본 등록(IUsable·IReusable·IMarker·PlainObject)의 token이다.
struct Basics {
    TypeRegistrationToken usable{};
    TypeRegistrationToken reusable{};
    TypeRegistrationToken marker{};
    TypeRegistrationToken plain{};
};

// 기본 타입을 등록한다. editorOnlyMarker면 IMarker가 EditorOnly다.
bool RegisterBasics(TypeRegistry& types, Basics& basics, bool editorOnlyMarker = false) noexcept {
    auto usable = types.RegisterInterface(InterfaceSchema(UsableId), InterfaceOps<IUsable>());
    auto reusable = types.RegisterInterface(InterfaceSchema(ReusableId, UsableId),
                                            InterfaceOps<IReusable>(NativeTypeKey<IUsable>()));
    auto marker = types.RegisterInterface(
        InterfaceSchema(MarkerId, {},
                        editorOnlyMarker ? static_cast<uint32>(TypeFlags::EditorOnly) : 0),
        InterfaceOps<IMarker>());
    auto plain = types.Register(ClassSchema(PlainId, {}), MakeRuntimeTypeOps<PlainObject>());
    if (!usable || !reusable || !marker || !plain) {
        return false;
    }

    basics = {usable.Value(), reusable.Value(), marker.Value(), plain.Value()};
    return true;
}

} // namespace

// 구현 표를 깊게 복사해 등록하고 FindInterface·Implements로 찾는다. 구현 클래스가 있는 동안
// interface Unregister는 Busy다(의존 계수).
TEST(InterfaceImplementation_RegistersAndFinds) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        Basics basics;
        REQUIRE(RegisterBasics(types, basics));
        const int32 usable = detail::InterfaceThisOffset<User, IUsable>();
        const int32 reusable = detail::InterfaceThisOffset<User, IReusable>();
        TypeRegistrationToken token{};
        {
            // 입력 배열은 등록 뒤 사라진다(깊은 복사).
            const InterfaceImplSchema table[] = {{UsableId, usable, {}, 0},
                                                 {ReusableId, reusable, {}, 0}};
            auto registered =
                types.Register(ClassSchema(UserId, table), MakeRuntimeTypeOps<User>());
            REQUIRE(registered);
            token = registered.Value();
        }

        {
            auto lease = types.Acquire(UserId);
            REQUIRE(lease);
            const InterfaceImplSchema* found = lease.Value().FindInterface(ReusableId);
            REQUIRE(found != nullptr);
            CHECK(found->interfaceType == ReusableId);
            CHECK(found->thisOffset == reusable);
            CHECK(lease.Value().Implements(UsableId));
            CHECK(!lease.Value().Implements(MarkerId));
            CHECK(lease.Value().FindInterface(MissingId) == nullptr);
        }

        CHECK(types.Unregister(basics.reusable).Error() == ErrorCode::Busy);
        REQUIRE(types.Unregister(token));
        REQUIRE(types.Unregister(basics.reusable));
        REQUIRE(types.Unregister(basics.usable));
        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 거부: 미등록 interface NotFound, interface가 아닌 타입 TypeMismatch, 플래그·0 slot ID·중복·offset
// 범위·slot 수·조상 누락·EditorOnly InvalidArgument, 상한 CapacityExceeded, interface 등록의 구현
// 표 InvalidArgument.
TEST(InterfaceImplementation_Rejections) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        Basics basics;
        REQUIRE(RegisterBasics(types, basics, true));
        const int32 usable = detail::InterfaceThisOffset<User, IUsable>();
        const int32 reusable = detail::InterfaceThisOffset<User, IReusable>();
        const auto reject = [&](Span<const InterfaceImplSchema> table, uint32 flags = 0) noexcept {
            auto registered =
                types.Register(ClassSchema(UserId, table, {}, flags), MakeRuntimeTypeOps<User>());
            return registered ? ErrorCode::None : registered.Error();
        };

        const InterfaceImplSchema missing[] = {{MissingId, usable, {}, 0}};
        CHECK(reject(missing) == ErrorCode::NotFound);
        const InterfaceImplSchema notInterface[] = {{PlainId, usable, {}, 0}};
        CHECK(reject(notInterface) == ErrorCode::TypeMismatch);
        // Sparks 구현 항목은 offset 0이고 외부 호출(invoke·overrides)이 있어야 한다(ScriptRuntime
        // 45장 e-D2 — User ops에는 없다). 모르는 flag bit도 거부한다.
        constexpr uint32 Scripted = static_cast<uint32>(InterfaceImplFlags::ScriptImplemented);
        const InterfaceImplSchema scripted[] = {{UsableId, usable, {}, Scripted}};
        CHECK(reject(scripted) == ErrorCode::InvalidArgument);
        const InterfaceImplSchema scriptedAtZero[] = {{UsableId, 0, {}, Scripted}};
        CHECK(reject(scriptedAtZero) == ErrorCode::InvalidArgument);
        const InterfaceImplSchema unknownFlag[] = {{UsableId, usable, {}, 1u << 1}};
        CHECK(reject(unknownFlag) == ErrorCode::InvalidArgument);
        const InterfaceImplSchema twice[] = {{UsableId, usable, {}, 0}, {UsableId, usable, {}, 0}};
        CHECK(reject(twice) == ErrorCode::InvalidArgument);
        const int32 size = static_cast<int32>(sizeof(User));
        const InterfaceImplSchema outside[] = {{UsableId, size, {}, 0}};
        CHECK(reject(outside) == ErrorCode::InvalidArgument);
        const InterfaceImplSchema below[] = {{UsableId, -size, {}, 0}};
        CHECK(reject(below) == ErrorCode::InvalidArgument);
        const Guid slot[] = {{Domain, 99}};
        const InterfaceImplSchema slotted[] = {{UsableId, usable, {slot, 1}, 0}};
        CHECK(reject(slotted) == ErrorCode::InvalidArgument); // 함수 없는 interface에 slot
        const Guid zeroSlot[] = {Guid{}};
        const InterfaceImplSchema zeroSlotted[] = {{UsableId, usable, {zeroSlot, 1}, 0}};
        CHECK(reject(zeroSlotted) == ErrorCode::InvalidArgument);
        const InterfaceImplSchema noAncestor[] = {{ReusableId, reusable, {}, 0}};
        CHECK(reject(noAncestor) == ErrorCode::InvalidArgument);
        const InterfaceImplSchema editorOnly[] = {{MarkerId, 0, {}, 0}};
        CHECK(reject(editorOnly) == ErrorCode::InvalidArgument);
        CHECK(reject(editorOnly, static_cast<uint32>(TypeFlags::EditorOnly)) == ErrorCode::None);

        InterfaceImplSchema many[MaxClassInterfaces + 1];
        for (usize index = 0; index < MaxClassInterfaces + 1; ++index) {
            many[index] = {TypeId{Domain + 1, index + 1}, 0, {}, 0};
        }

        TypeRegistry fresh(allocator);
        CHECK(fresh
                  .Register(ClassSchema(UserId, {many, MaxClassInterfaces + 1}),
                            MakeRuntimeTypeOps<User>())
                  .Error() == ErrorCode::CapacityExceeded);
        REQUIRE(fresh.Shutdown());
        REQUIRE(types.Shutdown());

        // interface 등록은 구현 표를 받지 않는다.
        const InterfaceImplSchema own[] = {{UsableId, 0, {}, 0}};
        TypeSchema interfaceWithTable = InterfaceSchema(MissingId);
        interfaceWithTable.interfaces = own;
        TypeRegistry other(allocator);
        CHECK(other.RegisterInterface(interfaceWithTable, InterfaceOps<IMarker>()).Error() ==
              ErrorCode::InvalidArgument);
        REQUIRE(other.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 파생 클래스의 구현 표는 base 표를 앞부분으로 그대로(interface·offset) 싣는다 — 빠지거나 offset이
// 다르면 TypeMismatch다.
TEST(InterfaceImplementation_DerivedKeepsBasePrefix) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        Basics basics;
        REQUIRE(RegisterBasics(types, basics));
        const InterfaceImplSchema baseTable[] = {
            {UsableId, detail::InterfaceThisOffset<User, IUsable>(), {}, 0},
            {ReusableId, detail::InterfaceThisOffset<User, IReusable>(), {}, 0}};
        auto base = types.Register(ClassSchema(UserId, baseTable), MakeRuntimeTypeOps<User>());
        REQUIRE(base);
        RuntimeTypeOps childOps = MakeRuntimeTypeOps<UserChild>();
        childOps.nativeBaseType = NativeTypeKey<User>();

        const InterfaceImplSchema dropped[] = {
            {MarkerId, detail::InterfaceThisOffset<UserChild, IMarker>(), {}, 0}};
        CHECK(types.Register(ClassSchema(ChildId, dropped, UserId), childOps).Error() ==
              ErrorCode::TypeMismatch);
        const InterfaceImplSchema shifted[] = {
            {UsableId, baseTable[0].thisOffset + 8, {}, 0},
            {ReusableId, baseTable[1].thisOffset, {}, 0},
            {MarkerId, detail::InterfaceThisOffset<UserChild, IMarker>(), {}, 0}};
        CHECK(types.Register(ClassSchema(ChildId, shifted, UserId), childOps).Error() ==
              ErrorCode::TypeMismatch);
        const InterfaceImplSchema kept[] = {
            baseTable[0],
            baseTable[1],
            {MarkerId, detail::InterfaceThisOffset<UserChild, IMarker>(), {}, 0}};
        auto child = types.Register(ClassSchema(ChildId, kept, UserId), childOps);
        REQUIRE(child);
        // 파생의 base 하위 객체 안 offset은 base와 같다(IR-D4).
        CHECK((detail::InterfaceThisOffset<UserChild, IUsable>() == baseTable[0].thisOffset));
        REQUIRE(types.Unregister(child.Value()));
        REQUIRE(types.Unregister(base.Value()));
        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace interface_implementation_tests_file

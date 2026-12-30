#include <ReflectionTestFixtures/InterfaceFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/Interface.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// interface 구현 표와 cast 시험이다(Docs/Design/InterfaceReflection.ko.md IF1b — IR-D4·IR-D6):
// 생성 코드의 펼친 표(base 클래스 표 상속·조상 interface 포함), 생성 offset이 실제 static_cast
// 주소 차와 같음(Object가 저장소 0 위치가 아닌 배치와 음수 offset, 표지 interface만 구현한
// 비다형 클래스), ObjectCast의 포인터·가상 호출·미구현 null·파괴 요청 뒤 접근 오류. 포인터 대조가
// 빈 base 배치 같은 ABI 차이를 잡으므로 모든 플랫폼 컴파일러에서 돈다.
using namespace rocks;
using reflection_fixture::IFixtureCounted;
using reflection_fixture::IFixtureMarked;
using reflection_fixture::IFixtureReusable;
using reflection_fixture::IFixtureUsable;
using reflection_fixture::InterfaceFree;
using reflection_fixture::InterfaceUser;
using reflection_fixture::InterfaceUserChild;
using reflection_fixture::MarkedOnly;

namespace interface_cast_tests_file {

namespace {

// 시험 하나의 Registry와 fixture 등록이다.
struct Fixture {
    explicit Fixture(Allocator& allocator) noexcept
        : types(allocator), registry(allocator, types, {0x49434153, 1}) {
    }

    bool Start() noexcept {
        return GeneratedType<IFixtureUsable>::Register(types) &&
               GeneratedType<IFixtureReusable>::Register(types) &&
               GeneratedType<IFixtureMarked>::Register(types) &&
               GeneratedType<IFixtureCounted>::Register(types) &&
               GeneratedType<InterfaceUser>::Register(types) &&
               GeneratedType<InterfaceUserChild>::Register(types) &&
               GeneratedType<MarkedOnly>::Register(types) &&
               GeneratedType<InterfaceFree>::Register(types);
    }

    template <class T>
    RootRef<T> Make() noexcept {
        auto created = registry.NewObject<T>(access, TypeIdOf<T>(), {}, {});
        return created ? Move(created.Value()) : RootRef<T>();
    }

    TypeRegistry types;
    ObjectRegistry registry;
    ObjectAccessContext access = registry.OwnerAccess();
};

// 리플렉션 interface 구현 클래스의 native 파생이다(Use를 다시 정의한다).
class NativeInterfaceUser final : public InterfaceUser {
    ROCKS_NATIVE_TYPE(NativeInterfaceUser, InterfaceUser, 0x2f8d4c61a07b3e95ull,
                      0xc4a19e7d5b2f0368ull)

public:
    static constexpr int32 UseStep = 100;

    int32 Use() noexcept override {
        uses += UseStep;
        return uses;
    }
};

// 두 포인터의 byte 차(to - from)다.
int64 Distance(const void* from, const void* to) noexcept {
    return static_cast<int64>(reinterpret_cast<uptr>(to)) -
           static_cast<int64>(reinterpret_cast<uptr>(from));
}

} // namespace

// 펼친 표: base 클래스 표 뒤에 자기 interface(조상 interface를 뿌리부터). 클래스가 아닌 lease와
// interface를 구현하지 않는 클래스는 항목이 없다.
TEST(InterfaceCast_FlattenedTables) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        auto user = fixture.types.Acquire(TypeIdOf<InterfaceUser>());
        REQUIRE(user);
        const Span<const InterfaceImplSchema> table = user.Value().Schema().interfaces;
        REQUIRE(table.Size() == 3);
        CHECK(table[0].interfaceType == TypeIdOf<IFixtureUsable>());
        CHECK(table[1].interfaceType == TypeIdOf<IFixtureReusable>());
        CHECK(table[2].interfaceType == TypeIdOf<IFixtureMarked>());
        CHECK(user.Value().Implements(TypeIdOf<IFixtureUsable>()));
        CHECK(!user.Value().Implements(TypeIdOf<IFixtureCounted>()));

        auto child = fixture.types.Acquire(TypeIdOf<InterfaceUserChild>());
        REQUIRE(child);
        const Span<const InterfaceImplSchema> derived = child.Value().Schema().interfaces;
        REQUIRE(derived.Size() == 4);
        for (usize index = 0; index < table.Size(); ++index) {
            CHECK(derived[index].interfaceType == table[index].interfaceType);
            CHECK(derived[index].thisOffset == table[index].thisOffset);
        }

        CHECK(derived[3].interfaceType == TypeIdOf<IFixtureCounted>());
        auto free = fixture.types.Acquire(TypeIdOf<InterfaceFree>());
        REQUIRE(free);
        CHECK(free.Value().Schema().interfaces.Size() == 0);
        CHECK(free.Value().FindInterface(TypeIdOf<IFixtureMarked>()) == nullptr);
        auto usable =
            fixture.types.AcquireValueType(TypeIdOf<IFixtureUsable>(), TypeKind::Interface);
        REQUIRE(usable);
        CHECK(usable.Value().FindInterface(TypeIdOf<IFixtureUsable>()) == nullptr);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 생성 offset은 실제 객체의 static_cast 주소 차와 같다. 다형 interface를 구현한 클래스는 vptr을
// 가진 base가 앞에 놓여 Object가 저장소 0 위치가 아니고 offset이 음수다. ObjectCast는 그 포인터를
// 주고 가상 호출이 구현에 닿는다.
TEST(InterfaceCast_OffsetsMatchStaticCast) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        RootRef<InterfaceUserChild> root = fixture.Make<InterfaceUserChild>();
        REQUIRE(root.Handle() != ObjectHandle{});
        auto borrow = fixture.registry.Resolve<InterfaceUserChild>(fixture.access, root.Handle());
        REQUIRE(borrow);
        auto object = borrow.Value().Get();
        REQUIRE(object);
        InterfaceUserChild* child = object.Value();
        const Object* base = child;
        auto lease = fixture.types.Acquire(TypeIdOf<InterfaceUserChild>());
        REQUIRE(lease);
        CHECK(lease.Value().ObjectOffset() != 0);

        const void* expected[] = {
            static_cast<IFixtureUsable*>(child), static_cast<IFixtureReusable*>(child),
            static_cast<IFixtureMarked*>(child), static_cast<IFixtureCounted*>(child)};
        const Span<const InterfaceImplSchema> table = lease.Value().Schema().interfaces;
        REQUIRE(table.Size() == 4);
        for (usize index = 0; index < table.Size(); ++index) {
            CHECK(table[index].thisOffset == Distance(base, expected[index]));
        }

        CHECK(table[0].thisOffset < 0);

        auto usable = ObjectCast<IFixtureUsable>(borrow.Value());
        REQUIRE(usable);
        CHECK(usable.Value() == expected[0]);
        CHECK(usable.Value()->Use() == 1);
        auto reusable = ObjectCast<IFixtureReusable>(borrow.Value());
        REQUIRE(reusable);
        CHECK(reusable.Value() == expected[1]);
        CHECK(reusable.Value()->Reuse() == 11);
        auto marked = ObjectCast<IFixtureMarked>(borrow.Value());
        REQUIRE(marked);
        CHECK(marked.Value() == expected[2]);

        // Object Borrow로도 실제 타입의 표에서 찾는다(파생이 더한 interface).
        auto general = fixture.registry.Resolve<Object>(fixture.access, root.Handle());
        REQUIRE(general);
        auto counted = ObjectCast<IFixtureCounted>(general.Value());
        REQUIRE(counted);
        CHECK(counted.Value() == expected[3]);
        CHECK(counted.Value()->Count() == 11);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 표지 interface만 구현한 비다형 클래스의 offset도 static_cast와 같고 0 이상이다. 구현하지 않은
// interface는 Success(nullptr)이고, 파괴 요청 뒤에는 Borrow::Get과 같이 접근 오류다.
TEST(InterfaceCast_MarkerUnimplementedAndDestroyed) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        RootRef<MarkedOnly> markedRoot = fixture.Make<MarkedOnly>();
        RootRef<InterfaceFree> freeRoot = fixture.Make<InterfaceFree>();
        RootRef<InterfaceUser> userRoot = fixture.Make<InterfaceUser>();
        REQUIRE(markedRoot.Handle() != ObjectHandle{});
        REQUIRE(freeRoot.Handle() != ObjectHandle{});
        REQUIRE(userRoot.Handle() != ObjectHandle{});

        auto markedBorrow =
            fixture.registry.Resolve<MarkedOnly>(fixture.access, markedRoot.Handle());
        REQUIRE(markedBorrow);
        auto markedObject = markedBorrow.Value().Get();
        REQUIRE(markedObject);
        auto marked = ObjectCast<IFixtureMarked>(markedBorrow.Value());
        REQUIRE(marked);
        CHECK(marked.Value() == static_cast<IFixtureMarked*>(markedObject.Value()));
        auto markedLease = fixture.types.Acquire(TypeIdOf<MarkedOnly>());
        REQUIRE(markedLease);
        const InterfaceImplSchema* entry =
            markedLease.Value().FindInterface(TypeIdOf<IFixtureMarked>());
        REQUIRE(entry != nullptr);
        CHECK(entry->thisOffset >= 0);
        CHECK(entry->thisOffset == Distance(static_cast<Object*>(markedObject.Value()),
                                            static_cast<IFixtureMarked*>(markedObject.Value())));

        auto freeBorrow =
            fixture.registry.Resolve<InterfaceFree>(fixture.access, freeRoot.Handle());
        REQUIRE(freeBorrow);
        auto none = ObjectCast<IFixtureMarked>(freeBorrow.Value());
        REQUIRE(none);
        CHECK(none.Value() == nullptr);

        auto userBorrow =
            fixture.registry.Resolve<InterfaceUser>(fixture.access, userRoot.Handle());
        REQUIRE(userBorrow);
        auto notCounted = ObjectCast<IFixtureCounted>(userBorrow.Value());
        REQUIRE(notCounted);
        CHECK(notCounted.Value() == nullptr);

        REQUIRE(fixture.registry.RequestDestroy(fixture.access, userRoot.Handle()));
        CHECK(!ObjectCast<IFixtureUsable>(userBorrow.Value()));
        CHECK(!userBorrow.Value().Get());

        // 빈 Borrow는 InvalidArgument다(Borrow::Get과 같다).
        Borrow<InterfaceUser> empty;
        CHECK(ObjectCast<IFixtureUsable>(empty).Error() == ErrorCode::InvalidArgument);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 리플렉션 클래스의 native 파생은 조상의 구현 표를 그대로 싣고(등록이 base 표를 앞부분으로
// 요구한다) ObjectCast가 파생 객체에서 interface를 찾아 파생 재정의를 부른다.
TEST(InterfaceCast_NativeDerivedInheritsTable) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        auto token = RegisterNativeClass<NativeInterfaceUser>(fixture.types);
        REQUIRE(token);
        auto base = fixture.types.Acquire(TypeIdOf<InterfaceUser>());
        auto lease = fixture.types.Acquire(NativeTypeIdOf<NativeInterfaceUser>());
        REQUIRE(base);
        REQUIRE(lease);
        const Span<const InterfaceImplSchema> table = lease.Value().Schema().interfaces;
        const Span<const InterfaceImplSchema> inherited = base.Value().Schema().interfaces;
        REQUIRE(table.Size() == inherited.Size());
        for (usize index = 0; index < table.Size(); ++index) {
            CHECK(table[index].interfaceType == inherited[index].interfaceType);
            CHECK(table[index].thisOffset == inherited[index].thisOffset);
        }

        {
            auto created = fixture.registry.NewObject<NativeInterfaceUser>(
                fixture.access, NativeTypeIdOf<NativeInterfaceUser>(), {}, {});
            REQUIRE(created);
            RootRef<NativeInterfaceUser> root = Move(created.Value());
            auto borrow = fixture.registry.Resolve<Object>(fixture.access, root.Handle());
            REQUIRE(borrow);
            auto typed =
                fixture.registry.Resolve<NativeInterfaceUser>(fixture.access, root.Handle());
            REQUIRE(typed);
            auto object = typed.Value().Get();
            REQUIRE(object);
            auto usable = ObjectCast<IFixtureUsable>(borrow.Value());
            REQUIRE(usable);
            CHECK(usable.Value() == static_cast<IFixtureUsable*>(object.Value()));
            CHECK(usable.Value()->Use() == NativeInterfaceUser::UseStep);
        }

        // 등록은 fixture의 TypeRegistry와 함께 사라진다(객체 저장소가 아직 형식을 쥔다).
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace interface_cast_tests_file

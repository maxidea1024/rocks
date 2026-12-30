#include <ReflectionTestFixtures/SubobjectFixture.generated.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/SubobjectDefaultsContext.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// 선언 subobject 생성 시험이다(Docs/Design/Prefab 10.3·10.8절 PF1b): ConstructionContext::
// CreateDeclaredSubobjects가 표 순서로 만들고(Outer = 소유 객체, 이름 = 필드 도구 이름, 생성 출처
// ClassSubobject) 소유 필드·소유 목록·Root·부착 부모를 배선하며 base 사슬의 기본값 덮기를 가장 먼
// base부터 부르는지, 생성자는 subobject를 만들지 않는지, 인스턴스마다 따로 만드는지, 실패가 전부
// 되돌려지는지다.
using namespace rocks;
using reflection_fixture::SubobjectFailingOwner;
using reflection_fixture::SubobjectOwner;
using reflection_fixture::SubobjectOwnerChild;
using reflection_fixture::SubobjectPart;
using reflection_fixture::SubobjectScenePart;

namespace declared_subobject_tests_file {

namespace {

struct Fixture {
    explicit Fixture(Allocator& allocator) noexcept
        : allocator(allocator), types(allocator), registry(allocator, types, {0x53554230, 1}) {
    }

    bool Start() noexcept {
        access = registry.OwnerAccess();
        return GeneratedType<SubobjectPart>::Register(types) &&
               GeneratedType<SubobjectScenePart>::Register(types) &&
               GeneratedType<SubobjectOwner>::Register(types) &&
               GeneratedType<SubobjectOwnerChild>::Register(types) &&
               GeneratedType<SubobjectFailingOwner>::Register(types);
    }

    // T 소유 객체와 그 선언 subobject를 한 트랜잭션에서 만들어 공개한다.
    template <class T>
    RootRef<Object> Spawn(usize* made = nullptr) noexcept {
        ConstructionContext transaction(registry, access);
        auto owner = transaction.Create<T>(TypeIdOf<T>());
        if (!owner) {
            return {};
        }

        ObjectHandle parts[MaxClassSubobjects];
        auto created = transaction.CreateDeclaredSubobjects(owner.Value(), parts);
        if (!created) {
            return {};
        }

        if (made != nullptr) {
            *made = created.Value();
        }

        auto committed = transaction.Commit();
        return committed ? Move(committed.Value()) : RootRef<Object>();
    }

    int32 CountOf(ObjectHandle handle) noexcept {
        auto part = registry.Resolve<SubobjectPart>(access, handle);
        return part ? part.Value().Get().Value()->count : -1;
    }

    ObjectHandle ParentOf(ObjectHandle handle) noexcept {
        auto part = registry.Resolve<SubobjectScenePart>(access, handle);
        return part ? part.Value().Get().Value()->parent.Handle() : ObjectHandle{};
    }

    bool NameIs(ObjectHandle handle, StringView expected) noexcept {
        String name(allocator);
        return registry.GetName(access, handle, name) && name.View() == expected;
    }

    Allocator& allocator;
    TypeRegistry types;
    ObjectRegistry registry;
    ObjectAccessContext access;
};

} // namespace

TEST(DefaultSubobject_CreatedByInstancingNotConstructor) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    // 생성자만 실행한 소유 객체에는 subobject가 없다(생성자는 다른 객체를 만들지 않는다 — RCM
    // 59행).
    auto plain = fixture.registry.NewObject<SubobjectOwner>(fixture.access,
                                                            TypeIdOf<SubobjectOwner>(), {}, {});
    REQUIRE(plain);
    auto bare = fixture.registry.Resolve<SubobjectOwner>(fixture.access, plain.Value().Handle());
    REQUIRE(bare);
    CHECK(bare.Value().Get().Value()->parts.Size() == 0);
    CHECK(bare.Value().Get().Value()->Body().IsNull());
}

TEST(DefaultSubobject_TableReferencesResolve) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    usize made = 0;
    RootRef<Object> owner = fixture.Spawn<SubobjectOwner>(&made);
    REQUIRE(!owner.Handle().IsNull());
    CHECK(made == 3);
    auto view = fixture.registry.Resolve<SubobjectOwner>(fixture.access, owner.Handle());
    REQUIRE(view);
    const SubobjectOwner& value = *view.Value().Get().Value();
    const ObjectHandle body = value.Body();
    const ObjectHandle arm = value.Arm();
    const ObjectHandle plain = value.Plain();
    // 소유 목록은 표 순서, Root 필드는 Root subobject, arm은 body에 붙고 body·plain은 붙지 않는다.
    REQUIRE(value.parts.Size() == 3);
    CHECK(value.parts[0] == body && value.parts[1] == arm && value.parts[2] == plain);
    CHECK(value.root.Handle() == body);
    CHECK(fixture.ParentOf(arm) == body);
    CHECK(fixture.ParentOf(body).IsNull());
    // Outer = 소유 객체, 이름 = 필드 도구 이름, 생성 출처.
    for (const ObjectHandle part : {body, arm, plain}) {
        auto outer = fixture.registry.GetOuter(fixture.access, part);
        CHECK(outer && outer.Value() == owner.Handle());
        auto origin = fixture.registry.GetOrigin(fixture.access, part);
        CHECK(origin && origin.Value() == ObjectOrigin::ClassSubobject);
    }

    CHECK(fixture.NameIs(body, "body"));
    CHECK(fixture.NameIs(arm, "arm"));
    CHECK(fixture.NameIs(plain, "plain"));
    auto ownerOrigin = fixture.registry.GetOrigin(fixture.access, owner.Handle());
    CHECK(ownerOrigin && ownerOrigin.Value() == ObjectOrigin::Default);
    // 기본값 덮기(base hook).
    CHECK(fixture.CountOf(body) == 1);
    CHECK(fixture.CountOf(arm) == 2);
    CHECK(fixture.CountOf(plain) == 0);
}

TEST(DefaultSubobject_DerivedClassOverridesInheritedDefaults) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    usize made = 0;
    RootRef<Object> owner = fixture.Spawn<SubobjectOwnerChild>(&made);
    REQUIRE(!owner.Handle().IsNull());
    CHECK(made == 4);
    auto view = fixture.registry.Resolve<SubobjectOwnerChild>(fixture.access, owner.Handle());
    REQUIRE(view);
    const SubobjectOwnerChild& value = *view.Value().Get().Value();
    REQUIRE(value.parts.Size() == 4);
    CHECK(value.parts[3] == value.Hand());
    // hand는 Name="hand"가 객체 이름이고 Root에 붙는다.
    CHECK(fixture.NameIs(value.Hand(), "hand"));
    CHECK(fixture.ParentOf(value.Hand()) == value.Body());
    // base hook 뒤 파생 hook: body는 base 값, arm은 파생이 덮은 값, hand는 파생 값.
    CHECK(fixture.CountOf(value.Body()) == 1);
    CHECK(fixture.CountOf(value.Arm()) == 20);
    CHECK(fixture.CountOf(value.Hand()) == 3);
}

TEST(DefaultSubobject_NoSharedMutableComponent) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<Object> first = fixture.Spawn<SubobjectOwner>();
    RootRef<Object> second = fixture.Spawn<SubobjectOwner>();
    REQUIRE(!first.Handle().IsNull() && !second.Handle().IsNull());
    ObjectHandle firstBody;
    ObjectHandle secondBody;
    {
        auto a = fixture.registry.Resolve<SubobjectOwner>(fixture.access, first.Handle());
        auto b = fixture.registry.Resolve<SubobjectOwner>(fixture.access, second.Handle());
        REQUIRE(a && b);
        firstBody = a.Value().Get().Value()->Body();
        secondBody = b.Value().Get().Value()->Body();
    }

    CHECK(firstBody != secondBody);
    // 한 인스턴스의 값을 바꿔도 다른 인스턴스는 그대로다.
    {
        auto part = fixture.registry.ResolveForWrite<SubobjectPart>(fixture.access, firstBody);
        REQUIRE(part);
        part.Value().Get().Value()->count = 99;
    }

    CHECK(fixture.CountOf(secondBody) == 1);
}

TEST(DefaultSubobject_FailureRollsBackEverything) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const auto existing = [&]() noexcept {
        const ObjectStats stats = fixture.registry.Stats();
        return stats.liveObjects + stats.reservedObjects;
    };
    const uint32 before = existing();

    // 결과 칸이 모자라면 InvalidArgument이고 트랜잭션이 그 오류로 고정된다.
    {
        ConstructionContext transaction(fixture.registry, fixture.access);
        auto owner = transaction.Create<SubobjectOwner>(TypeIdOf<SubobjectOwner>());
        REQUIRE(owner);
        ObjectHandle few[2];
        auto created = transaction.CreateDeclaredSubobjects(owner.Value(), few);
        CHECK(!created && created.Error() == ErrorCode::InvalidArgument);
        CHECK(!transaction.Commit());
    }

    // 표 이름과 같은 이름의 객체가 먼저 있으면 Create가 AlreadyExists로 실패하고 전부 되돌린다.
    {
        ConstructionContext transaction(fixture.registry, fixture.access);
        auto owner = transaction.Create<SubobjectOwner>(TypeIdOf<SubobjectOwner>());
        REQUIRE(owner);
        REQUIRE(transaction.Create<SubobjectPart>(TypeIdOf<SubobjectPart>(), owner.Value(), "arm"));
        ObjectHandle parts[MaxClassSubobjects];
        auto created = transaction.CreateDeclaredSubobjects(owner.Value(), parts);
        CHECK(!created && created.Error() == ErrorCode::AlreadyExists);
        CHECK(!transaction.Commit());
    }

    // 같은 소유 객체에 두 번 부르면(목록이 이미 차 있다) InvalidArgument다.
    {
        ConstructionContext transaction(fixture.registry, fixture.access);
        auto owner = transaction.Create<SubobjectOwner>(TypeIdOf<SubobjectOwner>());
        REQUIRE(owner);
        ObjectHandle parts[MaxClassSubobjects];
        REQUIRE(transaction.CreateDeclaredSubobjects(owner.Value(), parts));
        auto again = transaction.CreateDeclaredSubobjects(owner.Value(), parts);
        CHECK(!again && again.Error() == ErrorCode::InvalidArgument);
        CHECK(!transaction.Commit());
    }

    // 기본값 덮기 hook의 실패는 그 오류로 트랜잭션을 고정한다(base hook은 이미 돌았어도 전부
    // 되돌린다).
    {
        ConstructionContext transaction(fixture.registry, fixture.access);
        auto owner = transaction.Create<SubobjectFailingOwner>(TypeIdOf<SubobjectFailingOwner>());
        REQUIRE(owner);
        ObjectHandle parts[MaxClassSubobjects];
        auto created = transaction.CreateDeclaredSubobjects(owner.Value(), parts);
        CHECK(!created && created.Error() == ErrorCode::Unsupported);
        CHECK(!transaction.Commit());
    }

    CHECK(existing() == before);
}

TEST(DefaultSubobject_DefaultsContextRecordMode) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    // 기록 모드(Registry 밖 임시 인스턴스 — subobject 기본값 레코드, PF1c): 같은 hook이 임시
    // subobject에 값을 준다. 소유 필드는 비어 있어도 주소 대조로 항목을 고른다.
    auto lease = fixture.types.Acquire(TypeIdOf<SubobjectOwner>());
    REQUIRE(lease);
    SubobjectOwner owner(allocator);
    SubobjectScenePart body;
    SubobjectScenePart arm;
    SubobjectPart plain;
    Object* const parts[] = {&body, &arm, &plain};
    SubobjectDefaultsContext context(owner, lease.Value(), parts);
    CHECK(SubobjectOwner::InitSubobjectDefaults(context));
    CHECK(body.count == 1 && arm.count == 2 && plain.count == 0);
    // subobject가 아닌 ObjectRef 필드는 InvalidArgument이고 fn을 부르지 않는다.
    bool called = false;
    auto rejected = context.With(&SubobjectOwner::root, [&](SubobjectScenePart&) noexcept {
        called = true;
        return Result<void>::Success();
    });
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument && !called);
}

// staged 소유 목록 붙이기(Docs/Design/Prefab 13.5절 PF4b — ConstructionContext::
// AppendToSubobjectList): 끝에 붙이고, 목록 지정자 없음·item null·Outer 다름·이미 있음은
// InvalidArgument, 원소 형식 다름은 TypeMismatch이며 오류는 트랜잭션을 고정한다(Commit 실패).
TEST(ConstructContext_AppendToSubobjectList) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    {
        ConstructionContext transaction(fixture.registry, fixture.access);
        auto owner = transaction.Create<SubobjectOwner>(TypeIdOf<SubobjectOwner>());
        REQUIRE(owner);
        ObjectHandle parts[MaxClassSubobjects];
        REQUIRE(transaction.CreateDeclaredSubobjects(owner.Value(), parts));
        auto extra =
            transaction.Create<SubobjectPart>(TypeIdOf<SubobjectPart>(), owner.Value(), "extra");
        REQUIRE(extra);
        REQUIRE(transaction.AppendToSubobjectList(owner.Value(), extra.Value()));
        auto committed = transaction.Commit();
        REQUIRE(committed);
        auto view =
            fixture.registry.Resolve<SubobjectOwner>(fixture.access, committed.Value().Handle());
        REQUIRE(view);
        const SubobjectOwner& value = *view.Value().Get().Value();
        REQUIRE(value.parts.Size() == 4);
        CHECK(value.parts[3] == extra.Value() && value.parts[0] == value.Body());
    }

    // 실패 경우마다 새 트랜잭션: 오류 코드를 돌려주고 그 뒤 Commit이 실패하는지 본다.
    enum class Case : uint8 {
        NoList,
        NullItem,
        OtherOuter,
        WrongType,
        Duplicate,
        Foreign
    };
    auto attempt = [&](Case which) noexcept {
        ConstructionContext transaction(fixture.registry, fixture.access);
        auto owner = transaction.Create<SubobjectOwner>(TypeIdOf<SubobjectOwner>());
        ObjectHandle parts[MaxClassSubobjects];
        if (!owner || !transaction.CreateDeclaredSubobjects(owner.Value(), parts)) {
            return ErrorCode::OutOfMemory;
        }

        ObjectHandle target = owner.Value();
        ObjectHandle item{};
        switch (which) {
        case Case::NoList: {
            // SubobjectPart에는 소유 목록 지정자가 없다.
            target = parts[2];
            auto inner = transaction.Create<SubobjectPart>(TypeIdOf<SubobjectPart>(), target, "x");
            item = inner ? inner.Value() : ObjectHandle{};
            break;
        }
        case Case::NullItem:
            break;
        case Case::OtherOuter: {
            auto inner =
                transaction.Create<SubobjectPart>(TypeIdOf<SubobjectPart>(), parts[0], "deep");
            item = inner ? inner.Value() : ObjectHandle{};
            break;
        }
        case Case::WrongType: {
            auto inner = transaction.Create<SubobjectOwner>(TypeIdOf<SubobjectOwner>(),
                                                            owner.Value(), "wrong");
            item = inner ? inner.Value() : ObjectHandle{};
            break;
        }
        case Case::Duplicate:
            item = parts[1];
            break;
        case Case::Foreign:
            break;
        }

        // 다른 트랜잭션의 공개 전 객체는 StaleHandle이다(Outer를 읽기 전에 거부한다).
        ConstructionContext other(fixture.registry, fixture.access);
        if (which == Case::Foreign) {
            auto foreign = other.Create<SubobjectPart>(TypeIdOf<SubobjectPart>());
            item = foreign ? foreign.Value() : ObjectHandle{};
        }

        if (which != Case::NullItem && item.IsNull()) {
            return ErrorCode::OutOfMemory;
        }

        auto appended = transaction.AppendToSubobjectList(target, item);
        const ErrorCode error = appended ? ErrorCode::None : appended.Error();
        other.Rollback();
        // 오류는 트랜잭션을 그 오류로 고정한다.
        auto state = transaction.CheckOpen();
        if (state || state.Error() != error) {
            return ErrorCode::None;
        }

        transaction.Rollback();
        return error;
    };
    CHECK(attempt(Case::NoList) == ErrorCode::InvalidArgument);
    CHECK(attempt(Case::NullItem) == ErrorCode::InvalidArgument);
    CHECK(attempt(Case::OtherOuter) == ErrorCode::InvalidArgument);
    CHECK(attempt(Case::WrongType) == ErrorCode::TypeMismatch);
    CHECK(attempt(Case::Duplicate) == ErrorCode::InvalidArgument);
    CHECK(attempt(Case::Foreign) == ErrorCode::StaleHandle);
}

// 되살리기와 선언 subobject 출처(Docs/Design/Prefab 14.2·14.4절): PrefabNode로 만든 소유 객체와
// 그 선언 subobject를 붙잡아 Default 트랜잭션에서 되살리면 소유 객체는 옛 출처(PrefabNode),
// subobject는 생성 경로가 넘기는 ClassSubobject다(같은 handle).
TEST(DefaultSubobject_ReviveKeepsOrigins) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        auto origin = [&](ObjectHandle handle) noexcept {
            auto read = fixture.registry.GetOrigin(fixture.access, handle);
            CHECK(read);
            return read ? read.Value() : ObjectOrigin::Default;
        };
        ObjectHandle made[MaxClassSubobjects + 1];
        usize count = 0;
        {
            ConstructionContext transaction(fixture.registry, fixture.access);
            REQUIRE(transaction.SetCreationOrigin(ObjectOrigin::PrefabNode));
            auto owner = transaction.Create<SubobjectOwner>(TypeIdOf<SubobjectOwner>());
            REQUIRE(owner);
            auto parts = transaction.CreateDeclaredSubobjects(
                owner.Value(), Span<ObjectHandle>(made + 1, MaxClassSubobjects));
            REQUIRE(parts);
            made[0] = owner.Value();
            count = parts.Value() + 1;
            auto committed = transaction.Commit();
            REQUIRE(committed);
            CHECK(origin(made[0]) == ObjectOrigin::PrefabNode);
            CHECK(origin(made[1]) == ObjectOrigin::ClassSubobject);
            auto hold =
                fixture.registry.HoldSlots(fixture.access, Span<const ObjectHandle>(made, count));
            REQUIRE(hold);
            committed.Value().Reset();
            for (usize index = 0; index < count; ++index) {
                REQUIRE(fixture.registry.Discard(fixture.access, made[index]));
            }

            REQUIRE(fixture.registry.Collect(fixture.access));
            ConstructionContext revive(fixture.registry, fixture.access);
            REQUIRE(revive.ReviveFrom(hold.Value()));
            auto again = revive.Create<SubobjectOwner>(TypeIdOf<SubobjectOwner>());
            REQUIRE(again);
            CHECK(again.Value() == made[0]);
            ObjectHandle revived[MaxClassSubobjects];
            auto revivedParts = revive.CreateDeclaredSubobjects(again.Value(), revived);
            REQUIRE(revivedParts);
            REQUIRE(revivedParts.Value() + 1 == count);
            auto republished = revive.Commit();
            REQUIRE(republished);
            CHECK(origin(again.Value()) == ObjectOrigin::PrefabNode);
            for (usize index = 0; index + 1 < count; ++index) {
                CHECK(revived[index] == made[index + 1]);
                CHECK(origin(revived[index]) == ObjectOrigin::ClassSubobject);
            }

            hold.Value().Release();
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace declared_subobject_tests_file

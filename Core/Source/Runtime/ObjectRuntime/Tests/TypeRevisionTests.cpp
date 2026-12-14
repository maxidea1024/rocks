#include <ReflectionTestFixtures/ClassDefaultsFixture.generated.h>
#include <ReflectionTestFixtures/NotifyFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/FieldNotifications.h>
#include <Object/FunctionCall.h>
#include <Object/Object.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// 타입 revision 시험이다(Docs/Design/TypeRevision.ko.md TR1 — TR-D1–TR-D4·TR-D6·TR-D7·TR-D13):
// 같은 TypeId의 새 revision 등록, 조회는 현재 revision만, 옛 lease는 옛 schema를 계속 씀, 옛 token
// 무효, 도구 이름 교체, 거부 사례, retire와 소유 스레드 회수(lease·의존이 0이 된 뒤, 사슬),
// 목록 순회의 retired 제외(ListTypeVersions·Stats), 옛 base에 묶인 현재 클래스 수, GC 타입 표가
// revision을 거듭해도 자라지 않음, revision 레코드 존재 조회(HasRevision — ScriptRuntime 28장
// 32.7절 b-D6), struct·enum revision(TR-D2 개정 5 — ScriptRuntime 28장 32.13절 EI6b4), revision
// 되돌리기(TR-D2 개정 6 — 32.15절 b4b-D1).
using namespace rocks;

namespace type_revision_tests_file {

namespace {

struct Plain final : Object {
    void Trace(TraceVisitor&) const noexcept {
    }
};

struct BaseObject : Object {
    void Trace(TraceVisitor&) const noexcept {
    }
};

struct Derived final : BaseObject {};

struct Value {
    int32 count = 0;
};

constexpr uint64 Domain = 0x52455653ULL;
constexpr TypeId PlainId{Domain, 1};
constexpr TypeId BaseId{Domain, 2};
constexpr TypeId DerivedId{Domain, 3};
constexpr TypeId OtherId{Domain, 4};
constexpr char FirstName[] = "PlainFirst";
constexpr char SecondName[] = "PlainSecond";
constexpr char OtherName[] = "Other";

TypeSchema ClassSchema(TypeId id, const char* toolName = nullptr, usize toolNameSize = 0,
                       TypeId base = {}) noexcept {
    TypeSchema schema;
    schema.id = id;
    schema.baseType = base;
    if (toolName != nullptr) {
        schema.toolName = {toolName, toolNameSize};
    }

    return schema;
}

bool Listed(TypeRegistry& types, TypeId id, usize& count) noexcept {
    SystemAllocator scratch;
    Array<TypeVersionEntry> listed(scratch);
    if (!types.ListTypeVersions(listed)) {
        return false;
    }

    count = 0;
    for (const TypeVersionEntry& entry : listed) {
        count += entry.type == id ? 1 : 0;
    }

    return true;
}

} // namespace

// 새 revision이 색인을 차지하고 옛 레코드는 retired가 된다: 조회·도구 이름은 새 것, 옛 lease는 옛
// schema와 revision 번호를 계속 보이고, 옛 token은 무효다. lease가 반환된 뒤 소유 스레드 회수가
// 옛 레코드를 해제한다.
TEST(TypeRevision_RegistersAndRetires) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        auto first = types.Register(ClassSchema(PlainId, FirstName, sizeof(FirstName) - 1),
                                    MakeRuntimeTypeOps<Plain>());
        REQUIRE(first);
        auto old = types.Acquire(PlainId);
        REQUIRE(old);
        CHECK(old.Value().Revision() == 1);
        CHECK(old.Value().IsCurrent());
        CHECK(types.HasRevision(PlainId, 1));
        CHECK(!types.HasRevision(PlainId, 2));
        CHECK(!types.HasRevision(OtherId, 1));

        TypeSchema next = ClassSchema(PlainId, SecondName, sizeof(SecondName) - 1);
        next.version = 2;
        auto second = types.RegisterRevision(first.Value(), next, MakeRuntimeTypeOps<Plain>());
        REQUIRE(second);
        {
            auto current = types.Acquire(PlainId);
            REQUIRE(current);
            CHECK(current.Value().Revision() == 2);
            CHECK(current.Value().IsCurrent());
            CHECK(current.Value().Schema().version == 2);
        }

        CHECK(!old.Value().IsCurrent());
        CHECK(old.Value().Revision() == 1);
        CHECK(old.Value().Schema().version == 1);
        // 현재와 아직 회수되지 않은 retired 레코드가 모두 있다.
        CHECK(types.HasRevision(PlainId, 1));
        CHECK(types.HasRevision(PlainId, 2));
        CHECK(types.AcquireByToolName(Span<const char>(FirstName, sizeof(FirstName) - 1)).Error() ==
              ErrorCode::NotFound);
        CHECK(types.AcquireByToolName(Span<const char>(SecondName, sizeof(SecondName) - 1)));
        CHECK(types.Unregister(first.Value()).Error() == ErrorCode::StaleHandle);

        usize count = 0;
        REQUIRE(Listed(types, PlainId, count));
        CHECK(count == 1);
        TypeStats stats = types.Stats();
        CHECK(stats.registeredTypes == 1);
        CHECK(stats.retiredTypes == 1);
        CHECK(stats.retiredLeases == 1);

        // lease가 남은 동안은 해제하지 않는다.
        auto none = types.CollectRetired();
        REQUIRE(none);
        CHECK(none.Value() == 0);
        old = Result<TypeLease>::Failure(ErrorCode::NotFound);
        auto collected = types.CollectRetired();
        REQUIRE(collected);
        CHECK(collected.Value() == 1);
        CHECK(types.Stats().retiredTypes == 0);
        CHECK(!types.HasRevision(PlainId, 1));
        CHECK(types.HasRevision(PlainId, 2));
        REQUIRE(types.Unregister(second.Value()));
        CHECK(!types.HasRevision(PlainId, 2));
        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 거부: 다른 ID의 token InvalidArgument, 옛 token StaleHandle, 클래스가 아닌 레코드 Unsupported,
// 다른 타입의 도구 이름 AlreadyExists, 등록 검사 실패는 그 오류이고 현재 revision이 그대로다.
TEST(TypeRevision_Rejections) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        auto plain = types.Register(ClassSchema(PlainId, FirstName, sizeof(FirstName) - 1),
                                    MakeRuntimeTypeOps<Plain>());
        REQUIRE(plain);
        auto other = types.Register(ClassSchema(OtherId, OtherName, sizeof(OtherName) - 1),
                                    MakeRuntimeTypeOps<Plain>());
        REQUIRE(other);

        CHECK(
            types.RegisterRevision(plain.Value(), ClassSchema(OtherId), MakeRuntimeTypeOps<Plain>())
                .Error() == ErrorCode::InvalidArgument);
        CHECK(types
                  .RegisterRevision(plain.Value(),
                                    ClassSchema(PlainId, OtherName, sizeof(OtherName) - 1),
                                    MakeRuntimeTypeOps<Plain>())
                  .Error() == ErrorCode::AlreadyExists);
        TypeSchema invalid = ClassSchema(PlainId);
        invalid.flags = 1u << 30;
        CHECK(types.RegisterRevision(plain.Value(), invalid, MakeRuntimeTypeOps<Plain>()).Error() ==
              ErrorCode::InvalidArgument);
        {
            auto current = types.Acquire(PlainId);
            REQUIRE(current);
            CHECK(current.Value().Revision() == 1);
        }

        auto second = types.RegisterRevision(plain.Value(), ClassSchema(PlainId),
                                             MakeRuntimeTypeOps<Plain>());
        REQUIRE(second);
        CHECK(
            types.RegisterRevision(plain.Value(), ClassSchema(PlainId), MakeRuntimeTypeOps<Plain>())
                .Error() == ErrorCode::StaleHandle);

        // 클래스 overload는 struct 레코드를 바꾸지 않는다(값 타입 overload —
        // TypeRevision_ValueTypes).
        RuntimeStructOps valueOps = MakeRuntimeStructOps<Value>();
        TypeSchema valueSchema;
        valueSchema.id = BaseId;
        auto value = types.RegisterStruct(valueSchema, valueOps);
        REQUIRE(value);
        CHECK(types.RegisterRevision(value.Value(), valueSchema, MakeRuntimeTypeOps<Plain>())
                  .Error() == ErrorCode::Unsupported);
        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 파생 레코드는 등록 때의 base revision을 붙잡는다: base의 새 revision 뒤 현재 파생이 옛 base에
// 묶여 있음을 Stats가 알리고(묶음 재등록 단언), 파생의 새 revision이 등록되면 옛 파생과 옛 base가
// 사슬로 회수된다.
TEST(TypeRevision_DependentsKeepOldBase) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        auto base = types.Register(ClassSchema(BaseId), MakeRuntimeTypeOps<BaseObject>());
        REQUIRE(base);
        RuntimeTypeOps derivedOps = MakeRuntimeTypeOps<Derived>();
        derivedOps.nativeBaseType = NativeTypeKey<BaseObject>();
        auto derived = types.Register(ClassSchema(DerivedId, nullptr, 0, BaseId), derivedOps);
        REQUIRE(derived);

        auto newBase = types.RegisterRevision(base.Value(), ClassSchema(BaseId),
                                              MakeRuntimeTypeOps<BaseObject>());
        REQUIRE(newBase);
        TypeStats stats = types.Stats();
        CHECK(stats.retiredTypes == 1);
        CHECK(stats.boundToRetired == 1);

        RuntimeTypeOps nextDerivedOps = MakeRuntimeTypeOps<Derived>();
        nextDerivedOps.nativeBaseType = NativeTypeKey<BaseObject>();
        auto newDerived = types.RegisterRevision(
            derived.Value(), ClassSchema(DerivedId, nullptr, 0, BaseId), nextDerivedOps);
        REQUIRE(newDerived);
        stats = types.Stats();
        CHECK(stats.retiredTypes == 0); // 옛 파생 → 옛 base 사슬 회수
        CHECK(stats.boundToRetired == 0);
        REQUIRE(types.Unregister(newDerived.Value()));
        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// struct·enum revision(TR-D2 개정 5): 새 revision이 현재가 되고 옛 lease는 계속 쓰이며 옛 token은
// 무효다. 옛 struct를 멤버로 쓰는 struct가 boundToRetired에 잡히고 그 revision 뒤 0이다(사슬
// 회수는 옛 lease 반환 뒤). native 키를 바꾼 revision은 native 색인도 바꾼다(옛 키 조회 NotFound,
// 옛 키를 다른 enum이 다시 쓸 수 있다). 종류가 다른 overload는 Unsupported, 검사 실패는
// InvalidArgument다.
TEST(TypeRevision_ValueTypes) {
    using reflection_fixture::DefaultsMode;
    using reflection_fixture::DefaultsNest;
    using reflection_fixture::DefaultsPair;
    using reflection_fixture::DefaultsPoint;
    static const int pairMarker = 0;
    static const int modeMarker = 0;
    constexpr TypeId OtherModeId{Domain, 9};
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        auto mode = GeneratedType<DefaultsMode>::Register(types);
        auto point = GeneratedType<DefaultsPoint>::Register(types);
        auto nest = GeneratedType<DefaultsNest>::Register(types);
        auto pair = GeneratedType<DefaultsPair>::Register(types);
        REQUIRE(mode && point && nest && pair);
        const TypeId pointId = GeneratedType<DefaultsPoint>::Id();
        {
            auto old = types.AcquireValueType(pointId, TypeKind::Struct);
            REQUIRE(old);
            CHECK(old.Value().Revision() == 1);
            auto revised =
                types.RegisterRevision(point.Value(), GeneratedType<DefaultsPoint>::Schema(),
                                       GeneratedType<DefaultsPoint>::Ops());
            REQUIRE(revised);
            auto current = types.AcquireValueType(pointId, TypeKind::Struct);
            REQUIRE(current);
            CHECK(current.Value().Revision() == 2);
            CHECK(current.Value().IsCurrent());
            CHECK(!old.Value().IsCurrent());
            CHECK(old.Value().Struct().StructOps().size == sizeof(DefaultsPoint));
            TypeStats stats = types.Stats();
            CHECK(stats.retiredTypes == 1);
            CHECK(stats.boundToRetired == 1); // DefaultsNest의 inner
            CHECK(types
                      .RegisterRevision(point.Value(), GeneratedType<DefaultsPoint>::Schema(),
                                        GeneratedType<DefaultsPoint>::Ops())
                      .Error() == ErrorCode::StaleHandle);
            CHECK(types.Unregister(point.Value()).Error() == ErrorCode::StaleHandle);
            EnumSchema asEnum = GeneratedType<DefaultsMode>::Schema();
            asEnum.id = pointId;
            RuntimeEnumOps enumOps;
            enumOps.nativeType = &modeMarker;
            CHECK(types.RegisterRevision(revised.Value(), asEnum, enumOps).Error() ==
                  ErrorCode::Unsupported);
            TypeSchema invalid = GeneratedType<DefaultsPoint>::Schema();
            invalid.flags = 1u << 30;
            CHECK(
                types
                    .RegisterRevision(revised.Value(), invalid, GeneratedType<DefaultsPoint>::Ops())
                    .Error() == ErrorCode::InvalidArgument);
            CHECK(types
                      .RegisterRevision(revised.Value(), GeneratedType<DefaultsNest>::Schema(),
                                        GeneratedType<DefaultsNest>::Ops())
                      .Error() == ErrorCode::InvalidArgument); // 다른 ID

            auto nested =
                types.RegisterRevision(nest.Value(), GeneratedType<DefaultsNest>::Schema(),
                                       GeneratedType<DefaultsNest>::Ops());
            REQUIRE(nested);
            stats = types.Stats();
            CHECK(stats.boundToRetired == 0);
            CHECK(stats.retiredTypes == 1); // 옛 Point는 lease가 붙잡는다
        }

        CHECK(types.CollectRetired().Value() == 1);
        CHECK(types.Stats().retiredTypes == 0);

        // native 키를 바꾼 struct revision.
        RuntimeStructOps pairOps = GeneratedType<DefaultsPair>::Ops();
        pairOps.nativeType = &pairMarker;
        REQUIRE(
            types.RegisterRevision(pair.Value(), GeneratedType<DefaultsPair>::Schema(), pairOps));
        CHECK(types.AcquireStructByNative(NativeTypeKey<DefaultsPair>()).Error() ==
              ErrorCode::NotFound);
        {
            auto byMarker = types.AcquireStructByNative(&pairMarker);
            REQUIRE(byMarker);
            CHECK(byMarker.Value().Revision() == 2);
        }

        // native 키를 바꾼 enum revision — 옛 키는 다른 enum이 쓸 수 있다.
        RuntimeEnumOps modeOps;
        modeOps.nativeType = &modeMarker;
        REQUIRE(
            types.RegisterRevision(mode.Value(), GeneratedType<DefaultsMode>::Schema(), modeOps));
        {
            auto revisedMode =
                types.AcquireValueType(GeneratedType<DefaultsMode>::Id(), TypeKind::Enum);
            REQUIRE(revisedMode);
            CHECK(revisedMode.Value().Revision() == 2);
        }

        EnumSchema other = GeneratedType<DefaultsMode>::Schema();
        other.id = OtherModeId;
        RuntimeEnumOps oldKey;
        oldKey.nativeType = GeneratedType<DefaultsMode>::NativeKey();
        CHECK(types.RegisterEnum(other, oldKey));
        CHECK(types.Stats().retiredTypes == 0);
        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// revision 되돌리기(TR-D2 개정 6): 옛 레코드가 다시 현재이고(revision 번호·도구 이름·native 키),
// 옛 token이 다시 유효하며 새 token은 무효다. 현재 레코드에 lease·의존이 있으면 Busy, previous가
// 현재 레코드·다른 ID면 InvalidArgument다. 의존자부터 역순으로 되돌리면 boundToRetired·retired가
// 0이다.
TEST(TypeRevision_Revert) {
    using reflection_fixture::DefaultsMode;
    using reflection_fixture::DefaultsNest;
    using reflection_fixture::DefaultsPoint;
    static const int valueMarker = 0;
    static const int modeMarker = 0;
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        auto plain = types.Register(ClassSchema(PlainId, FirstName, sizeof(FirstName) - 1),
                                    MakeRuntimeTypeOps<Plain>());
        auto other = types.Register(ClassSchema(OtherId, OtherName, sizeof(OtherName) - 1),
                                    MakeRuntimeTypeOps<Plain>());
        REQUIRE(plain && other);
        {
            auto old = types.Acquire(PlainId);
            REQUIRE(old);
            auto next = types.RegisterRevision(
                plain.Value(), ClassSchema(PlainId, SecondName, sizeof(SecondName) - 1),
                MakeRuntimeTypeOps<Plain>());
            REQUIRE(next);
            {
                auto held = types.Acquire(PlainId);
                REQUIRE(held);
                CHECK(types.RevertRevision(next.Value(), held.Value()).Error() ==
                      ErrorCode::InvalidArgument); // 현재 레코드
                CHECK(types.RevertRevision(next.Value(), old.Value()).Error() == ErrorCode::Busy);
            }

            auto foreign = types.Acquire(OtherId);
            REQUIRE(foreign);
            CHECK(types.RevertRevision(next.Value(), foreign.Value()).Error() ==
                  ErrorCode::InvalidArgument);
            auto back = types.RevertRevision(next.Value(), old.Value());
            REQUIRE(back);
            CHECK(back.Value().generation == plain.Value().generation);
            CHECK(types.RevertRevision(next.Value(), old.Value()).Error() ==
                  ErrorCode::StaleHandle);
            auto current = types.Acquire(PlainId);
            REQUIRE(current);
            CHECK(current.Value().Revision() == 1);
            CHECK(current.Value().IsCurrent());
            CHECK(types.AcquireByToolName({FirstName, sizeof(FirstName) - 1}));
            CHECK(types.AcquireByToolName({SecondName, sizeof(SecondName) - 1}).Error() ==
                  ErrorCode::NotFound);
            CHECK(types.Stats().retiredTypes == 0);
        }

        REQUIRE(types.Unregister(plain.Value())); // 옛 token이 다시 유효하다

        // struct(native 키를 바꾼 revision)와 enum.
        TypeSchema valueSchema;
        valueSchema.id = BaseId;
        auto value = types.RegisterStruct(valueSchema, MakeRuntimeStructOps<Value>());
        auto mode = GeneratedType<DefaultsMode>::Register(types);
        REQUIRE(value && mode);
        {
            auto oldValue = types.AcquireValueType(BaseId, TypeKind::Struct);
            auto oldMode =
                types.AcquireValueType(GeneratedType<DefaultsMode>::Id(), TypeKind::Enum);
            REQUIRE(oldValue && oldMode);
            RuntimeStructOps valueOps = MakeRuntimeStructOps<Value>();
            valueOps.nativeType = &valueMarker;
            auto nextValue = types.RegisterRevision(value.Value(), valueSchema, valueOps);
            RuntimeEnumOps modeOps;
            modeOps.nativeType = &modeMarker;
            auto nextMode = types.RegisterRevision(mode.Value(),
                                                   GeneratedType<DefaultsMode>::Schema(), modeOps);
            REQUIRE(nextValue && nextMode);
            REQUIRE(types.RevertRevision(nextValue.Value(), oldValue.Value()));
            REQUIRE(types.RevertRevision(nextMode.Value(), oldMode.Value()));
            auto byNative = types.AcquireStructByNative(NativeTypeKey<Value>());
            REQUIRE(byNative);
            CHECK(byNative.Value().Revision() == 1);
            CHECK(types.AcquireStructByNative(&valueMarker).Error() == ErrorCode::NotFound);
            auto revertedMode =
                types.AcquireValueType(GeneratedType<DefaultsMode>::Id(), TypeKind::Enum);
            REQUIRE(revertedMode);
            CHECK(revertedMode.Value().Revision() == 1);
        }

        // 의존: Nest가 새 Point에 묶이면 Point는 Busy, Nest부터 되돌린다.
        auto point = GeneratedType<DefaultsPoint>::Register(types);
        auto nest = GeneratedType<DefaultsNest>::Register(types);
        REQUIRE(point && nest);
        {
            auto oldPoint =
                types.AcquireValueType(GeneratedType<DefaultsPoint>::Id(), TypeKind::Struct);
            auto oldNest =
                types.AcquireValueType(GeneratedType<DefaultsNest>::Id(), TypeKind::Struct);
            REQUIRE(oldPoint && oldNest);
            auto nextPoint =
                types.RegisterRevision(point.Value(), GeneratedType<DefaultsPoint>::Schema(),
                                       GeneratedType<DefaultsPoint>::Ops());
            REQUIRE(nextPoint);
            auto nextNest =
                types.RegisterRevision(nest.Value(), GeneratedType<DefaultsNest>::Schema(),
                                       GeneratedType<DefaultsNest>::Ops());
            REQUIRE(nextNest);
            CHECK(types.RevertRevision(nextPoint.Value(), oldPoint.Value()).Error() ==
                  ErrorCode::Busy);
            REQUIRE(types.RevertRevision(nextNest.Value(), oldNest.Value()));
            REQUIRE(types.RevertRevision(nextPoint.Value(), oldPoint.Value()));
            const TypeStats stats = types.Stats();
            CHECK(stats.boundToRetired == 0);
            CHECK(stats.retiredTypes == 0);
        }

        REQUIRE(types.Unregister(nest.Value()));
        REQUIRE(types.Unregister(point.Value()));
        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// revision을 많이 거듭해도 색인(ID·도구 이름)이 일관되고 옛 레코드가 모두 회수된다(같은 키의 Erase
// 뒤 Insert가 예약 공간 안에서 끝난다). 대소문자만 다른 도구 이름으로 바꾸면 옛 철자 조회도 새
// 레코드를 찾는다(도구 이름은 대소문자 무시).
TEST(TypeRevision_ManyRevisionsKeepIndexes) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        constexpr char Lower[] = "plainfirst";
        auto token = types.Register(ClassSchema(PlainId, FirstName, sizeof(FirstName) - 1),
                                    MakeRuntimeTypeOps<Plain>());
        REQUIRE(token);
        constexpr uint32 Revisions = 1000;
        for (uint32 revision = 0; revision < Revisions; ++revision) {
            const bool lower = revision % 2 == 0;
            auto next = types.RegisterRevision(
                token.Value(),
                ClassSchema(PlainId, lower ? Lower : FirstName,
                            lower ? sizeof(Lower) - 1 : sizeof(FirstName) - 1),
                MakeRuntimeTypeOps<Plain>());
            REQUIRE(next);
            token = Move(next);
        }

        auto current = types.Acquire(PlainId);
        REQUIRE(current);
        CHECK(current.Value().Revision() == Revisions + 1);
        auto named = types.AcquireByToolName(Span<const char>(FirstName, sizeof(FirstName) - 1));
        REQUIRE(named);
        CHECK(named.Value().Revision() == Revisions + 1);
        const TypeStats stats = types.Stats();
        CHECK(stats.registeredTypes == 1);
        CHECK(stats.retiredTypes == 0);
        current = Result<TypeLease>::Failure(ErrorCode::NotFound);
        named = Result<TypeLease>::Failure(ErrorCode::NotFound);
        REQUIRE(types.Unregister(token.Value()));
        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 같은 C++ 저장 배치의 revision은 GC 타입 항목 하나를 공유한다(reload를 거듭해도 표가 자라지 않는다
// — TR-D13).
TEST(TypeRevision_GcTypesStayBounded) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        auto token = types.Register(ClassSchema(PlainId), MakeRuntimeTypeOps<Plain>());
        REQUIRE(token);
        ObjectRegistry registry(allocator, types, {0x52455647, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        constexpr uint32 Reloads = 8;
        for (uint32 reload = 0; reload < Reloads; ++reload) {
            auto created = registry.NewObject<Plain>(access, PlainId, {}, {});
            REQUIRE(created);
            CHECK(registry.Stats().gcTypes == 1);
            auto next = types.RegisterRevision(token.Value(), ClassSchema(PlainId),
                                               MakeRuntimeTypeOps<Plain>());
            REQUIRE(next);
            token = Move(next);
        }

        CHECK(registry.Stats().gcTypes == 1);
        REQUIRE(registry.Shutdown(access));
        static_cast<void>(types.CollectRetired());
        CHECK(types.Stats().retiredTypes == 0);
        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// instance 교체(TR2 — TR-D5): 생성 fixture NotifyModel의 새 revision(Notify 함수 Doubled를 뺀
// schema) 으로 객체의 타입을 바꾼다. 남은 대상(health)의 구독은 그대로 통지를 받고 받은 handle로
// 해제할 수 있으며, 없어진 대상(Doubled)의 구독은 지워진다. 거부: Borrow 중 Busy, 옛 revision lease
// InvalidArgument, 필드 표가 다른 revision TypeMismatch.
TEST(TypeRevision_ReplaceRevision) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        auto token = GeneratedType<reflection_fixture::NotifyModel>::Register(types);
        REQUIRE(token);
        const TypeId id = TypeIdOf<reflection_fixture::NotifyModel>();
        ObjectRegistry registry(allocator, types, {0x52455652, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        auto created = registry.NewObject<reflection_fixture::NotifyModel>(access, id, {}, {});
        REQUIRE(created);
        const ObjectHandle object = created.Value().Handle();

        Guid health{};
        for (const FieldSchema& field :
             GeneratedType<reflection_fixture::NotifyModel>::Schema().fields) {
            if (StringView(field.name.Data(), field.name.Size()) == StringView("health")) {
                health = field.id;
            }
        }

        auto doubled = types.FindFunctionByName(id, "Doubled");
        REQUIRE(doubled);
        const Guid doubledId = doubled.Value().Schema().id;
        doubled = Result<FunctionHandle>::Failure(ErrorCode::NotFound);
        uint32 healthChanges = 0;
        uint32 doubledChanges = 0;
        auto healthSubscription =
            registry.TrySubscribe(access, object, NotifyTarget{health},
                                  FieldChangeDelegate::CreateLambda(
                                      [&](ObjectHandle, Guid) noexcept { ++healthChanges; }));
        REQUIRE(healthSubscription);
        auto doubledSubscription =
            registry.TrySubscribe(access, object, NotifyTarget{doubledId},
                                  FieldChangeDelegate::CreateLambda(
                                      [&](ObjectHandle, Guid) noexcept { ++doubledChanges; }));
        REQUIRE(doubledSubscription);

        // 새 revision: 필드는 같고 Notify 함수 Doubled가 없다(엔진 부분 같음 — 함수 표는 배치가
        // 아니다).
        TypeSchema next = GeneratedType<reflection_fixture::NotifyModel>::Schema();
        next.functions = {};
        RuntimeTypeOps nextOps = GeneratedType<reflection_fixture::NotifyModel>::Ops();
        nextOps.functions = {};
        auto revised = types.RegisterRevision(token.Value(), next, Move(nextOps));
        REQUIRE(revised);
        auto current = types.Acquire(id);
        REQUIRE(current);
        {
            // Borrow를 쥔 동안은 Busy다.
            auto borrow = registry.Resolve<reflection_fixture::NotifyModel>(access, object);
            REQUIRE(borrow);
            CHECK(registry.ReplaceRevision(access, object, current.Value()).Error() ==
                  ErrorCode::Busy);
        }

        uint32 allChanges = 0;
        auto allSubscription = registry.TrySubscribeAll(
            access, object,
            FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept { ++allChanges; }));
        REQUIRE(allSubscription);
        auto stampBefore = registry.MutationStamp(access, object);
        REQUIRE(stampBefore);
        auto dropped = registry.ReplaceRevision(access, object, current.Value());
        REQUIRE(dropped);
        CHECK(dropped.Value() == 1);
        // 교체는 객체를 바꿀 수 있는 지점이다(변경 표지가 오른다). 옛 revision은 객체가 마지막
        // lease를 반환했으므로 회수된다.
        auto stampAfter = registry.MutationStamp(access, object);
        REQUIRE(stampAfter);
        CHECK(stampAfter.Value() != stampBefore.Value());
        auto collected = types.CollectRetired();
        REQUIRE(collected);
        CHECK(collected.Value() == 1);
        {
            auto type = registry.AcquireType(access, object);
            REQUIRE(type);
            CHECK(type.Value().Revision() == 2);
        }

        REQUIRE(registry.Notify(access, object, NotifyTarget{health}));
        CHECK(healthChanges == 1);
        CHECK(doubledChanges == 0);
        CHECK(allChanges == 1); // 전체 구독은 그대로다
        CHECK(registry.Unsubscribe(access, healthSubscription.Value()));
        REQUIRE(registry.Notify(access, object, NotifyTarget{health}));
        CHECK(healthChanges == 1);
        // 같은 revision으로 다시 바꿀 수 없다(옛것·같은 것은 InvalidArgument).
        CHECK(registry.ReplaceRevision(access, object, current.Value()).Error() ==
              ErrorCode::InvalidArgument);

        // 필드 표가 다른 revision(필드 하나에 Transient)은 같은 저장소를 새 schema로 읽을 수
        // 없다(R3 재생성 대상).
        Array<FieldSchema> changedFields(allocator);
        REQUIRE(changedFields.TryReserve(next.fields.Size()));
        for (const FieldSchema& field : next.fields) {
            REQUIRE(changedFields.TryPushBack(field));
            if (StringView(field.name.Data(), field.name.Size()) == StringView("plain")) {
                changedFields[changedFields.Size() - 1].flags |=
                    static_cast<uint32>(FieldFlags::Transient);
            }
        }

        TypeSchema changed = next;
        changed.fields = changedFields.View();
        current = Result<TypeLease>::Failure(ErrorCode::NotFound);
        RuntimeTypeOps changedOps = GeneratedType<reflection_fixture::NotifyModel>::Ops();
        changedOps.functions = {};
        auto transient = types.RegisterRevision(revised.Value(), changed, Move(changedOps));
        REQUIRE(transient);
        {
            auto latest = types.Acquire(id);
            REQUIRE(latest);
            CHECK(registry.ReplaceRevision(access, object, latest.Value()).Error() ==
                  ErrorCode::TypeMismatch);

            // 파괴 요청 뒤에는 교체할 수 없다(Alive만 받는다).
            REQUIRE(registry.RequestDestroy(access, object));
            CHECK(registry.ReplaceRevision(access, object, latest.Value()).Error() !=
                  ErrorCode::None);
        }

        created.Value().Reset();
        REQUIRE(registry.Shutdown(access));
        static_cast<void>(types.CollectRetired());
        CHECK(types.Stats().retiredTypes == 0);
        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace type_revision_tests_file

#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>
#include <CoreTypeBindings/CoreTypeBindings.module.generated.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Object/ValueCopy.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// 복제 지정자의 생성 코드와 등록 시험이다(Docs/Design/GameNetworking 6.2·6.16절).
using namespace rocks;
using reflection_fixture::ReplicatedHit;
using reflection_fixture::ReplicatedModel;
using reflection_fixture::ReplicatedModelChild;
using reflection_fixture::ReplicatedOwner;
using reflection_fixture::ReplicatedStance;

namespace replicated_field_tests_file {
namespace {

const FieldSchema* FindField(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return &field;
        }
    }

    return nullptr;
}

const FieldNetMeta* NetOf(const TypeSchema& schema, StringView name) noexcept {
    const FieldSchema* field = FindField(schema, name);
    return field != nullptr ? field->net : nullptr;
}

struct Fixture {
    explicit Fixture(Allocator& allocator) noexcept : types(allocator), bindings(types, allocator) {
    }

    bool Start() noexcept {
        return generated::CoreTypeBindings::RegisterModuleTypes(bindings) &&
               GeneratedType<ReplicatedStance>::Register(types) &&
               GeneratedType<ReplicatedHit>::Register(types) &&
               GeneratedType<ReplicatedModel>::Register(types) &&
               GeneratedType<ReplicatedModelChild>::Register(types);
    }

    TypeRegistry types;
    ModuleRegistration bindings;
};

} // namespace

TEST(ReplicatedField_SpecifiersReachTheSchema) {
    const TypeSchema& schema = GeneratedType<ReplicatedModel>::Schema();
    CHECK(NetOf(schema, "local") == nullptr);
    const FieldNetMeta* health = NetOf(schema, "health");
    REQUIRE(health != nullptr);
    CHECK(health->hasRange && health->integerMinimum == 0 && health->integerSpan == 200);
    CHECK(health->order == 0 && health->condition == NetFieldCondition::None);
    // 순서는 복제 필드만 센다(local은 빠진다).
    const FieldNetMeta* ammo = NetOf(schema, "ammo");
    REQUIRE(ammo != nullptr);
    CHECK(ammo->order == 1 && ammo->condition == NetFieldCondition::OwnerOnly);
    CHECK(NetOf(schema, "team")->condition == NetFieldCondition::InitialOnly);
    const FieldNetMeta* alertness = NetOf(schema, "alertness");
    REQUIRE(alertness != nullptr);
    CHECK(StringView(alertness->group.Data(), alertness->group.Size()) == StringView("Allies"));
    CHECK(alertness->realMinimum == 0.0 && alertness->realMaximum == 1.0 &&
          alertness->precision == 0.01);
    CHECK(NetOf(schema, "title")->maxCount == 32);
    CHECK(NetOf(schema, "velocity")->predicted && NetOf(schema, "velocity")->precision == 0.01);
    const FieldNetMeta* aim = NetOf(schema, "aim");
    REQUIRE(aim != nullptr);
    CHECK(aim->quantize == NetQuantizeMode::Direction && aim->componentBits == 10 &&
          aim->condition == NetFieldCondition::SkipOwner);
    const FieldNetMeta* scores = NetOf(schema, "scores");
    REQUIRE(scores != nullptr);
    CHECK(static_cast<int64>(scores->integerMinimum) == -10 && scores->integerSpan == 20 &&
          scores->maxCount == 8);
    CHECK(NetOf(schema, "splitHit")->split);

    // struct 멤버는 값 지정자가 있을 때만 블록이 있다.
    const TypeSchema& hit = GeneratedType<ReplicatedHit>::Schema();
    CHECK(NetOf(hit, "point")->precision == 0.5 && NetOf(hit, "damage")->integerSpan == 1000);
#if ROCKS_WITH_EDITOR_DATA
    CHECK(NetOf(hit, "note") == nullptr);
#endif
}

TEST(ReplicatedField_NumbersFollowTheDeclaration) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto base = fixture.types.Acquire(TypeIdOf<ReplicatedModel>());
    auto child = fixture.types.Acquire(TypeIdOf<ReplicatedModelChild>());
    REQUIRE(base && child);
    const uint32 count = base.Value().NetFieldCount();
    CHECK(count == 21 && child.Value().NetFieldCount() == count + 2);
    const auto nameAt = [](const TypeLease& lease, uint32 number) noexcept {
        const FieldSchema& field = lease.Schema().fields[lease.NetFieldAt(number)];
        return StringView(field.name.Data(), field.name.Size());
    };
    CHECK(nameAt(base.Value(), 0) == StringView("health"));
    CHECK(nameAt(base.Value(), 1) == StringView("ammo"));
    CHECK(nameAt(base.Value(), 4) == StringView("title"));
    CHECK(nameAt(base.Value(), count - 1) == StringView("partner"));
    CHECK(nameAt(child.Value(), count) == StringView("shield"));
    CHECK(nameAt(child.Value(), count + 1) == StringView("armored"));
    for (uint32 number = 0; number < count; ++number) {
        const FieldSchema& field = base.Value().Schema().fields[base.Value().NetFieldAt(number)];
        CHECK(field.net != nullptr);
        CHECK(base.Value().NetFieldIndex(field.id) == number);
        // 파생에서도 같은 번호다.
        CHECK(child.Value().NetFieldIndex(field.id) == number);
        // 등록이 깊게 복사한다.
        const FieldSchema* source =
            FindField(GeneratedType<ReplicatedModel>::Schema(), nameAt(base.Value(), number));
        CHECK(source != nullptr && source->net != field.net);
        CHECK(field.net->group.Size() == 0 || field.net->group.Data() != source->net->group.Data());
    }

    const FieldSchema* local = FindField(base.Value().Schema(), "local");
    REQUIRE(local != nullptr);
    CHECK(base.Value().NetFieldIndex(local->id) == NetFieldIndexNone);
    CHECK(base.Value().NetFieldIndex(Guid{1, 1}) == NetFieldIndexNone);
    auto hit = fixture.types.AcquireValueType(TypeIdOf<ReplicatedHit>(), TypeKind::Struct);
    REQUIRE(hit);
    CHECK(hit.Value().NetFieldCount() == 0);
}

TEST(ReplicatedField_OpsCarryStorageContainersAndHandlers) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    ObjectRegistry registry(allocator, fixture.types, {0x5245504c, 1});
    const ObjectAccessContext access = registry.OwnerAccess();
    {
        auto created = registry.NewObject<ReplicatedModelChild>(
            access, TypeIdOf<ReplicatedModelChild>(), {}, {});
        REQUIRE(created);
        auto borrow = registry.Resolve<ReplicatedModelChild>(access, created.Value().Handle());
        REQUIRE(borrow);
        auto object = borrow.Value().Get();
        REQUIRE(object);
        ReplicatedModelChild& model = *object.Value();
        auto lease = fixture.types.Acquire(TypeIdOf<ReplicatedModelChild>());
        REQUIRE(lease);
        const auto opsOf = [&](StringView name) noexcept -> const RuntimeFieldOps& {
            const FieldSchema* field = FindField(lease.Value().Schema(), name);
            CHECK(field != nullptr);
            return *lease.Value().FieldOps(lease.Value().FieldIndex(field->id));
        };
        CHECK(static_cast<const void*>(opsOf("health").storage(model).Data()) == &model.health);
        CHECK(static_cast<const void*>(opsOf("shield").storage(model).Data()) == &model.shield);
        CHECK(opsOf("scores").container != nullptr && opsOf("names").container != nullptr &&
              opsOf("tags").container != nullptr && opsOf("slots").container != nullptr &&
              opsOf("marker").container != nullptr);
        CHECK(opsOf("health").container == nullptr);

        // 세 가지 모양의 함수다. 기반이 선언한 함수도 파생의 함수표에 있다.
        const RuntimeReplicatedHandler* health = opsOf("health").onReplicated;
        const RuntimeReplicatedHandler* ammo = opsOf("ammo").onReplicated;
        const RuntimeReplicatedHandler* title = opsOf("title").onReplicated;
        const RuntimeReplicatedHandler* shield = opsOf("shield").onReplicated;
        REQUIRE(health != nullptr && ammo != nullptr && title != nullptr && shield != nullptr);
        CHECK(health->previousOps == nullptr);
        // 함수표는 모듈마다 따로 생겨 주소로는 가릴 수 없다(EngineModular). 크기와 복사로 본다.
        const auto describes = [](const RuntimeValueOps* ops, usize size,
                                  usize alignment) noexcept {
            return ops != nullptr && ops->size == size && ops->alignment == alignment &&
                   ops->construct != nullptr && ops->copy != nullptr && ops->destroy != nullptr;
        };
        REQUIRE(describes(ammo->previousOps, sizeof(uint16), alignof(uint16)));
        REQUIRE(describes(title->previousOps, sizeof(String), alignof(String)));
        REQUIRE(describes(shield->previousOps, sizeof(int32), alignof(int32)));
        health->call(model, nullptr);
        CHECK(model.healthCalls == 1);
        const uint16 oldAmmo = 7;
        ammo->call(model, &oldAmmo);
        CHECK(model.previousAmmo == 7);
        String oldTitle(allocator);
        REQUIRE(oldTitle.TryAssign("Captain"));
        // 받는 쪽처럼 함수표로 만든 사본을 넘긴다.
        alignas(String) uint8 copied[sizeof(String)];
        title->previousOps->construct(copied, allocator);
        const bool copies =
            static_cast<bool>(title->previousOps->copy(copied, &oldTitle, allocator));
        CHECK(copies);
        title->call(model, copied);
        title->previousOps->destroy(copied);
        CHECK(model.previousTitleBytes == 7);
        const int32 oldShield = 50;
        shield->call(model, &oldShield);
        CHECK(model.previousShield == 50);
        CHECK(opsOf("team").onReplicated == nullptr && opsOf("local").onReplicated == nullptr);
    }

    REQUIRE(registry.Shutdown(access));
}

// 메타 컴파일러를 거치지 않는 등록도 같은 규칙을 지킨다.
TEST(ReplicatedField_RegistrationRejectsBrokenBlocks) {
    struct Case {
        const char* name;
        void (*apply)(FieldSchema& field, FieldNetMeta& net, RuntimeFieldOps& ops) noexcept;
    };

    static constexpr RuntimeReplicatedHandler NoCall{};
    static constexpr RuntimeReplicatedHandler Handler{+[](Object&, const void*) noexcept {}};
    static constexpr RuntimeValueOps NoCopy{};
    static constexpr RuntimeReplicatedHandler Uncopied{+[](Object&, const void*) noexcept {},
                                                       &NoCopy};
    const Case cases[] = {
        {"unknown condition",
         [](FieldSchema&, FieldNetMeta& net, RuntimeFieldOps&) noexcept {
             net.condition = static_cast<NetFieldCondition>(9);
         }},
        {"unknown quantize mode",
         [](FieldSchema&, FieldNetMeta& net, RuntimeFieldOps&) noexcept {
             net.quantize = static_cast<NetQuantizeMode>(9);
         }},
        {"group name", [](FieldSchema&, FieldNetMeta& net,
                          RuntimeFieldOps&) noexcept { net.group = Span<const char>("a b", 3); }},
        {"predicted for others only",
         [](FieldSchema&, FieldNetMeta& net, RuntimeFieldOps&) noexcept {
             net.predicted = true;
             net.condition = NetFieldCondition::SkipOwner;
         }},
        {"split number",
         [](FieldSchema&, FieldNetMeta& net, RuntimeFieldOps&) noexcept { net.split = true; }},
        {"delta number",
         [](FieldSchema&, FieldNetMeta& net, RuntimeFieldOps&) noexcept { net.delta = true; }},
        {"reversed range",
         [](FieldSchema&, FieldNetMeta& net, RuntimeFieldOps&) noexcept { net.realMinimum = 1.0; }},
        {"negative precision",
         [](FieldSchema&, FieldNetMeta& net, RuntimeFieldOps&) noexcept { net.precision = -1.0; }},
        {"no storage",
         [](FieldSchema&, FieldNetMeta&, RuntimeFieldOps& ops) noexcept { ops.storage = nullptr; }},
        {"handler without a function",
         [](FieldSchema&, FieldNetMeta&, RuntimeFieldOps& ops) noexcept {
             ops.onReplicated = &NoCall;
         }},
        {"previous value that cannot be copied",
         [](FieldSchema&, FieldNetMeta&, RuntimeFieldOps& ops) noexcept {
             ops.onReplicated = &Uncopied;
         }},
        {"handler without Replicated",
         [](FieldSchema& field, FieldNetMeta&, RuntimeFieldOps& ops) noexcept {
             field.net = nullptr;
             ops.onReplicated = &Handler;
         }},
        {"nothing wrong", [](FieldSchema&, FieldNetMeta&, RuntimeFieldOps&) noexcept {}}};
    // ReplicatedOwner의 count만 남긴 등록이다.
    const TypeSchema& original = GeneratedType<ReplicatedOwner>::Schema();
    const FieldSchema* count = FindField(original, "count");
    REQUIRE(count != nullptr);
    for (const Case& test : cases) {
        SystemAllocator allocator;
        TypeRegistry types(allocator);
        FieldSchema field = *count;
        FieldNetMeta net;
        field.net = &net;
        RuntimeTypeOps ops = GeneratedType<ReplicatedOwner>::Ops();
        RuntimeFieldOps fieldOps;
        for (const RuntimeFieldOps& candidate : ops.fields) {
            if (candidate.fieldId == field.id) {
                fieldOps = candidate;
            }
        }

        test.apply(field, net, fieldOps);
        TypeSchema schema = original;
        schema.fields = Span<const FieldSchema>(&field, 1);
        ops.fields = Span<const RuntimeFieldOps>(&fieldOps, 1);
        auto token = types.Register(schema, Move(ops));
        const bool expected = StringView(test.name) == StringView("nothing wrong");
        if (static_cast<bool>(token) != expected) {
            printf("  case: %s\n", test.name);
        }

        CHECK(static_cast<bool>(token) == expected);
        CHECK(token || token.Error() == ErrorCode::InvalidArgument);
    }
}

// 파생이 기반과 다른 지정자로 같은 필드를 싣지 못한다.
TEST(ReplicatedField_InheritedBlocksMustMatch) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(generated::CoreTypeBindings::RegisterModuleTypes(fixture.bindings));
    REQUIRE(GeneratedType<ReplicatedStance>::Register(fixture.types));
    REQUIRE(GeneratedType<ReplicatedHit>::Register(fixture.types));
    REQUIRE(GeneratedType<ReplicatedModel>::Register(fixture.types));
    TypeSchema schema = GeneratedType<ReplicatedModelChild>::Schema();
    Array<FieldSchema> fields(allocator);
    FieldNetMeta changed;
    for (const FieldSchema& field : schema.fields) {
        REQUIRE(fields.TryPushBack(field));
        if (StringView(field.name.Data(), field.name.Size()) == StringView("team")) {
            changed = *field.net;
            changed.condition = NetFieldCondition::None;
            fields[fields.Size() - 1].net = &changed;
        }
    }

    schema.fields = fields.View();
    auto token = fixture.types.Register(schema, GeneratedType<ReplicatedModelChild>::Ops());
    CHECK(!token && token.Error() == ErrorCode::TypeMismatch);
}

} // namespace replicated_field_tests_file

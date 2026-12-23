#include "NetValueTestSupport.h"

#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>
#include <CoreTypeBindings/CoreTypeBindings.module.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetReplication/NetTypeSchema.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/NFailAllocator.h>

#include <stdio.h>

namespace rocks::net::test {
namespace net_type_schema_tests_file {

using reflection_fixture::ReplicatedBits;
using reflection_fixture::ReplicatedHit;
using reflection_fixture::ReplicatedModel;
using reflection_fixture::ReplicatedModelChild;
using reflection_fixture::ReplicatedOwner;
using reflection_fixture::ReplicatedStance;
using reflection_fixture::ReplicatedSwitch;

struct Scene {
    Scene() noexcept : types(allocator), bindings(types, allocator) {
        REQUIRE(generated::CoreTypeBindings::RegisterModuleTypes(bindings));
        REQUIRE(GeneratedType<ReplicatedStance>::Register(types));
        REQUIRE(GeneratedType<ReplicatedHit>::Register(types));
        auto registered = GeneratedType<ReplicatedModel>::Register(types);
        REQUIRE(registered);
        model = registered.Value();
        auto refused = GeneratedType<ReplicatedOwner>::Register(types);
        REQUIRE(refused);
        owner = refused.Value();
        REQUIRE(GeneratedType<ReplicatedBits>::Register(types));
        REQUIRE(GeneratedType<ReplicatedSwitch>::Register(types));
    }

    template <class T>
    TypeLease Acquire() noexcept {
        auto lease = types.Acquire(TypeIdOf<T>());
        CHECK(lease);
        return Move(lease.Value());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration bindings;
    TypeRegistrationToken model{};
    TypeRegistrationToken owner{};
};

usize FieldNamed(const NetSchema& schema, StringView name) noexcept {
    for (usize index = 0; index < schema.Fields().Size(); ++index) {
        if (schema.Fields()[index].name == name) {
            return index;
        }
    }

    CHECK(false);
    return 0;
}

TEST(NetTypeSchema_DescribesARegisteredClass) {
    Scene scene;
    const TypeLease lease = scene.Acquire<ReplicatedModel>();
    NetSchemaFailure failure;
    auto made = NetTypeSchema::TryMake(lease, &failure);
    if (!made) {
        printf("  %.*s: %s\n", static_cast<int>(failure.field.ByteCount()), failure.field.Data(),
               failure.reason);
    }

    REQUIRE(made);
    const NetTypeSchema& type = *made.Value();
    const NetSchema& schema = type.Schema();
    CHECK(schema.Name() == lease.Name() && schema.Type() == lease.Id());
    // splitHit이 멤버 셋으로 나뉜다. EditorOnly 멤버는 없다.
    REQUIRE(schema.Fields().Size() == lease.NetFieldCount() + 2);
    const auto node = [&](StringView name) noexcept -> const NetValueNode& {
        return schema.FieldNode(FieldNamed(schema, name));
    };
    CHECK(node("health").form == NetValueForm::RangedInteger && node("health").maxBits == 8);
    CHECK(node("stance").form == NetValueForm::Enumeration && node("stance").maxBits == 2);
    CHECK(node("velocity").math == NetMathType::Vec3d);
    CHECK(node("aim").observed.kind == NetEncodingKind::Direction);
    CHECK(node("facing").form == NetValueForm::Rotation);
    CHECK(node("look").observed.kind == NetEncodingKind::Short);
    CHECK(node("lastHit").form == NetValueForm::Struct && node("lastHit").childCount == 3);
    CHECK(node("scores").maxCount == 8);
    CHECK(node("tags").maxCount == 16); // MaxElements가 기본 상한보다 작다
    CHECK(node("slots").maxCount == 3);
    CHECK(node("partner").form == NetValueForm::Object);

    // Transform의 멤버는 회전, 위치, 크기 순서다.
    const NetValueNode& placement = node("placement");
    REQUIRE(placement.childCount == 3);
    CHECK(schema.Nodes()[placement.firstChild].form == NetValueForm::Rotation);
    CHECK(schema.Nodes()[placement.firstChild].observed.bits == 12);
    CHECK(schema.Nodes()[placement.firstChild + 1].observed.kind == NetEncodingKind::Step);
    CHECK(schema.Nodes()[placement.firstChild + 2].observed.kind == NetEncodingKind::Full);

    // 복제 번호와 schema 번호다.
    const FieldSchema& split =
        lease.Schema()
            .fields[lease.NetFieldAt(schema.Fields()[FieldNamed(schema, "point")].source)];
    CHECK(StringView(split.name.Data(), split.name.Size()) == StringView("splitHit"));
    const NetTypeSchema::FieldRange range = type.SchemaFields(lease.NetFieldIndex(split.id));
    CHECK(range.count == 3 && range.first == schema.Fields()[range.first].source);
    CHECK(type.SchemaFields(0).first == 0 && type.SchemaFields(0).count == 1);
    CHECK(type.OnReplicated(0) != nullptr);
    CHECK(type.OnReplicated(lease.NetFieldIndex(split.id)) == nullptr);
}

TEST(NetTypeSchema_ObjectsRoundTripThroughState) {
    Scene scene;
    REQUIRE(GeneratedType<ReplicatedModelChild>::Register(scene.types));
    ObjectRegistry registry(scene.allocator, scene.types, {0x4e54, 1});
    const ObjectAccessContext access = registry.OwnerAccess();
    {
        auto first = registry.NewObject<ReplicatedModelChild>(
            access, TypeIdOf<ReplicatedModelChild>(), {}, {});
        auto second = registry.NewObject<ReplicatedModelChild>(
            access, TypeIdOf<ReplicatedModelChild>(), {}, {});
        REQUIRE(first && second);
        auto firstBorrow = registry.Resolve<ReplicatedModelChild>(access, first.Value().Handle());
        auto secondBorrow = registry.Resolve<ReplicatedModelChild>(access, second.Value().Handle());
        REQUIRE(firstBorrow && secondBorrow);
        auto firstObject = firstBorrow.Value().Get();
        auto secondObject = secondBorrow.Value().Get();
        REQUIRE(firstObject && secondObject);
        ReplicatedModelChild& source = *firstObject.Value();
        ReplicatedModelChild& target = *secondObject.Value();
        source.health = 73;
        source.ammo = 512;
        source.stance = ReplicatedStance::Prone;
        source.velocity = Vec3d(100.25, -3.5, 0.0);
        source.shield = -9;
        source.armored = true;
        source.slots[2] = 200;
        source.placement.translation = Vec3d(10.0, 20.0, 30.0);
        source.placement.scale = Vec3d(2.0, 2.0, 2.0);
        source.marker.Emplace(1.0f, 2.0f, 3.0f);
        source.splitHit.damage = 40;
        REQUIRE(source.splitHit.bones.TryPushBack(uint8{5}));
        REQUIRE(source.title.TryAssign("Captain"));
        REQUIRE(source.scores.TryPushBack(-10));
        REQUIRE(source.tags.Add(77));
        String nickname(scene.allocator);
        REQUIRE(nickname.TryAssign("low"));
        REQUIRE(source.names.Insert(ReplicatedStance::Crouch, Move(nickname)));
        source.partner = WeakObjectRef<ReplicatedModel>(second.Value().Handle());

        auto made = NetTypeSchema::TryMake(scene.Acquire<ReplicatedModelChild>());
        REQUIRE(made);
        const NetTypeSchema& type = *made.Value();
        const NetSchema& schema = type.Schema();
        Array<uint64> state(scene.allocator);
        REQUIRE(state.TryResize(schema.StateSize() / sizeof(uint64)));
        const Span<uint8> bytes(reinterpret_cast<uint8*>(state.Data()), schema.StateSize());
        schema.InitializeState(bytes);
        PlainReferences references;
        const NetValueContext context{.references = &references,
                                      .valueAllocator = &scene.allocator};
        for (usize field = 0; field < schema.Fields().Size(); ++field) {
            CHECK(schema.Quantize(field, type.Value(source, field), bytes, context));
            CHECK(schema.Dequantize(field, bytes, type.Value(target, field), context));
        }

        CHECK(target.health == 73 && target.ammo == 512 && target.shield == -9 && target.armored);
        CHECK(target.stance == ReplicatedStance::Prone && target.slots[2] == 200);
        CHECK(target.velocity.x > 100.24 && target.velocity.x < 100.26);
        CHECK(target.placement.translation.y > 19.99 && target.placement.translation.y < 20.01);
        CHECK(target.placement.scale.x == 2.0);
        CHECK(target.marker.HasValue() && target.marker.Value().z == 3.0f);
        CHECK(target.splitHit.damage == 40 && target.splitHit.bones.Size() == 1 &&
              target.splitHit.bones[0] == 5);
        CHECK(target.title.View() == StringView("Captain"));
        CHECK(target.scores.Size() == 1 && target.scores[0] == -10);
        CHECK(target.tags.Contains(77));
        const String* name = target.names.Find(ReplicatedStance::Crouch);
        CHECK(name != nullptr && name->View() == StringView("low"));
        CHECK(target.partner.Handle() == second.Value().Handle());
        schema.ReleaseState(bytes);
    }

    REQUIRE(registry.Shutdown(access));
}

TEST(NetTypeSchema_SaysWhichFieldCannotBeReplicated) {
    Scene scene;
    NetSchemaFailure failure;
    const TypeLease owner = scene.Acquire<ReplicatedOwner>();
    auto made = NetTypeSchema::TryMake(owner, &failure);
    CHECK(!made && made.Error() == ErrorCode::Unsupported);
    CHECK(failure.field == StringView("model") && StringView(failure.reason).ByteCount() != 0);
    const TypeLease bits = scene.Acquire<ReplicatedSwitch>();
    made = NetTypeSchema::TryMake(bits, &failure);
    CHECK(!made && made.Error() == ErrorCode::Unsupported);
    CHECK(failure.field == StringView("bits") && failure.member == StringView("open"));
    auto hit = scene.types.AcquireValueType(TypeIdOf<ReplicatedHit>(), TypeKind::Struct);
    REQUIRE(hit);
    CHECK(NetTypeSchema::TryMake(hit.Value()).Error() == ErrorCode::InvalidArgument);
    CHECK(NetTypeSchema::TryMake(TypeLease()).Error() == ErrorCode::InvalidArgument);
}

TEST(NetTypeSchema_AllocationFailuresLeaveNothingBehind) {
    Scene scene;
    const TypeLease lease = scene.Acquire<ReplicatedModel>();
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    bool succeeded = false;
    for (uint32 attempt = 1; attempt < 2000 && !succeeded; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto made = NetTypeSchema::TryMake(lease);
        failing.DisableFailure();
        succeeded = static_cast<bool>(made);
        CHECK(made || made.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(succeeded);
    CHECK(system.Stats().liveAllocations == 0);
}

TEST(NetTypeSchema_CacheFollowsRegistrations) {
    Scene scene;
    NetSchemaCache cache;
    SharedPtr<const NetTypeSchema> old;
    {
        const TypeLease lease = scene.Acquire<ReplicatedModel>();
        auto first = cache.Find(lease);
        auto again = cache.Find(lease);
        REQUIRE(first && again);
        CHECK(first.Value().Get() == again.Value().Get() && cache.Count() == 1);
        old = first.Value();
        // 실패도 기억한다.
        const TypeLease owner = scene.Acquire<ReplicatedOwner>();
        CHECK(cache.Find(owner).Error() == ErrorCode::Unsupported);
        CHECK(cache.Find(owner).Error() == ErrorCode::Unsupported && cache.Count() == 2);
        CHECK(cache.Find(TypeLease()).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(cache.Trim() == 0);
    auto next = scene.types.RegisterRevision(scene.model, GeneratedType<ReplicatedModel>::Schema(),
                                             GeneratedType<ReplicatedModel>::Ops());
    REQUIRE(next);
    {
        const TypeLease lease = scene.Acquire<ReplicatedModel>();
        auto made = cache.Find(lease);
        REQUIRE(made);
        CHECK(made.Value().Get() != old.Get());
        CHECK(made.Value()->Schema().Hash() == old->Schema().Hash());
        // 옛 schema는 쥔 쪽이 놓을 때까지 읽을 수 있다.
        CHECK(old->Schema().Fields().Size() == made.Value()->Schema().Fields().Size());
    }

    old = {};
    // 캐시가 lease를 쥐므로 놓아야 등록을 풀 수 있다. 만들지 못한 타입도 같다.
    CHECK(scene.types.Unregister(scene.owner).Error() == ErrorCode::Busy);
    CHECK(scene.types.Unregister(next.Value()).Error() == ErrorCode::Busy);
    cache.Clear();
    CHECK(cache.Count() == 0);
    CHECK(scene.types.Unregister(scene.owner));
    CHECK(scene.types.Unregister(next.Value()));
}

TEST(NetTypeSchema_TrimDropsReplacedTypes) {
    Scene scene;
    NetSchemaCache cache;
    REQUIRE(cache.Find(scene.Acquire<ReplicatedModel>()));
    REQUIRE(scene.types.RegisterRevision(scene.model, GeneratedType<ReplicatedModel>::Schema(),
                                         GeneratedType<ReplicatedModel>::Ops()));
    CHECK(cache.Trim() == 1 && cache.Count() == 0);
}

TEST(NetTypeSchema_TextShowsEveryField) {
    Scene scene;
    auto made = NetTypeSchema::TryMake(scene.Acquire<ReplicatedModel>());
    REQUIRE(made);
    StringBuilder<> text(scene.allocator);
    REQUIRE(DescribeSchema(made.Value()->Schema(), text));
    const StringView view = text.View();
    for (const NetSchemaField& field : made.Value()->Schema().Fields()) {
        CHECK(view.Contains(field.name));
    }

    CHECK(view.Contains("0 health: ranged integer, at most 8 bits\n"));
    CHECK(view.Contains("ammo: integer, at most 24 bits, OwnerOnly\n"));
    CHECK(view.Contains("by 0.01, group Allies"));
    CHECK(view.Contains("predicted"));
    CHECK(view.Contains("vectors not reduced: 1")); // marker의 원소
    CHECK(view.Contains("split from field"));
    CHECK(view.Contains("hash "));
}

} // namespace net_type_schema_tests_file
} // namespace rocks::net::test

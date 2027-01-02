#include "NetValueTestSupport.h"

#include <ReflectionTestFixtures/InstancedStructFixture.generated.h>
#include <ReflectionTestFixtures/NetInputFixture.generated.h>
#include <CoreTypeBindings/CoreTypeBindings.module.generated.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetReplication/NetInputSchema.h>
#include <NetReplication/NetSchemaTable.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/NFailAllocator.h>

namespace rocks::net::test {
namespace net_input_schema_tests_file {

using reflection_fixture::InputFire;
using reflection_fixture::InputMove;
using reflection_fixture::InputPress;
using reflection_fixture::InputTooLarge;
using reflection_fixture::ReplicatedModel;
using reflection_fixture::ReplicatedStance;

// 등록을 고친 InputMove 하나를 더할 수 있다.
struct Scene {
    explicit Scene(const TypeSchema* move = nullptr,
                   void (*construct)(void*, Allocator&) noexcept = nullptr) noexcept
        : types(allocator), bindings(types, allocator) {
        REQUIRE(generated::CoreTypeBindings::RegisterModuleTypes(bindings));
        REQUIRE(GeneratedType<ReplicatedStance>::Register(types));
        REQUIRE(GeneratedType<reflection_fixture::ReplicatedHit>::Register(types));
        REQUIRE(GeneratedType<ReplicatedModel>::Register(types));
        REQUIRE(GeneratedType<InputPress>::Register(types));
        if (move == nullptr && construct == nullptr) {
            REQUIRE(GeneratedType<InputMove>::Register(types));
            REQUIRE(GeneratedType<InputFire>::Register(types));
            REQUIRE(GeneratedType<InputTooLarge>::Register(types));
            return;
        }

        RuntimeStructOps ops = GeneratedType<InputMove>::Ops();
        ops.construct = construct != nullptr ? construct : ops.construct;
        REQUIRE(types.RegisterStruct(move != nullptr ? *move : GeneratedType<InputMove>::Schema(),
                                     Move(ops)));
    }

    template <class T>
    TypeLease Acquire() noexcept {
        auto lease = types.AcquireValueType(TypeIdOf<T>(), TypeKind::Struct);
        CHECK(lease);
        return Move(lease.Value());
    }

    template <class T>
    SharedPtr<const NetInputSchema> Make() noexcept {
        NetSchemaFailure failure;
        auto made = NetInputSchema::TryMake(Acquire<T>(), &failure);
        CHECK(made);
        CHECK((failure.field.IsEmpty() && failure.member.IsEmpty()));
        return made ? made.Value() : SharedPtr<const NetInputSchema>{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration bindings;
};

struct State {
    explicit State(const NetInputSchema& schema) noexcept {
        REQUIRE(schema.StateSize() <= sizeof(cells));
        schema.SetNeutral(Bytes());
    }

    Span<uint8> Bytes() noexcept {
        return Span<uint8>(reinterpret_cast<uint8*>(cells), sizeof(cells));
    }

    uint64 cells[64]{};
};

usize FieldNamed(const NetInputSchema& schema, StringView name) noexcept {
    const Span<const NetSchemaField> fields = schema.Schema().Fields();
    for (usize index = 0; index < fields.Size(); ++index) {
        if (fields[index].name == name) {
            return index;
        }
    }

    CHECK(false);
    return 0;
}

TEST(NetInputSchema_KnowsTheMembersAndTheirEdges) {
    Scene scene;
    const auto fire = scene.Make<InputFire>();
    REQUIRE(fire);
    // 물려받은 멤버도 들고, 눌림 표시도 따라온다.
    REQUIRE(fire->Schema().Fields().Size() == 8);
    for (const StringView name :
         {"forward", "jump", "sprint", "look", "stance", "throttle", "fire", "target"}) {
        const bool isEdge = name == StringView("jump") || name == StringView("fire");
        CHECK(fire->EdgeFields().Test(FieldNamed(*fire, name)) == isEdge);
    }

    const auto move = scene.Make<InputMove>();
    REQUIRE(move);
    CHECK((move->Schema().Fields().Size() == 6 && move->MaxBits() < fire->MaxBits()));
    CHECK((fire->MaxBits() <= NetMaxInputBits && !(move->Hash() == fire->Hash())));
    CHECK(move->Hash() == scene.Make<InputMove>()->Hash());
    CHECK(move->Type().Id() == TypeIdOf<InputMove>());

    // 중립은 0이 아니라 기본값이다.
    State state(*fire);
    PlainReferences references;
    const NetValueContext context{.references = &references};
    InputFire neutral;
    neutral.throttle = 9.0f;
    neutral.fire.number = 5;
    neutral.jump = true;
    REQUIRE(fire->Store(state.Bytes(), &neutral, context));
    CHECK((neutral.throttle == 0.25f && neutral.fire.number == -1 && !neutral.jump));
    CHECK(!fire->HasEdge(state.Bytes()));
}

TEST(NetInputSchema_CarriesTheReducedValue) {
    Scene scene;
    const auto schema = scene.Make<InputFire>();
    REQUIRE(schema);
    PlainReferences references;
    const NetValueContext context{.references = &references};
    InputFire input;
    input.forward = 0.123f;
    input.jump = true;
    input.sprint = true;
    input.look = Rotator<float>(10.0f, 200.0f, 0.0f);
    input.stance = ReplicatedStance::Prone;
    input.throttle = -3.5f;
    input.fire.number = 42;
    input.fire.aim = Vec3(1.004f, -2.0f, 3.0f);
    input.target =
        WeakObjectRef<ReplicatedModel>(ObjectHandle{.registry = 12, .slot = 7, .generation = 3});
    references.lastAllowedPlaced = true;
    State sent(*schema);
    REQUIRE(schema->Capture(&input, sent.Bytes(), context));
    CHECK(!references.lastAllowedPlaced); // 번호로만 싣는다

    uint8 bytes[NetMaxInputBits / 8 + 1]{};
    NetBitWriter writer{Span<uint8>(bytes)};
    schema->Write(sent.Bytes(), writer, context);
    CHECK((!writer.HasOverflowed() && writer.BitPosition() <= NetMaxInputBits));
    NetBitReader reader(writer.View());
    State received(*schema);
    CHECK(!schema->IsSame(sent.Bytes(), received.Bytes()));
    REQUIRE(schema->Read(reader, received.Bytes(), context));
    CHECK(schema->IsSame(sent.Bytes(), received.Bytes()));

    // 두 쪽이 같은 값으로 시뮬레이션한다.
    InputFire here;
    InputFire there;
    REQUIRE(schema->Store(sent.Bytes(), &here, context));
    REQUIRE(schema->Store(received.Bytes(), &there, context));
    CHECK((here.forward == there.forward && here.look == there.look &&
           here.fire.aim == there.fire.aim && here.throttle == there.throttle));
    CHECK((there.forward > 0.119f && there.forward < 0.121f));
    CHECK((there.jump && there.sprint && there.stance == ReplicatedStance::Prone));
    CHECK((there.throttle == -3.5f && there.fire.number == 42));
    CHECK(there.target.Handle() == input.target.Handle());
    // 줄인 값을 다시 줄여도 그대로다.
    State again(*schema);
    REQUIRE(schema->Capture(&there, again.Bytes(), context));
    CHECK(schema->IsSame(again.Bytes(), sent.Bytes()));

    // 이쪽에 없는 대상은 null이다.
    references.missingObjects = true;
    REQUIRE(schema->Store(received.Bytes(), &there, context));
    CHECK(there.target.Handle().IsNull());
}

TEST(NetInputSchema_SeparatesPressesFromHolds) {
    Scene scene;
    const auto schema = scene.Make<InputFire>();
    REQUIRE(schema);
    PlainReferences references;
    const NetValueContext context{.references = &references};
    const auto capture = [&](const InputFire& input, State& state) noexcept {
        REQUIRE(schema->Capture(&input, state.Bytes(), context));
    };
    InputFire input;
    input.sprint = true;
    input.throttle = 1.0f;
    State held(*schema);
    capture(input, held);
    CHECK(!schema->HasEdge(held.Bytes()));

    // 딸린 값만 기본값과 달라도 눌린 것이다.
    input.fire.aim = Vec3(0.0f, 1.0f, 0.0f);
    State pressed(*schema);
    capture(input, pressed);
    CHECK(schema->HasEdge(pressed.Bytes()));
    State cleared = pressed;
    schema->ClearEdges(cleared.Bytes());
    CHECK((!schema->HasEdge(cleared.Bytes()) && schema->IsSame(cleared.Bytes(), held.Bytes())));

    // 눌림만 옮기고 누르고 있는 값은 그대로 둔다.
    InputFire next;
    next.jump = true;
    next.forward = -1.0f;
    State target(*schema);
    capture(next, target);
    schema->CopyEdges(pressed.Bytes(), target.Bytes());
    InputFire moved;
    REQUIRE(schema->Store(target.Bytes(), &moved, context));
    CHECK((!moved.jump && moved.fire.aim == input.fire.aim));
    CHECK((moved.forward == -1.0f && !moved.sprint && moved.throttle == 0.25f));
}

TEST(NetInputSchema_RefusesWhatAnInputCannotHold) {
    Scene scene;
    NetSchemaFailure failure;
    CHECK(NetInputSchema::TryMake(scene.Acquire<InputTooLarge>(), &failure).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK((failure.field == StringView("InputTooLarge") && failure.member.IsEmpty()));
    CHECK(NetInputSchema::TryMake(scene.Acquire<InputPress>(), &failure).Error() ==
          ErrorCode::InvalidArgument);
    auto model = scene.types.Acquire(TypeIdOf<ReplicatedModel>());
    REQUIRE(model);
    CHECK(NetInputSchema::TryMake(model.Value(), &failure).Error() == ErrorCode::InvalidArgument);
    CHECK(NetInputSchema::TryMake(TypeLease{}).Error() == ErrorCode::InvalidArgument);

    // 메타컴파일러를 거치지 않은 등록이 컨테이너나 강한 참조를 담았다.
    const auto refuses = [](TypeSchema schema, RuntimeStructOps ops, StringView member) noexcept {
        schema.flags = schema.flags | static_cast<uint32>(TypeFlags::NetInput);
        SystemAllocator allocator;
        TypeRegistry types(allocator);
        ModuleRegistration bindings(types, allocator);
        CHECK(generated::CoreTypeBindings::RegisterModuleTypes(bindings));
        CHECK(types.RegisterStruct(schema, Move(ops)));
        auto lease = types.AcquireValueType(schema.id, TypeKind::Struct);
        NetSchemaFailure refused;
        CHECK((lease &&
               NetInputSchema::TryMake(lease.Value(), &refused).Error() == ErrorCode::Unsupported));
        CHECK(refused.member == member);
    };
    using Hit = GeneratedType<reflection_fixture::ReplicatedHit>;
    using Holder = GeneratedType<reflection_fixture::InstancedRefHolder>;
    refuses(Hit::Schema(), Hit::Ops(), "bones");
    refuses(Holder::Schema(), Holder::Ops(), "target");
}

TEST(NetInputSchema_RefusesBrokenBits) {
    Scene scene;
    const auto schema = scene.Make<InputMove>();
    REQUIRE(schema);
    const NetValueContext context;
    InputMove input;
    input.throttle = 2.0f;
    State state(*schema);
    REQUIRE(schema->Capture(&input, state.Bytes(), context));
    uint8 bytes[NetMaxInputBits / 8 + 1]{};
    NetBitWriter writer{Span<uint8>(bytes)};
    schema->Write(state.Bytes(), writer, context);

    // 어디서 잘려도 읽지 못한다.
    const auto size = (writer.BitPosition() + 7) / 8;
    for (usize cut = 0; cut < size; ++cut) {
        NetBitReader reader(Span<const uint8>(bytes, cut));
        State received(*schema);
        CHECK(schema->Read(reader, received.Bytes(), context).Error() == ErrorCode::CorruptData);
        CHECK(reader.HasFailed());
    }

    // 줄이지 않는 실수의 NaN이다. 그 bit를 찾아 바꾼다.
    const usize throttle = FieldNamed(*schema, "throttle");
    uint8 broken[NetMaxInputBits / 8 + 1]{};
    NetBitWriter edited{Span<uint8>(broken)};
    for (usize field = 0; field < schema->Schema().Fields().Size(); ++field) {
        if (field == throttle) {
            edited.WriteFloat(platform::BitCast<float>(uint32{0x7FC00000}));
        } else {
            schema->Schema().Write(field, state.Bytes(), edited, NetAudience::Observer, context);
        }
    }

    NetBitReader reader(edited.View());
    State received(*schema);
    CHECK(schema->Read(reader, received.Bytes(), context).Error() == ErrorCode::CorruptData);
}

// 배치가 같아도 눌림 표시나 기본값이 다른 빌드끼리는 붙지 않는다.
TEST(NetInputSchema_HashCoversTheEdgesAndTheNeutralValue) {
    Scene scene;
    const auto known = scene.Make<InputMove>();
    REQUIRE(known);

    const TypeSchema& original = GeneratedType<InputMove>::Schema();
    FieldSchema fields[8]{};
    REQUIRE(original.fields.Size() <= 8);
    for (usize index = 0; index < original.fields.Size(); ++index) {
        fields[index] = original.fields[index];
        if (fields[index].net != nullptr && fields[index].net->edge) {
            fields[index].net = nullptr;
        }
    }

    TypeSchema plain = original;
    plain.fields = Span<const FieldSchema>(fields, original.fields.Size());
    Scene unmarked(&plain);
    const auto other = unmarked.Make<InputMove>();
    REQUIRE(other);
    CHECK((other->EdgeFields().IsEmpty() && other->Schema().Hash() == known->Schema().Hash()));
    CHECK(!(other->Hash() == known->Hash()));

    Scene retuned(nullptr, [](void* memory, Allocator&) noexcept {
        auto* made = new (memory) InputMove();
        made->throttle = 0.5f;
    });
    const auto tuned = retuned.Make<InputMove>();
    REQUIRE(tuned);
    CHECK((tuned->Schema().Hash() == known->Schema().Hash() && !(tuned->Hash() == known->Hash())));
}

TEST(NetInputSchema_AllocationFailuresLeaveNothingBehind) {
    Scene scene;
    const TypeLease lease = scene.Acquire<InputFire>();
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    bool succeeded = false;
    for (uint32 attempt = 1; attempt < 1000 && !succeeded; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto made = NetInputSchema::TryMake(lease);
        failing.DisableFailure();
        succeeded = static_cast<bool>(made);
        CHECK(made || made.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(succeeded);
    CHECK(system.Stats().liveAllocations == 0);
}

TEST(NetSchemaTable_KeepsTheInputsInOrder) {
    Scene scene;
    const auto move = scene.Make<InputMove>();
    const auto fire = scene.Make<InputFire>();
    const SharedPtr<const NetInputSchema> inputs[] = {move, fire};
    const SharedPtr<const NetInputSchema> turned[] = {fire, move};
    auto table = NetSchemaTable::TryMake({}, inputs);
    auto other = NetSchemaTable::TryMake({}, turned);
    REQUIRE(table && other);
    REQUIRE(table.Value().Inputs().Size() == 2);
    CHECK((table.Value().Inputs()[0].Get() == other.Value().Inputs()[0].Get() &&
           table.Value().Count() == 0));
    CHECK(table.Value().FindInput(TypeIdOf<InputMove>()).Get() == move.Get());
    CHECK(table.Value().FindInput(TypeIdOf<InputFire>()).Get() == fire.Get());
    CHECK(!table.Value().FindInput(TypeIdOf<InputPress>()));
    const SharedPtr<const NetInputSchema> twice[] = {move, move};
    CHECK(NetSchemaTable::TryMake({}, twice).Error() == ErrorCode::InvalidArgument);
    const SharedPtr<const NetInputSchema> missing[] = {move, {}};
    CHECK(NetSchemaTable::TryMake({}, missing).Error() == ErrorCode::InvalidArgument);
}

} // namespace net_input_schema_tests_file
} // namespace rocks::net::test

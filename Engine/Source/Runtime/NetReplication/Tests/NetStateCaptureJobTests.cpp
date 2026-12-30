#include "NetReplicationTestSupport.h"
#include "NetValueTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Core/Optional.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetJobRunner.h>
#include <NetBase/Tests/NetJobWorkers.h>
#include <Base/NumericLimits.h>
#include <NetReplication/NetStateCapture.h>
#include <Platform/FloatingPointEnvironment.h>
#include <Platform/Process.h>
#include <TestSupport/HostFailure.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/ProcessProbe.h>
#include <string.h>

// 양자화를 작업으로 나눈 것의 시험이다(Docs/Design/GameNetworking 7.37절). 나눈 채로 전체가 맞게
// 도는지는 NetServerWholeRandomTests.cpp가 본다.
namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

namespace rocks::net::test {
namespace net_state_capture_job_tests_file {

using namespace reflection_fixture;
using rocks::test::NFailAllocator;

constexpr uint32 JobObjects = 64;
constexpr uint32 BatchObjects = 64 * JobObjects;

// 가리키는 것을 물을 때 시험이 끼어든다.
class HookedReferences final : public NetReferenceCodec {
public:
    Result<NetObjectReference> FindObject(ObjectHandle object, bool allowPlaced) noexcept override {
        if (onFind != nullptr) {
            onFind(user);
        }

        return plain.FindObject(object, allowPlaced);
    }

    Result<ObjectHandle> ObjectOf(const NetObjectReference& reference,
                                  TypeId type) noexcept override {
        return plain.ObjectOf(reference, type);
    }

    bool HasObject(const NetObjectReference& reference) noexcept override {
        return plain.HasObject(reference);
    }

    void WriteObject(NetBitWriter& writer, const NetObjectReference& reference) noexcept override {
        plain.WriteObject(writer, reference);
    }

    Result<NetObjectReference> ReadObject(NetBitReader& reader) noexcept override {
        return plain.ReadObject(reader);
    }

    NetPlacedName PlacedNameOf(const NetObjectReference& reference) noexcept override {
        return plain.PlacedNameOf(reference);
    }

    Result<void> CheckName(Name name) noexcept override {
        return plain.CheckName(name);
    }

    void WriteName(NetBitWriter& writer, Name name) noexcept override {
        plain.WriteName(writer, name);
    }

    Result<Name> ReadName(NetBitReader& reader) noexcept override {
        return plain.ReadName(reader);
    }

    void WriteAsset(NetBitWriter& writer, AssetId asset) noexcept override {
        plain.WriteAsset(writer, asset);
    }

    Result<AssetId> ReadAsset(NetBitReader& reader) noexcept override {
        return plain.ReadAsset(reader);
    }

    void WriteClass(NetBitWriter& writer, TypeId type) noexcept override {
        plain.WriteClass(writer, type);
    }

    Result<TypeId> ReadClass(NetBitReader& reader) noexcept override {
        return plain.ReadClass(reader);
    }

    Result<void> CheckClass(TypeId type, TypeId base) noexcept override {
        return plain.CheckClass(type, base);
    }

    NameLease TextOf(Name name) noexcept override {
        return plain.TextOf(name);
    }

    NetObjectReference FindNoted(ObjectHandle object) const noexcept override {
        return knows && !plain.missingObjects
                   ? NetObjectReference{.object = NetObjectId(object.slot + 1, 0),
                                        .part = object.generation}
                   : NetObjectReference{};
    }

    bool IsNotedName(Name) const noexcept override {
        return knows;
    }

    bool IsNotedAsset(AssetId) const noexcept override {
        return knows;
    }

    bool IsNotedClass(TypeId) const noexcept override {
        return knows;
    }

    PlainReferences plain;
    // 거짓이면 표에 아직 아무것도 없는 것처럼 군다.
    bool knows = false;
    void (*onFind)(void* user) noexcept = nullptr;
    void* user = nullptr;
};

RegistryOptions NamedBy(NamePool& names) noexcept {
    RegistryOptions options;
    options.names = &names;
    return options;
}

// 권한 쪽의 등록부, 저장소, 양자화다. schema의 표는 저마다라 처음 알린 것도 저마다 센다.
struct Rig {
    explicit Rig(ReplicationTypes& from) noexcept
        : types(from), registry(from.allocator, from.types, {0x4e534a42, 1}, NamedBy(from.names)) {
        REQUIRE(stats.TryInitialize(NetStatScope::Host));
        REQUIRE(capture.TryAttach());
    }

    template <class T>
    RootRef<T> Make() noexcept {
        auto created = registry.NewObject<T>(access, TypeIdOf<T>(), {}, {});
        CHECK(created);
        return created ? Move(created.Value()) : RootRef<T>();
    }

    template <class T>
    T& Get(const RootRef<T>& root) noexcept {
        auto borrow = registry.Resolve<T>(access, root.Handle());
        CHECK(borrow);
        return *borrow.Value().Get().Value();
    }

    NetStateRef Add(ObjectHandle object) noexcept {
        auto added = capture.Add(object, NetStateOrigin::Spawned, context);
        CHECK(added);
        return added ? added.Value() : NetStateRef{};
    }

    usize FieldOf(NetStateRef ref, StringView name) noexcept {
        const Span<const NetSchemaField> fields = store.Type(ref)->Schema().Fields();
        for (usize index = 0; index < fields.Size(); ++index) {
            if (fields[index].name == name) {
                return index;
            }
        }

        CHECK(false);
        return 0;
    }

    ReplicationTypes& types;
    HookedReferences references;
    ObjectRegistry registry;
    ObjectAccessContext access = registry.OwnerAccess();
    NetSchemaCache schemas;
    NetStateStore store;
    NetStatBlock stats;
    NetValueContext context{.references = &references, .stats = &stats};
    NetStateCapture capture{registry, access, schemas, store};
};

enum class PlainWork : uint8 {
    Left,
    Same,
    Changed
};

// 작업이 필드 하나에 하는 일이다. 가리키는 대상의 기록은 보지 않는다.
struct PlainMaker {
    explicit PlainMaker(usize targets = 4) noexcept {
        REQUIRE(cell.targets.TryReserve(targets));
    }

    PlainWork Make(const NetSchema& schema, usize field, const void* value, Span<uint8> state,
                   const NetReferenceCodec* known = nullptr) noexcept {
        if (!schema.QuantizePlain(field, value, known, cell)) {
            return PlainWork::Left;
        }

        return schema.AdoptPlain(field, cell, state) ? PlainWork::Changed : PlainWork::Same;
    }

    NetPlainCell cell;
};

bool IsPlain(const NetSchema& schema, StringView name, StringView field) noexcept {
    for (usize index = 0; index < schema.Fields().Size(); ++index) {
        if (schema.Fields()[index].name == field) {
            return index < 64 && (schema.PlainFields() >> index & 1) != 0;
        }
    }

    printf("  no field %.*s in %.*s\n", static_cast<int>(field.ByteCount()), field.Data(),
           static_cast<int>(name.ByteCount()), name.Data());
    CHECK(false);
    return false;
}

// 무엇을 worker가 해 볼 수 있는지는 허용 목록이다. 할당하는 것은 하나도 들지 않는다. 참조와 이름은
// 표가 이미 알 때만 worker가 담지만 목록에는 든다.
TEST(NetSchema_PlainFieldsAreOnAList) {
    ReplicationTypes types;
    Rig rig(types);
    auto model = rig.Make<ReplicatedModel>();
    const NetSchema& fields = rig.store.Type(rig.Add(model.Handle()))->Schema();
    for (const StringView name :
         {StringView("health"), StringView("ammo"), StringView("team"), StringView("alertness"),
          StringView("stance"), StringView("velocity"), StringView("aim"), StringView("facing"),
          StringView("look"), StringView("placement"), StringView("marker"), StringView("slots")}) {
        CHECK(IsPlain(fields, "ReplicatedModel", name));
    }

    for (const StringView name :
         {StringView("title"), StringView("scores"), StringView("tags"), StringView("names"),
          StringView("lastHit"), StringView("hits"), StringView("caption")}) {
        CHECK(!IsPlain(fields, "ReplicatedModel", name));
    }

    CHECK(IsPlain(fields, "ReplicatedModel", "partner"));

    auto references = rig.Make<ReplicatedReferences>();
    const NetSchema& names = rig.store.Type(rig.Add(references.Handle()))->Schema();
    for (const StringView name :
         {StringView("count"), StringView("target"), StringView("title"), StringView("kind")}) {
        CHECK(IsPlain(names, "ReplicatedReferences", name));
    }

    for (const StringView name : {StringView("members"), StringView("named"), StringView("tags"),
                                  StringView("history"), StringView("icon")}) {
        CHECK(!IsPlain(names, "ReplicatedReferences", name));
    }

    auto links = rig.Make<ReplicatedLinks>();
    const NetSchema& strong = rig.store.Type(rig.Add(links.Handle()))->Schema();
    CHECK((IsPlain(strong, "ReplicatedLinks", "target") &&
           IsPlain(strong, "ReplicatedLinks", "pair")));
    for (const StringView name :
         {StringView("members"), StringView("named"), StringView("slots"), StringView("byKind")}) {
        CHECK(!IsPlain(strong, "ReplicatedLinks", name));
    }

    auto inventory = rig.Make<ReplicatedInventory>();
    const NetSchema& items = rig.store.Type(rig.Add(inventory.Handle()))->Schema();
    CHECK(items.PlainFields() == uint64{1} << 5); // coins만이다
}

struct Named {
    explicit Named(Allocator& allocator) noexcept : name(allocator) {
    }

    int32 first = 0;
    String name;
};

// 깊이 든 것, 크기의 경계, 번호의 경계다.
TEST(NetSchema_PlainFieldsHaveLimits) {
    const auto plainOf = [](const NetValueShape& shape) noexcept {
        FieldRig rig(shape);
        CHECK(rig.schema);
        return rig.schema && rig.schema->PlainFields() == 1;
    };
    const auto array = [](const NetValueShape& child, const RuntimeContainerOps* ops,
                          uint32 count) noexcept {
        return NetValueShape{.id = {2, 0},
                             .name = "items",
                             .kind = ValueKind::StaticArray,
                             .container = ops,
                             .elementCount = count,
                             .children = Span<const NetValueShape>(&child, 1)};
    };
    const NetValueShape byte{.kind = ValueKind::UInt8};
    CHECK(plainOf(array(byte, rocks::detail::ContainerOpsOf<uint8[256]>(), 256)));
    CHECK(!plainOf(array(byte, rocks::detail::ContainerOpsOf<uint8[257]>(), 257)));

    const FieldNetMeta few{.maxCount = 32};
    const NetValueShape members[] = {{.id = {10, 1},
                                      .name = "first",
                                      .kind = ValueKind::Int32,
                                      .address = &MemberAddress<&Named::first>},
                                     {.id = {10, 2},
                                      .name = "name",
                                      .kind = ValueKind::Utf8String,
                                      .net = &few,
                                      .address = &MemberAddress<&Named::name>}};
    const auto structure = [&](usize count) noexcept {
        return NetValueShape{.id = {1, 0},
                             .name = "item",
                             .kind = ValueKind::Struct,
                             .type = {20, 1},
                             .children = Span<const NetValueShape>(members, count)};
    };
    CHECK((plainOf(structure(1)) && !plainOf(structure(2))));
    const NetValueShape named = structure(2);
    CHECK(!plainOf(array(named, rocks::detail::ContainerOpsOf<Named[2]>(), 2)));
    const NetValueShape optional{.id = {2, 0},
                                 .name = "maybe",
                                 .kind = ValueKind::Optional,
                                 .container = rocks::detail::ContainerOpsOf<Optional<Named>>(),
                                 .children = Span<const NetValueShape>(&named, 1)};
    CHECK(!plainOf(optional));

    // 앞의 64개까지만 표시한다.
    NetValueShape many[66];
    for (uint32 index = 0; index < 66; ++index) {
        many[index] = {.id = {3, index + 1}, .name = "number", .kind = ValueKind::Int32};
    }

    const auto made = NetSchema::TryMake(
        {.type = Guid{1, 1}, .name = "Many", .fields = Span<const NetValueShape>(many, 66)});
    REQUIRE(made);
    CHECK(made.Value()->PlainFields() == ~uint64{0});
}

// 두 함수는 같은 상태를 만든다. 다른 것은 잘림을 알리는지뿐이다.
TEST(NetSchema_PlainQuantizingGivesTheSameState) {
    const FieldNetMeta meta{
        .hasRange = true, .integerMinimum = static_cast<uint64>(int64{-5}), .integerSpan = 10};
    const NetValueShape shape{
        .id = {1, 1}, .name = "score", .kind = ValueKind::Int32, .net = &meta};
    FieldRig rig(shape);
    REQUIRE(rig.schema);
    REQUIRE(TryRegisterNetReplicationStats());
    NetStatBlock stats;
    REQUIRE(stats.TryInitialize(NetStatScope::Host));
    rig.context.stats = &stats;
    uint64 clampedCount = 0;
    PlainMaker maker;
    for (const int32 value : {0, 3, 3, 9, 9, 7, -5, -100, 0}) {
        const auto usual = rig.schema->Quantize(0, &value, rig.Server(), rig.context);
        REQUIRE(usual);
        const PlainWork made = maker.Make(*rig.schema, 0, &value, rig.Client());
        const bool clamped = maker.cell.clamped;
        CHECK(made == (usual.Value() ? PlainWork::Changed : PlainWork::Same));
        CHECK(clamped == (value > 5 || value < -5));
        CHECK(rig.schema->IsSame(0, rig.Server(), rig.Client()));
        clampedCount += clamped ? 1 : 0;
        CHECK(rig.schema->ClampedCount(0) == clampedCount); // 부른 쪽이 알릴 때까지 세지 않는다
    }

    rig.schema->NoteClamped(0, rig.context);
    CHECK(rig.schema->ClampedCount(0) == clampedCount + 1);
    CHECK(stats.Total(StatQuantizeClamped) == clampedCount + 1);
}

// 형식마다 까다로운 값을 두 함수로 담아 상태의 byte를 견준다. 하나의 상태를 이어 쓰므로 앞의 값이
// 남아도 드러난다.
TEST(NetSchema_PlainQuantizingAgreesOnEveryForm) {
    ReplicationTypes types;
    Rig rig(types);
    auto root = rig.Make<ReplicatedModel>();
    ReplicatedModel& model = rig.Get(root);
    const NetTypeSchema& type = *rig.store.Type(rig.Add(root.Handle()));
    const NetSchema& schema = type.Schema();
    Array<uint64> usualState(types.allocator);
    Array<uint64> plainState(types.allocator);
    REQUIRE(usualState.TryResize(schema.StateSize() / sizeof(uint64) + 1));
    REQUIRE(plainState.TryResize(schema.StateSize() / sizeof(uint64) + 1));
    const Span<uint8> usual(reinterpret_cast<uint8*>(usualState.Data()), schema.StateSize());
    const Span<uint8> plain(reinterpret_cast<uint8*>(plainState.Data()), schema.StateSize());
    schema.InitializeState(usual);
    schema.InitializeState(plain);
    const double nan = platform::PlatformMath::QuietNaN<double>();
    const double infinite = 1.0 / platform::PlatformMath::Sqrt(0.0);
    const double reals[] = {0.0,  -0.0,   1.0,      -1.0, 0.005,     123.456, -98765.4321,
                            1e30, -1e-30, infinite, 0.5,  -infinite, nan,     3.0};
    constexpr usize Count = sizeof(reals) / sizeof(reals[0]);
    uint32 checked = 0;
    uint32 clampedCount = 0;
    PlainMaker maker;
    for (usize turn = 0; turn < Count * Count; ++turn) {
        const double x = reals[turn % Count];
        const double y = reals[turn / Count];
        const double z = reals[(turn * 5 + 3) % Count];
        const auto small = [](double value) noexcept { return static_cast<float>(value); };
        model.health = static_cast<int32>(turn * 37) - 2'000;
        model.ammo = static_cast<uint16>(turn * 1'001);
        model.team = turn % 2 == 0 ? NumericLimits<int32>::Min() : static_cast<int32>(turn);
        model.alertness = small(x);
        model.stance = static_cast<ReplicatedStance>(turn % 7 == 6 ? 200 : turn % 4);
        model.velocity = Vec3d(x, y, z);
        model.aim = Vec3(small(y), small(x), small(z));
        model.facing = Quat(small(x), small(y), small(z), turn % 3 == 0 ? 0.0f : 1.0f);
        model.look = Rotator<double>(x, y, z);
        model.placement.translation = {z, x, y};
        model.placement.scale = {y, z, x};
        if (turn % 3 == 0) {
            model.marker.Reset();
        } else {
            model.marker = Vec3(small(x), small(y), 1.0f);
        }

        model.slots[turn % 3] = static_cast<uint8>(turn);
        model.splitHit.damage = static_cast<int32>(turn * 11);
        model.splitHit.point = Vec3(small(z), small(z), small(y));
        for (uint64 rest = schema.PlainFields(); rest != 0; rest &= rest - 1) {
            const usize field = platform::PlatformMath::CountTrailingZeros64(rest);
            const void* value = type.Value(model, field);
            const uint64 before = schema.ClampedCount(field);
            const auto expected = schema.Quantize(field, value, usual, rig.context);
            REQUIRE(expected);
            const uint64 after = schema.ClampedCount(field);
            const PlainWork made = maker.Make(schema, field, value, plain);
            const bool clamped = maker.cell.clamped;
            CHECK(made == (expected.Value() ? PlainWork::Changed : PlainWork::Same));
            CHECK((clamped == (after != before) && schema.ClampedCount(field) == after));
            const NetValueNode& node = schema.FieldNode(field);
            CHECK(memcmp(usual.Data() + node.stateOffset, plain.Data() + node.stateOffset,
                         node.stateSize) == 0);
            ++checked;
            clampedCount += clamped ? 1 : 0;
        }
    }

    CHECK((checked >= Count * Count * 12 && clampedCount > 100));
}

// 표가 모르는 참조나 이름이나 클래스가 하나라도 있으면 상태도 센 수도 건드리지 않고 남긴다. 표가
// 알면 Quantize와 같은 상태와 같은 대상이다.
TEST(NetSchema_PlainQuantizingLeavesWhatNeedsATable) {
    ReplicationTypes types;
    Rig rig(types);
    auto root = rig.Make<ReplicatedReferences>();
    ReplicatedReferences& value = rig.Get(root);
    const NetStateRef ref = rig.Add(root.Handle());
    const NetTypeSchema& type = *rig.store.Type(ref);
    const Span<uint8> state = rig.store.State(ref);
    Array<uint8> kept(types.allocator);
    REQUIRE(kept.TryAppend(state));
    PlainMaker maker;
    const auto make = [&](StringView name, const NetReferenceCodec* known = nullptr) noexcept {
        const usize field = rig.FieldOf(ref, name);
        return maker.Make(type.Schema(), field, type.Value(value, field), state, known);
    };
    for (const StringView name : {StringView("target"), StringView("title"), StringView("kind")}) {
        CHECK(make(name) == PlainWork::Same);
    }

    value.target = WeakObjectRef<Object>(root.Handle());
    value.title = types.names.TryIntern("Captain").Value();
    value.kind = ClassRef<ReplicatedModel>(TypeIdOf<ReplicatedModel>());
    for (const StringView name : {StringView("target"), StringView("title"), StringView("kind")}) {
        CHECK(make(name) == PlainWork::Left);
        CHECK(make(name, &rig.references) == PlainWork::Left);
    }

    CHECK(memcmp(kept.Data(), state.Data(), state.Size()) == 0);
    CHECK(rig.stats.Total(StatQuantizeRejected) == 0);

    // 대상을 적을 자리가 없거나, 번호가 없는 대상이면 표를 알아도 남긴다.
    rig.references.knows = true;
    const usize target = rig.FieldOf(ref, "target");
    PlainMaker full(0);
    CHECK(full.Make(type.Schema(), target, type.Value(value, target), state, &rig.references) ==
          PlainWork::Left);
    rig.references.plain.missingObjects = true;
    CHECK(make("target", &rig.references) == PlainWork::Left);
    rig.references.plain.missingObjects = false;
    CHECK(memcmp(kept.Data(), state.Data(), state.Size()) == 0);

    Array<uint64> usualState(types.allocator);
    REQUIRE(usualState.TryResize(state.Size() / sizeof(uint64) + 1));
    const Span<uint8> usual(reinterpret_cast<uint8*>(usualState.Data()), state.Size());
    type.Schema().InitializeState(usual);
    Array<NetReferenceTarget> targets(types.allocator);
    NetValueContext context = rig.context;
    context.targets = &targets;
    for (const StringView name : {StringView("target"), StringView("title"), StringView("kind")}) {
        const usize field = rig.FieldOf(ref, name);
        targets.Clear();
        REQUIRE(type.Schema().Quantize(field, type.Value(value, field), usual, context));
        CHECK(make(name, &rig.references) == PlainWork::Changed);
        CHECK(type.Schema().IsSame(field, usual, state));
        REQUIRE(maker.cell.targets.Size() == targets.Size());
        CHECK((targets.IsEmpty() || targets[0] == maker.cell.targets[0]));
    }
}

struct Mixture {
    int32 score = 0;
    AssetId asset{};
    WeakObjectRef<Object> members[3];
    Optional<WeakObjectRef<Object>> leader;
};

// 일부만 찬 배열과 Optional, 에셋, 잘린 멤버가 한 필드에 섞인 것이다. 표가 다 알면 작업의 상태와
// 대상이 Quantize의 것과 같고, 하나라도 모르면 앞의 멤버까지 아무것도 남기지 않는다.
TEST(NetSchema_PlainQuantizingAgreesOnMixedReferences) {
    REQUIRE(TryRegisterNetReplicationStats());
    const FieldNetMeta range{
        .hasRange = true, .integerMinimum = static_cast<uint64>(int64{-5}), .integerSpan = 10};
    const NetValueShape reference{.kind = ValueKind::WeakObjectReference};
    const Span<const NetValueShape> one(&reference, 1);
    const NetValueShape members[] = {
        {.id = {10, 1},
         .name = "score",
         .kind = ValueKind::Int32,
         .net = &range,
         .address = &MemberAddress<&Mixture::score>},
        {.id = {10, 2},
         .name = "asset",
         .kind = ValueKind::AssetId,
         .address = &MemberAddress<&Mixture::asset>},
        {.id = {10, 3},
         .name = "members",
         .kind = ValueKind::StaticArray,
         .container = rocks::detail::ContainerOpsOf<WeakObjectRef<Object>[3]>(),
         .elementCount = 3,
         .address = &MemberAddress<&Mixture::members>,
         .children = one},
        {.id = {10, 4},
         .name = "leader",
         .kind = ValueKind::Optional,
         .container = rocks::detail::ContainerOpsOf<Optional<WeakObjectRef<Object>>>(),
         .address = &MemberAddress<&Mixture::leader>,
         .children = one},
    };
    const NetValueShape shape{.id = {1, 0},
                              .name = "mixture",
                              .kind = ValueKind::Struct,
                              .type = {20, 1},
                              .children = Span<const NetValueShape>(members, 4)};
    FieldRig rig(shape);
    REQUIRE((rig.schema && rig.schema->PlainFields() == 1));
    HookedReferences known;
    Array<NetReferenceTarget> targets(NetAllocator());
    rig.context.targets = &targets;
    PlainMaker maker;
    RandomStream random{7};
    const auto pick = [&random]() noexcept {
        const uint32 number = random.NextUInt32Below(5);
        return number == 0 ? WeakObjectRef<Object>()
                           : WeakObjectRef<Object>(ObjectHandle{3, number, 1});
    };
    Mixture value;
    uint32 filled = 0;
    for (uint32 turn = 0; turn < 500; ++turn) {
        value.score = random.NextInt32InRange(-10, 10);
        value.asset = turn % 3 == 0 ? AssetId{} : AssetId{Guid{turn % 5 + 1, 2}};
        for (WeakObjectRef<Object>& member : value.members) {
            member = pick();
        }

        value.leader.Reset();
        if (turn % 2 == 0) {
            value.leader = pick();
        }

        targets.Clear();
        const auto usual = rig.schema->Quantize(0, &value, rig.Server(), rig.context);
        REQUIRE(usual);
        // 모르는 것이 있으면 그대로다.
        known.knows = false;
        uint8 kept[NetPlainStateBytes];
        memcpy(kept, rig.Client().Data(), sizeof(kept));
        const bool isEmpty = targets.IsEmpty() && value.asset.IsNull();
        if (!isEmpty) {
            CHECK(maker.Make(*rig.schema, 0, &value, rig.Client(), &known) == PlainWork::Left);
            CHECK(memcmp(kept, rig.Client().Data(), sizeof(kept)) == 0);
        }

        known.knows = true;
        const PlainWork made = maker.Make(*rig.schema, 0, &value, rig.Client(), &known);
        CHECK(made == (usual.Value() ? PlainWork::Changed : PlainWork::Same));
        CHECK(rig.schema->IsSame(0, rig.Server(), rig.Client()));
        CHECK(maker.cell.clamped == (value.score < -5 || value.score > 5));
        REQUIRE(maker.cell.targets.Size() == targets.Size());
        for (usize index = 0; index < targets.Size(); ++index) {
            CHECK(targets[index] == maker.cell.targets[index]);
        }

        filled += targets.Size() == 4 ? 1 : 0;
    }

    CHECK(filled > 50);
}

// 묶음은 객체 4,096개다. 바로 앞뒤와, 묶음의 처음과 끝과 작업 하나 전부가 없어진 것을 본다.
TEST(NetStateCapture_BatchesMeetAtTheirEdges) {
    ReplicationTypes types;
    NetJobWorkers workers(3);
    for (const uint32 count : {BatchObjects - 1, BatchObjects, BatchObjects + 1}) {
        Rig rig(types);
        NetJobRunner jobs;
        jobs.SetWorkers(&workers.scheduler);
        Array<RootRef<ReplicatedWriter>> roots(types.allocator);
        Array<NetStateRef> refs(types.allocator);
        for (uint32 index = 0; index < count; ++index) {
            REQUIRE(roots.TryPushBack(rig.Make<ReplicatedWriter>()));
            rig.Get(roots[index]).speed = static_cast<int32>(index);
            REQUIRE(refs.TryPushBack(rig.Add(roots[index].Handle())));
        }

        auto first = rig.capture.Capture(1, rig.context, &jobs);
        REQUIRE(first);
        CHECK((first.Value().objects == count && rig.capture.Changed().Size() == count));
        CHECK(first.Value().jobs == (count + JobObjects - 1) / JobObjects);
        CHECK(first.Value().batches == (count > BatchObjects ? 2u : 1u));
        CHECK((first.Value().work.workers >= 1 && first.Value().work.workNs != 0));
        // 제목(문자열)과 표식(Array)과 맞은 곳(Array가 든 구조체)만 남긴다.
        const NetSchema& schema = rig.store.Type(refs[0])->Schema();
        const uint32 plain = platform::PlatformMath::PopCount64(schema.PlainFields());
        CHECK((plain > 3 && first.Value().shared == count * plain));
        CHECK(first.Value().fields == count * schema.Fields().Size());

        // 두 번째 패스에는 하나 걸러 바뀐다. 없어진 것은 마지막 값으로 남고, 새것은 값을 담기 전에
        // 없어져 빠진다.
        const auto isGone = [&](uint32 index) noexcept {
            return index == 0 || index == count - 1 || (index >= 128 && index < 256);
        };
        for (uint32 index = 0; index < count; ++index) {
            REQUIRE(rig.Get(roots[index]).SetSpeed(static_cast<int32>(index) + (index % 2)));
            REQUIRE(rig.Get(roots[index]).SetGold(1));
            if (isGone(index)) {
                REQUIRE(rig.registry.RequestDestroy(rig.access, roots[index].Handle()));
            }
        }

        auto lost = rig.Make<ReplicatedWriter>();
        (void)rig.Add(lost.Handle());
        REQUIRE(rig.registry.RequestDestroy(rig.access, lost.Handle()));
        auto second = rig.capture.Capture(2, rig.context, &jobs);
        REQUIRE(second);
        CHECK((second.Value().objects == count - 130 && second.Value().deferred == 0));
        CHECK((rig.capture.LostCount() == 1 && rig.store.DirtyCount() == 0));
        const usize speed = rig.FieldOf(refs[0], "speed");
        const usize gold = rig.FieldOf(refs[0], "gold");
        uint32 wrong = 0;
        for (uint32 index = 0; index < count; ++index) {
            const Span<const uint32> revisions = rig.store.FieldRevisions(refs[index]);
            const bool isKept = !isGone(index);
            wrong += revisions[gold] != (isKept ? 2u : 1u);
            wrong += revisions[speed] != (isKept && index % 2 == 1 ? 2u : 1u);
        }

        CHECK(wrong == 0);
        CHECK(rig.stats.Total(StatReplDirtyObjects) == uint64{count} + count - 130);
    }
}

// 평범하지 않은 필드만 있는 객체도, 아무것도 가리키지 않는 것도 순번을 받고 목록에 든다.
TEST(NetStateCapture_ObjectsWithoutPlainFieldsAreNotSkipped) {
    ReplicationTypes types;
    Rig rig(types);
    rig.capture.LimitBatches(1, 1);
    auto links = rig.Make<ReplicatedLinks>();
    auto writer = rig.Make<ReplicatedWriter>();
    const NetStateRef linksRef = rig.Add(links.Handle());
    const NetStateRef writerRef = rig.Add(writer.Handle());
    auto first = rig.capture.Capture(1, rig.context);
    REQUIRE(first);
    CHECK((rig.capture.Changed().Size() == 2 && first.Value().batches == 2));
    CHECK((rig.store.Creation(linksRef) == 1 && rig.store.Creation(writerRef) == 1));

    // 평범하지 않은 것만 바뀐다.
    REQUIRE(rig.Get(writer).AddMark(4));
    auto second = rig.capture.Capture(2, rig.context);
    REQUIRE(second);
    CHECK((rig.capture.Changed().Size() == 1 && rig.store.Revision(writerRef) == 2));
    CHECK(rig.store.FieldRevisions(writerRef)[rig.FieldOf(writerRef, "speed")] == 1);
}

// 새 객체의 문자열을 담지 못하면 두 패스를 밀린다. 그사이 평범한 값은 이미 담겼다. 값이 그대로여도,
// 처음으로 되돌아가도, 마지막에는 모든 필드가 그 패스의 순번이다.
TEST(NetStateCapture_DelayedNewObjectsSendEveryField) {
    ReplicationTypes types;
    SystemAllocator system;
    NFailAllocator failing(system);
    {
        ScopedNetAllocatorOverride scope(failing);
        Rig rig(types);
        // 자리를 먼저 잡는다.
        auto other = rig.Make<ReplicatedWriter>();
        (void)rig.Add(other.Handle());
        REQUIRE(rig.capture.Capture(1, rig.context));
        for (const bool returns : {false, true}) {
            const uint32 base = returns ? 10 : 2;
            auto root = rig.Make<ReplicatedWriter>();
            ReplicatedWriter& writer = rig.Get(root);
            REQUIRE(writer.title.TryAssign("Ann"));
            writer.speed = 5;
            const NetStateRef ref = rig.Add(root.Handle());
            for (uint32 pass = 0; pass < 2; ++pass) {
                failing.FailFromAttempt(1);
                auto failed = rig.capture.Capture(base + pass, rig.context);
                failing.DisableFailure();
                REQUIRE(failed);
                CHECK((failed.Value().deferred == 1 && rig.capture.Changed().IsEmpty()));
                CHECK((rig.store.Creation(ref) == NetRevisionPending && rig.store.IsDirty(ref)));
                if (returns) {
                    REQUIRE(writer.SetSpeed(pass == 0 ? 9 : 5));
                }
            }

            REQUIRE(rig.capture.Capture(base + 2, rig.context));
            CHECK((rig.capture.Changed().Size() == 1 && rig.store.Creation(ref) == base + 2));
            for (const uint32 revision : rig.store.FieldRevisions(ref)) {
                CHECK(revision == base + 2);
            }
        }

        // 밀린 채로 끝낸다. 없어졌으면 처음 상태가 없으므로 빠진다.
        for (uint32 way = 0; way < 3; ++way) {
            auto root = rig.Make<ReplicatedWriter>();
            REQUIRE(rig.Get(root).title.TryAssign("Bob"));
            rig.Get(root).speed = 7;
            const NetStateRef ref = rig.Add(root.Handle());
            const uint32 base = 20 + way * 4;
            failing.FailFromAttempt(1);
            REQUIRE(rig.capture.Capture(base, rig.context));
            failing.DisableFailure();
            CHECK(rig.store.Creation(ref) == NetRevisionPending);
            if (way == 0) {
                CHECK(rig.capture.CaptureNow(root.Handle(), base + 1, rig.context));
                CHECK((rig.store.Creation(ref) == base + 1 && !rig.store.IsDirty(ref)));
                for (const uint32 revision : rig.store.FieldRevisions(ref)) {
                    CHECK(revision == base + 1);
                }
            } else if (way == 1) {
                const NetStateRef last = rig.capture.Finish(root.Handle(), base + 1, rig.context);
                CHECK((last == ref && rig.store.Revision(ref) == base + 1));
                rig.store.Remove(last);
            } else {
                const uint32 lost = rig.capture.LostCount();
                REQUIRE(rig.registry.RequestDestroy(rig.access, root.Handle()));
                REQUIRE(rig.capture.Capture(base + 1, rig.context));
                CHECK((rig.capture.LostCount() == lost + 1 && !rig.store.Contains(ref)));
            }
        }
    }

    CHECK(system.Stats().liveAllocations == 0);
}

// 작업의 자리를 하나도 잡지 못하면 아무것도 하지 않고, 다음 패스에 모두 담는다. 하나라도 있으면
// 묶음이 작아질 뿐 모두 담는다.
TEST(NetStateCapture_JobsThatCannotBeMadeChangeNothing) {
    constexpr uint32 Count = 200;
    ReplicationTypes types;
    uint32 failures = 0;
    uint32 shorter = 0;
    for (uint32 attempt = 1;; ++attempt) {
        SystemAllocator system;
        NFailAllocator failing(system);
        ScopedNetAllocatorOverride scope(failing);
        Rig rig(types);
        Array<RootRef<ReplicatedWriter>> roots(types.allocator);
        for (uint32 index = 0; index < Count; ++index) {
            REQUIRE(roots.TryPushBack(rig.Make<ReplicatedWriter>()));
            (void)rig.Add(roots[index].Handle());
        }

        failing.FailOnAttempt(attempt);
        const auto first = rig.capture.Capture(1, rig.context);
        failing.DisableFailure();
        if (first) {
            CHECK((rig.store.DirtyCount() == 0 && rig.capture.Changed().Size() == Count));
            if (first.Value().batches == 1) {
                break;
            }

            ++shorter;
            continue;
        }

        ++failures;
        CHECK(first.Error() == ErrorCode::OutOfMemory);
        CHECK((rig.store.DirtyCount() == Count && rig.capture.Changed().IsEmpty()));
        CHECK(rig.store.PendingCreations() == Count);
        REQUIRE(rig.capture.Capture(1, rig.context)); // 순번도 쓰지 않았다
        CHECK(rig.capture.Changed().Size() == Count);
    }

    // 바뀐 것의 목록과 첫 작업이 없으면 실패다. 둘째부터 넷째까지는 없어도 된다.
    CHECK((failures >= 2 && failures <= 4 && shorter >= 3));
}

// 앞 묶음이 담는 동안 다른 World의 문맥이 열려 다음 묶음을 빌리지 못한다. 앞의 것은 나가고 나머지는
// 다음 패스에 빠짐없이 나간다.
TEST(NetStateCapture_ABatchThatCannotBeReadStaysMarked) {
    constexpr uint32 Count = 9;
    ReplicationTypes types;
    Rig rig(types);
    rig.capture.LimitBatches(2, 2);
    struct Opener {
        SystemAllocator allocator;
        UniquePtr<ObjectAccessScope> scope;
        uint32 calls = 0;
        uint32 opensAt = 0;
    } opener;
    RootRef<ReplicatedReferences> roots[Count];
    NetStateRef refs[Count];
    for (uint32 index = 0; index < Count; ++index) {
        roots[index] = rig.Make<ReplicatedReferences>();
        rig.Get(roots[index]).count = static_cast<int32>(index) + 1;
        rig.Get(roots[index]).target = WeakObjectRef<Object>(roots[0].Handle());
        refs[index] = rig.Add(roots[index].Handle());
    }

    rig.references.user = &opener;
    rig.references.onFind = [](void* user) noexcept {
        auto& self = *static_cast<Opener*>(user);
        if (++self.calls == self.opensAt) {
            auto opened = UniquePtr<ObjectAccessScope>::TryMake(
                self.allocator, ObjectAccessContext{{0x4e534a42, 2}});
            CHECK(opened);
            self.scope = Move(opened.Value());
        }
    };
    opener.opensAt = 6; // 둘째 묶음의 둘째 객체다
    CHECK(rig.capture.Capture(1, rig.context).Error() == ErrorCode::WrongContext);
    opener.scope.Reset();
    CHECK((rig.capture.Changed().Size() == 8 && rig.store.DirtyCount() == 1));
    // 실패한 패스가 한 일도 남는다.
    CHECK((rig.capture.LastResult().objects == 8 && rig.capture.LastResult().batches == 2));
    CHECK(rig.capture.LastResult().work.workNs != 0);
    CHECK((rig.store.Creation(refs[7]) == 1 && rig.store.Creation(refs[8]) == NetRevisionPending));
    auto rest = rig.capture.Capture(2, rig.context);
    REQUIRE(rest);
    CHECK((rig.capture.Changed().Size() == 1 && rig.store.Creation(refs[8]) == 2));
    CHECK(rest.Value().objects == 1);

    // 이미 나간 것도 마찬가지다. 첫 객체에서 열면 첫 묶음만 나간다.
    for (uint32 index = 0; index < Count; ++index) {
        rig.Get(roots[index]).count += 100;
        rig.capture.MarkAllDirty(roots[index].Handle());
    }

    opener.calls = 0;
    opener.opensAt = 1;
    CHECK(rig.capture.Capture(3, rig.context).Error() == ErrorCode::WrongContext);
    opener.scope.Reset();
    CHECK((rig.capture.Changed().Size() == 4 && rig.store.DirtyCount() == Count - 4));
    REQUIRE(rig.capture.Capture(4, rig.context));
    CHECK((rig.capture.Changed().Size() == Count - 4 && rig.store.DirtyCount() == 0));
    const usize count = rig.FieldOf(refs[0], "count");
    for (uint32 index = 0; index < Count; ++index) {
        CHECK(rig.store.FieldRevisions(refs[index])[count] == (index < 4 ? 3u : 4u));
    }
}

// 담는 동안 다른 World의 문맥이 열려도 없어진 객체인지는 물을 수 있다. 첫 상태가 없는 객체의 표시를
// 끄고 남겨 두면 영영 나가지도 빠지지도 않는다.
TEST(NetStateCapture_LostObjectsLeaveUnderAnotherContext) {
    ReplicationTypes types;
    Rig rig(types);
    struct Opener {
        SystemAllocator allocator;
        UniquePtr<ObjectAccessScope> scope;
    } opener;
    auto first = rig.Make<ReplicatedReferences>();
    auto lost = rig.Make<ReplicatedReferences>();
    rig.Get(first).target = WeakObjectRef<Object>(first.Handle());
    (void)rig.Add(first.Handle());
    const NetStateRef ref = rig.Add(lost.Handle());
    REQUIRE(rig.registry.RequestDestroy(rig.access, lost.Handle()));
    rig.references.user = &opener;
    rig.references.onFind = [](void* user) noexcept {
        auto& self = *static_cast<Opener*>(user);
        auto opened = UniquePtr<ObjectAccessScope>::TryMake(self.allocator,
                                                            ObjectAccessContext{{0x4e534a42, 2}});
        CHECK(opened);
        self.scope = Move(opened.Value());
    };
    REQUIRE(rig.capture.Capture(1, rig.context));
    CHECK(opener.scope);
    rig.references.onFind = nullptr;
    opener.scope.Reset();
    CHECK((rig.capture.LostCount() == 1 && !rig.store.Contains(ref)));
}

// 가리키던 것을 비우면 가리키던 기록도 사라진다. 남으면 그 대상의 번호가 생기거나 없어질 때마다 이
// 필드를 헛되이 다시 읽고, 없는 대상을 기다린다고 알린다. 작업은 기록이 그대로일 때만 담는다.
TEST(NetStateCapture_ClearedReferencesAreForgotten) {
    ReplicationTypes types;
    Rig rig(types);
    auto root = rig.Make<ReplicatedReferences>();
    auto target = rig.Make<ReplicatedWriter>();
    ReplicatedReferences& value = rig.Get(root);
    const NetStateRef ref = rig.Add(root.Handle());
    const usize field = rig.FieldOf(ref, "target");
    uint32 revision = 0;
    const auto point = [&](ObjectHandle object) noexcept {
        value.target = WeakObjectRef<Object>(object);
        rig.capture.MarkAllDirty(root.Handle());
        const auto done = rig.capture.Capture(++revision, rig.context);
        CHECK(done);
        return done ? done.Value().shared : 0;
    };
    for (uint32 turn = 0; turn < 4; ++turn) {
        // 없는 대상은 상태가 null과 같다. 상태만 견주면 기록이 남은 것을 모른다.
        const bool isMissing = turn % 2 != 0;
        rig.references.plain.missingObjects = isMissing;
        rig.references.knows = turn >= 2;
        const uint32 pointing = point(target.Handle());
        const uint32 again = point(target.Handle());
        CHECK(again == pointing + (rig.references.knows && !isMissing ? 1 : 0));
        CHECK(point(root.Handle()) == pointing); // 대상이 바뀌면 기록을 고쳐야 한다
        CHECK(point(target.Handle()) == pointing);
        CHECK(rig.capture.FieldsWithoutTarget(ref).Test(field) == isMissing);
        rig.capture.MarkUsers(target.Handle());
        CHECK(rig.store.IsDirty(ref));
        CHECK(point({}) == pointing); // 기록을 지워야 한다
        CHECK(rig.capture.FieldsWithoutTarget(ref).IsEmpty());
        CHECK((rig.store.FieldRevisions(ref)[field] == revision) == !isMissing);
        rig.capture.MarkUsers(target.Handle());
        CHECK(!rig.store.IsDirty(ref));
        CHECK(point({}) == pointing + 1); // 이제 고칠 것이 없다
    }
}

// 붙었다 떨어지는 객체와 붙은 채 남은 객체가 섞여도, 나눈 것과 한 스레드의 것이 같은 순번이다.
TEST(NetStateCapture_ReferencesComeAndGoInOnePass) {
    constexpr uint32 Count = 30;
    ReplicationTypes types;
    NetJobWorkers workers(3);
    Rig alone(types);
    Rig together(types);
    NetJobRunner jobs;
    jobs.SetWorkers(&workers.scheduler);
    alone.capture.LimitBatches(1, 1);
    together.capture.LimitBatches(4, 3);
    Rig* const rigs[] = {&alone, &together};
    RootRef<ReplicatedReferences> roots[2][Count];
    NetStateRef refs[2][Count];
    for (uint32 side = 0; side < 2; ++side) {
        for (uint32 index = 0; index < Count; ++index) {
            roots[side][index] = rigs[side]->Make<ReplicatedReferences>();
            refs[side][index] = rigs[side]->Add(roots[side][index].Handle());
        }
    }

    uint32 left = 0;
    uint32 shared[2] = {};
    for (uint32 pass = 1; pass < 80; ++pass) {
        const bool knows = pass >= 40; // 뒤의 절반은 표가 모두 안다
        NetCaptureResult results[2];
        for (uint32 side = 0; side < 2; ++side) {
            for (uint32 index = 0; index < Count; ++index) {
                if ((pass * 7 + index * 5) % 4 == 0) {
                    continue;
                }

                ReplicatedReferences& value = rigs[side]->Get(roots[side][index]);
                const uint32 at = (pass * 13 + index * 3) % (Count * 2);
                value.target = at < Count ? WeakObjectRef<Object>(roots[side][at].Handle())
                                          : WeakObjectRef<Object>();
                value.count = static_cast<int32>(pass / 3);
                rigs[side]->capture.MarkAllDirty(roots[side][index].Handle());
            }

            rigs[side]->references.knows = knows;
            auto done =
                rigs[side]->capture.Capture(pass, rigs[side]->context, side == 0 ? nullptr : &jobs);
            REQUIRE(done);
            results[side] = done.Value();
        }

        shared[knows ? 1 : 0] += results[1].shared;

        CHECK((results[0].fields == results[1].fields && results[0].shared == results[1].shared));
        CHECK(results[0].unchanged == results[1].unchanged);
        const usize target = alone.FieldOf(refs[0][0], "target");
        for (uint32 index = 0; index < Count; ++index) {
            const Span<const uint32> one = alone.store.FieldRevisions(refs[0][index]);
            const Span<const uint32> other = together.store.FieldRevisions(refs[1][index]);
            for (usize field = 0; field < one.Size(); ++field) {
                CHECK(one[field] == other[field]);
            }

            left +=
                one[target] == pass && !alone.Get(roots[0][index]).target.Handle().IsNull() ? 1 : 0;
        }
    }

    CHECK((left > 200 && shared[1] > shared[0]));
}

// 여러 객체의 여러 필드가 한 패스에 처음 잘리고 거절된다. 알리는 순서와 센 수는 나누는 방법과
// 무관하다.
TEST(NetStateCapture_ClampsAreReportedInOrder) {
    constexpr uint32 Count = 7;
    ReplicationTypes types;
    NetJobWorkers workers(4);
    String expected(types.allocator);
    for (uint32 turn = 0; turn < 7; ++turn) {
        String text(types.allocator);
        LogCounter logs(types.allocator, &text);
        Rig rig(types);
        NetJobRunner jobs;
        if (turn == 0) {
            // 한 스레드에 한 작업이다.
        } else if (turn == 1) {
            jobs.SetElsewhere();
        } else if (turn == 2) {
            jobs.SetWorkers(&workers.scheduler);
        } else {
            jobs.SetShuffled(turn, 3);
        }

        rig.capture.LimitBatches(turn == 0 ? JobObjects : 1 + turn % 2, turn == 0 ? 64 : 3);
        RootRef<ReplicatedModel> roots[Count];
        for (uint32 index = 0; index < Count; ++index) {
            roots[index] = rig.Make<ReplicatedModel>();
            ReplicatedModel& model = rig.Get(roots[index]);
            // 뒤의 객체가 앞의 필드를 자른다. 필드가 아니라 객체가 먼저다.
            model.splitHit.damage = 5'000;
            model.alertness = index >= 2 ? 3.0f : 0.5f;
            model.health = index >= 4 ? 900 : 10;
            if (index >= 3) {
                REQUIRE(model.title.TryAssign("This title is longer than the limit"));
            }

            (void)rig.Add(roots[index].Handle());
        }

        const auto first = rig.capture.Capture(1, rig.context, &jobs);
        REQUIRE(first);
        CHECK((first.Value().shared >= Count * 12 &&
               first.Value().shared == rig.stats.Total(StatReplQuantizedShared)));
        CHECK(rig.stats.Total(StatQuantizeClamped) == Count + 5 + 3);
        CHECK(rig.stats.Total(StatQuantizeRejected) == 4);
        if (turn == 0) {
            expected = Move(text);
            const StringView all = expected.View();
            const usize damage = all.Find("damage");
            const usize alertness = all.Find("alertness");
            const usize title = all.Find("title");
            const usize health = all.Find("health");
            CHECK((damage < alertness && alertness < title && title < health));
            CHECK(health != StringView::NotFound);
            CHECK(logs.warnings == 4);
        } else {
            CHECK(text.View() == expected.View());
        }

        // 같은 값으로 다시 잘리면 바뀌지 않아도 센다.
        for (const RootRef<ReplicatedModel>& root : roots) {
            rig.capture.MarkAllDirty(root.Handle());
        }

        auto again = rig.capture.Capture(2, rig.context, &jobs);
        REQUIRE(again);
        CHECK((rig.capture.Changed().IsEmpty() && again.Value().fields != 0));
        CHECK(rig.stats.Total(StatQuantizeClamped) == 2 * (Count + 5 + 3));
        CHECK(logs.warnings == 4);
    }
}

// 작업은 할당하지 않고, 자리를 잡은 뒤의 패스도 하지 않는다. 묶음마다의 시간은 모두 더한다.
TEST(NetStateCapture_JobsAllocateNothing) {
    constexpr uint32 Count = 40;
    ReplicationTypes types;
    SystemAllocator system;
    NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    NetJobWorkers workers(2);
    Rig rig(types);
    rig.capture.LimitBatches(3, 4);
    NetJobRunner jobs;
    jobs.SetWorkers(&workers.scheduler);
    RootRef<ReplicatedModel> roots[Count];
    for (RootRef<ReplicatedModel>& root : roots) {
        root = rig.Make<ReplicatedModel>();
        (void)rig.Add(root.Handle());
    }

    const usize empty = rig.capture.MemoryBytes();
    REQUIRE(rig.capture.Capture(1, rig.context, &jobs));
    // 작업 넷의 자리도 센다. 작업 하나에 객체 64개의 상태 번호와 포인터가 든다.
    CHECK(rig.capture.MemoryBytes() - empty > 4 * 64 * (sizeof(NetStateRef) + sizeof(void*)));
    uint64 workNs = 0;
    uint64 lastNs = 0;
    for (uint32 pass = 2; pass < 8; ++pass) {
        for (const RootRef<ReplicatedModel>& root : roots) {
            rig.Get(root).velocity.x += 1.0;
            rig.Get(root).placement.translation.y += 1.0;
            rig.capture.MarkAllDirty(root.Handle());
        }

        const usize before = failing.Attempts();
        auto done = rig.capture.Capture(pass, rig.context, &jobs);
        REQUIRE(done);
        CHECK(failing.Attempts() == before);
        CHECK((done.Value().jobs == 14 && done.Value().batches == 4));
        CHECK(done.Value().offered == 3);
        CHECK(rig.capture.Changed().Size() == Count);
        workNs += done.Value().work.workNs;
        lastNs += jobs.LastTimes().workNs;
    }

    CHECK(workNs > lastNs);
}

// 부른 스레드의 부동소수점 환경이 달라도 같은 값이 같은 상태가 되고, 고쳐 돈 묶음을 센다.
TEST(NetStateCapture_ChangedFloatingPointSettingsDoNotChangeTheState) {
    ReplicationTypes types;
    Rig rig(types);
    rig.capture.LimitBatches(1, 2);
    RootRef<ReplicatedModel> roots[5];
    for (RootRef<ReplicatedModel>& root : roots) {
        root = rig.Make<ReplicatedModel>();
        ReplicatedModel& model = rig.Get(root);
        model.velocity = Vec3d(0.123456789, -98.7654321, 1.0 / 3.0);
        model.look = Rotator<double>(12.3456789, 45.678, -170.0001);
        // 게임 스레드가 담는 것이다.
        model.lastHit.point = Vec3(0.123456f, -77.7777f, 1.0f / 3.0f);
        (void)rig.Add(root.Handle());
    }

    REQUIRE(rig.capture.Capture(1, rig.context));
    CHECK((rig.capture.Changed().Size() == 5 && rig.capture.LastResult().work.repaired == 0));
    for (const RootRef<ReplicatedModel>& root : roots) {
        rig.capture.MarkAllDirty(root.Handle());
    }

    const uint64 usual = platform::detail::ReadFloatingPointControl();
    platform::detail::WriteFloatingPointControl(usual | platform::detail::RoundTowardZeroBits());
    const auto done = rig.capture.Capture(2, rig.context);
    const auto missed = rig.capture.VerifyDirty(1, rig.context);
    platform::detail::WriteFloatingPointControl(usual);
    REQUIRE((done && missed));
    CHECK(missed.Value() == 0);
    CHECK((done.Value().batches == 3 && done.Value().work.repaired == 3));
    CHECK((rig.capture.Changed().IsEmpty() && done.Value().unchanged == done.Value().fields));
}

// 담는 동안 표시하거나 더하거나 빼면 멈춘다. 조용히 잃은 변경은 나중에 찾을 수 없다.
enum class Meddling : uint8 {
    Nothing,
    MarkField,
    MarkAll,
    MarkUsers,
    Add,
    Remove,
    CaptureNow,
    Finish,
    Capture,
    MarkMissing,
    LimitBatches,
};

struct Probe {
    const char* mode;
    Meddling what;
};

constexpr Probe Probes[] = {
    {"net-capture-nothing", Meddling::Nothing},
    {"net-capture-mark-field", Meddling::MarkField},
    {"net-capture-mark-all", Meddling::MarkAll},
    {"net-capture-mark-users", Meddling::MarkUsers},
    {"net-capture-add", Meddling::Add},
    {"net-capture-remove", Meddling::Remove},
    {"net-capture-capture-now", Meddling::CaptureNow},
    {"net-capture-finish", Meddling::Finish},
    {"net-capture-capture", Meddling::Capture},
    {"net-capture-mark-missing", Meddling::MarkMissing},
    {"net-capture-limit-batches", Meddling::LimitBatches},
};

constexpr int ProbeFinished = 3;

struct Meddler {
    Rig* rig = nullptr;
    RootRef<ReplicatedReferences> asked;
    RootRef<ReplicatedWriter> other;
    RootRef<ReplicatedWriter> unknown;
    Meddling what = Meddling::Nothing;
    uint32 calls = 0;

    void Act() noexcept {
        ++calls;
        NetStateCapture& capture = rig->capture;
        switch (what) {
        case Meddling::Nothing:
            break;
        case Meddling::MarkField:
            (void)rig->Get(other).SetSpeed(static_cast<int32>(calls) + 50);
            break;
        case Meddling::MarkAll:
            capture.MarkAllDirty(other.Handle());
            break;
        case Meddling::MarkUsers:
            capture.MarkUsers(other.Handle());
            break;
        case Meddling::Add:
            (void)capture.Add(unknown.Handle(), NetStateOrigin::Spawned, rig->context);
            break;
        case Meddling::Remove:
            capture.Remove(other.Handle());
            break;
        case Meddling::CaptureNow:
            (void)capture.CaptureNow(other.Handle(), 9, rig->context);
            break;
        case Meddling::Finish:
            (void)capture.Finish(other.Handle(), 9, rig->context);
            break;
        case Meddling::Capture:
            (void)capture.Capture(9, rig->context);
            break;
        case Meddling::MarkMissing:
            capture.MarkMissing([](ObjectHandle) noexcept { return true; });
            break;
        case Meddling::LimitBatches:
            capture.LimitBatches(1, 1);
            break;
        }
    }
};

void Meddle(Meddling what, int& result) noexcept {
    ReplicationTypes types;
    Rig rig(types);
    Meddler meddler;
    meddler.rig = &rig;
    meddler.what = what;
    meddler.asked = rig.Make<ReplicatedReferences>();
    meddler.other = rig.Make<ReplicatedWriter>();
    meddler.unknown = rig.Make<ReplicatedWriter>();
    rig.Get(meddler.asked).target = WeakObjectRef<Object>(meddler.other.Handle());
    (void)rig.Add(meddler.asked.Handle());
    (void)rig.Add(meddler.other.Handle());
    REQUIRE(rig.capture.Capture(1, rig.context));
    rig.capture.MarkAllDirty(meddler.asked.Handle());
    rig.references.user = &meddler;
    rig.references.onFind = [](void* user) noexcept { static_cast<Meddler*>(user)->Act(); };
    REQUIRE(rig.capture.Capture(2, rig.context));
    rig.references.onFind = nullptr;
    // 끝난 뒤에는 다시 할 수 있다.
    REQUIRE(rig.Get(meddler.other).SetSpeed(1));
    CHECK(rig.store.DirtyCount() == 1);
    result = meddler.calls != 0 ? ProbeFinished : 0;
}

int MeddlingProbe(int argc, const char* const* argv) noexcept {
    rocks::test::PrepareFatalTestProcess();
    for (int argument = 0; argument < argc; ++argument) {
        for (const Probe& probe : Probes) {
            if (strcmp(argv[argument], probe.mode) == 0) {
                int result = 0;
                Meddle(probe.what, result);
                return result;
            }
        }
    }

    return 0;
}

bool RegisterProbes() noexcept {
    bool registered = true;
    for (const Probe& probe : Probes) {
        registered = rocks::test::RegisterProcessProbe(probe.mode, &MeddlingProbe) && registered;
    }

    return registered;
}

const bool ProbesRegistered = RegisterProbes();

TEST(NetStateCapture_ChangingItWhileItReadsIsFatal) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(ProbesRegistered);
    char executable[4096];
    usize executableBytes = 0;
    REQUIRE(platform::GetExecutablePath(executable, sizeof(executable), executableBytes));
    constexpr char ProbeSwitch[] = "--process-probe";
    for (const Probe& probe : Probes) {
        const platform::ProcessArgument arguments[] = {{ProbeSwitch, sizeof(ProbeSwitch) - 1},
                                                       {probe.mode, strlen(probe.mode)}};
        platform::ProcessStartInfo info;
        info.executable = executable;
        info.executableBytes = executableBytes;
        info.arguments = arguments;
        info.argumentCount = sizeof(arguments) / sizeof(arguments[0]);
        info.output = platform::ProcessStreamMode::Null;
        info.error = platform::ProcessStreamMode::Pipe;
        char error[4096] = {};
        platform::ProcessRunOptions options;
        options.error = error;
        options.errorCapacity = sizeof(error) - 1;
        const platform::ProcessRunResult run = platform::RunProcess(info, options);
        REQUIRE((run.status && !run.timedOut));
        const bool finished =
            run.exit.kind == platform::ProcessExitKind::Exited && run.exit.code == ProbeFinished;
        const bool reported =
            strstr(error, "was marked, added or removed while NetStateCapture") != nullptr;
        const bool allowed = probe.what == Meddling::Nothing;
        CHECK((finished == allowed && reported == !allowed));
    }
}

} // namespace net_state_capture_job_tests_file
} // namespace rocks::net::test

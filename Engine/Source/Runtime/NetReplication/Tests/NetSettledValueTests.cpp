#include "NetValueTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/NetContainers.h>
#include <Object/ObjectRefs.h>
#include <TestSupport/NFailAllocator.h>

// 예측한 값을 받은 값과 견주려고 줄이고 복사하고 번호를 바꾸는 것의
// 시험이다(Docs/Design/GameNetworking 9.22절).
namespace rocks::net::test {
namespace net_settled_value_tests_file {

using rocks::test::NFailAllocator;

struct Item {
    explicit Item(Allocator& allocator) noexcept : label(allocator) {
    }

    int32 count = 0;
    String label;
    float weight = 0.0F;
};

const FieldNetMeta WeightMeta{.precision = 0.5};
const FieldNetMeta LevelMeta{.hasRange = true, .integerMinimum = 2, .integerSpan = 5}; // 2..7
const FieldNetMeta CountMeta{.maxCount = 16};

const NetValueShape ItemMembers[] = {{.id = {10, 1},
                                      .name = "count",
                                      .kind = ValueKind::Int32,
                                      .address = &MemberAddress<&Item::count>},
                                     {.id = {10, 2},
                                      .name = "label",
                                      .kind = ValueKind::Utf8String,
                                      .net = &CountMeta,
                                      .address = &MemberAddress<&Item::label>},
                                     {.id = {10, 3},
                                      .name = "weight",
                                      .kind = ValueKind::Float32,
                                      .net = &WeightMeta,
                                      .address = &MemberAddress<&Item::weight>}};

const NetValueShape ItemShape{.id = {1, 0},
                              .name = "item",
                              .kind = ValueKind::Struct,
                              .type = {20, 1},
                              .children = ItemMembers};

template <class T>
NetValueShape ContainerShape(ValueKind kind, Span<const NetValueShape> children,
                             const FieldNetMeta* net = nullptr, uint32 elements = 0) noexcept {
    return {.id = {2, 0},
            .name = "items",
            .kind = kind,
            .net = net,
            .container = rocks::detail::ContainerOpsOf<T>(),
            .elementCount = elements,
            .children = children};
}

// 값을 줄이면 보냈다가 되돌린 값과 같고, 다시 줄여도 그대로다.
TEST(NetSettledValue_IsWhatTheOtherSideGets) {
    const NetValueShape shape{
        .id = {2, 1}, .name = "value", .kind = ValueKind::Float32, .net = &WeightMeta};
    FieldRig rig(shape);
    REQUIRE(rig.schema);
    for (const float value : {0.2F, 1.3F, -7.9F, 2.5F}) {
        float settled = value;
        float received = 0.0F;
        CHECK(rig.schema->Settle(0, &settled, rig.context) == (value != 2.5F));
        CHECK((rig.Send(&value, &received) && settled == received));
        CHECK(!rig.schema->Settle(0, &settled, rig.context));
        CHECK(settled == received);
    }
}

TEST(NetSettledValue_ClampsAndCountsIt) {
    const NetValueShape shape{
        .id = {2, 1}, .name = "level", .kind = ValueKind::Int32, .net = &LevelMeta};
    FieldRig rig(shape);
    REQUIRE(rig.schema);
    int32 level = 9;
    CHECK((rig.schema->Settle(0, &level, rig.context) && level == 7));
    CHECK(rig.schema->ClampedCount(0) == 1);
    CHECK((!rig.schema->Settle(0, &level, rig.context) && level == 7));
    CHECK(rig.schema->ClampedCount(0) == 1);
}

// 컨테이너 안의 실수도 줄이고, 줄지 않는 것과 키는 그대로 둔다.
TEST(NetSettledValue_ReachesIntoStructsAndContainers) {
    SystemAllocator system;
    FieldRig rig(ItemShape);
    REQUIRE(rig.schema);
    Item item(system);
    item.count = 3;
    item.weight = 1.1F;
    REQUIRE(item.label.TryAssign("crate"));
    CHECK((rig.schema->Settle(0, &item, rig.context) && item.weight == 1.0F));
    CHECK((item.count == 3 && item.label.View() == StringView("crate")));
    CHECK(!rig.schema->Settle(0, &item, rig.context));

    const NetValueShape real{.name = "value", .kind = ValueKind::Float32};
    const NetValueShape integer{.kind = ValueKind::Int32};
    FieldRig lists(ContainerShape<Array<float>>(ValueKind::Array,
                                                Span<const NetValueShape>(&real, 1), &WeightMeta));
    REQUIRE(lists.schema);
    Array<float> list(system);
    REQUIRE((list.TryPushBack(1.0F) && list.TryPushBack(2.2F)));
    CHECK((lists.schema->Settle(0, &list, lists.context) && list[0] == 1.0F && list[1] == 2.0F));
    CHECK(!lists.schema->Settle(0, &list, lists.context));

    const NetValueShape pair[] = {integer, real};
    FieldRig maps(ContainerShape<OrderedMap<int32, float>>(ValueKind::Map, pair, &WeightMeta));
    REQUIRE(maps.schema);
    OrderedMap<int32, float> map(system);
    REQUIRE((map.Insert(4, 3.3F) && map.Insert(5, 1.5F)));
    CHECK(maps.schema->Settle(0, &map, maps.context));
    CHECK((*map.Find(4) == 3.5F && *map.Find(5) == 1.5F));

    FieldRig plain(
        ContainerShape<Array<int32>>(ValueKind::Array, Span<const NetValueShape>(&integer, 1)));
    REQUIRE(plain.schema);
    Array<int32> numbers(system);
    REQUIRE(numbers.TryPushBack(7));
    CHECK((!plain.schema->Settle(0, &numbers, plain.context) && numbers[0] == 7));
}

// 앞의 멤버가 바뀌었으면 뒤의 멤버가 그대로여도 바뀐 것이다. Set의 원소는 키라서 두지 않고
// 그대로다.
TEST(NetSettledValue_TellsOfAnyMemberAndLeavesKeys) {
    struct Gauge {
        float first = 0.2F;
        float second = 1.0F;
    };

    const NetValueShape members[] = {{.id = {11, 1},
                                      .name = "first",
                                      .kind = ValueKind::Float32,
                                      .net = &WeightMeta,
                                      .address = &MemberAddress<&Gauge::first>},
                                     {.id = {11, 2},
                                      .name = "second",
                                      .kind = ValueKind::Float32,
                                      .net = &WeightMeta,
                                      .address = &MemberAddress<&Gauge::second>}};
    FieldRig gauges(NetValueShape{.id = {1, 1},
                                  .name = "gauge",
                                  .kind = ValueKind::Struct,
                                  .type = {20, 2},
                                  .children = members});
    REQUIRE(gauges.schema);
    Gauge gauge;
    CHECK((gauges.schema->Settle(0, &gauge, gauges.context) && gauge.first == 0.0F));
    CHECK(!gauges.schema->Settle(0, &gauge, gauges.context));

    SystemAllocator system;
    const NetValueShape integer{.kind = ValueKind::Int32};
    FieldRig levels(ContainerShape<NetSet<int32>>(
        ValueKind::Set, Span<const NetValueShape>(&integer, 1), &LevelMeta));
    REQUIRE(levels.schema);
    NetSet<int32> set(system);
    REQUIRE(set.Add(9));
    CHECK(!levels.schema->Settle(0, &set, levels.context));
    CHECK((set.Contains(9) && !set.Contains(7)));
}

// 값이 있는지와, 블록 밖에 둔 에셋 번호도 복사한다.
TEST(NetSettledValue_CopiesWhatIsBesideTheBlocks) {
    SystemAllocator system;
    FieldRig optional(ContainerShape<Optional<Item>>(ValueKind::Optional,
                                                     Span<const NetValueShape>(&ItemShape, 1)));
    REQUIRE(optional.schema);
    Optional<Item> value;
    REQUIRE(value.Emplace(system).label.TryAssign("slab"));
    CHECK(optional.schema->Quantize(0, &value, optional.Server(), optional.context));
    CHECK(
        optional.schema->CopyRenumbered(0, optional.Server(), optional.Client(), optional.context));
    CHECK(optional.schema->IsSame(0, optional.Server(), optional.Client()));

    FieldRig soft(
        NetValueShape{.id = {2, 2}, .name = "icon", .kind = ValueKind::SoftObjectReference});
    REQUIRE(soft.schema);
    SoftObjectRef<> icon(system);
    icon.asset = AssetId{Guid{11, 12}};
    REQUIRE(icon.objectPath.TryAssign("Icon"));
    CHECK(soft.schema->Quantize(0, &icon, soft.Server(), soft.context));
    CHECK(soft.schema->CopyRenumbered(0, soft.Server(), soft.Client(), soft.context));
    CHECK(soft.schema->IsSame(0, soft.Server(), soft.Client()));
}

// 복사한 것은 원래 것과 같고 블록을 나눠 갖지 않는다. 메모리가 모자라면 앞의 것이 남는다.
TEST(NetSettledValue_CopiesOwnTheirBlocks) {
    SystemAllocator system;
    FieldRig rig(ContainerShape<Array<Item>>(ValueKind::Array,
                                             Span<const NetValueShape>(&ItemShape, 1), &CountMeta));
    REQUIRE(rig.schema);
    Array<Item> items(system);
    for (const StringView label : {StringView("rope"), StringView("lamp")}) {
        Item item(system);
        REQUIRE(item.label.TryAssign(label));
        item.weight = 2.0F;
        REQUIRE(items.TryPushBack(Move(item)));
    }

    CHECK(rig.schema->Quantize(0, &items, rig.Server(), rig.context));
    CHECK(rig.schema->CopyRenumbered(0, rig.Server(), rig.Client(), rig.context));
    CHECK(rig.schema->IsSame(0, rig.Server(), rig.Client()));
    REQUIRE(items[1].label.TryAssign("torch"));
    CHECK(rig.schema->Quantize(0, &items, rig.Server(), rig.context));
    CHECK(!rig.schema->IsSame(0, rig.Server(), rig.Client()));
    // 앞의 것을 덮는다.
    CHECK(rig.schema->CopyRenumbered(0, rig.Server(), rig.Client(), rig.context));
    CHECK(rig.schema->IsSame(0, rig.Server(), rig.Client()));
}

// 받은 번호를 이쪽 객체의 것으로 바꾼다. 이쪽에 없는 대상은 null이 된다.
TEST(NetSettledValue_RenumbersObjects) {
    // 번호를 거꾸로 매긴다.
    class Reversed final : public NetReferenceCodec {
    public:
        explicit Reversed(NetReferenceCodec& plain) noexcept : plain_(plain) {
        }

        Result<NetObjectReference> FindObject(ObjectHandle object, bool) noexcept override {
            return Result<NetObjectReference>::Success(
                object.IsNull() ? NetObjectReference{}
                                : NetObjectReference{.object = NetObjectId(100 - object.slot, 0)});
        }

        Result<ObjectHandle> ObjectOf(const NetObjectReference& reference,
                                      TypeId type) noexcept override {
            return reference.object.Index() == hidden + 1
                       ? Result<ObjectHandle>::Failure(ErrorCode::TypeMismatch)
                       : plain_.ObjectOf(reference, type);
        }

        bool HasObject(const NetObjectReference&) noexcept override {
            return true;
        }

        void WriteObject(NetBitWriter&, const NetObjectReference&) noexcept override {
        }

        Result<NetObjectReference> ReadObject(NetBitReader&) noexcept override {
            return Result<NetObjectReference>::Failure(ErrorCode::Unsupported);
        }

        NetPlacedName PlacedNameOf(const NetObjectReference&) noexcept override {
            return {};
        }

        Result<void> CheckName(Name) noexcept override {
            return Result<void>::Success();
        }

        void WriteName(NetBitWriter&, Name) noexcept override {
        }

        Result<Name> ReadName(NetBitReader&) noexcept override {
            return Result<Name>::Failure(ErrorCode::Unsupported);
        }

        void WriteAsset(NetBitWriter&, AssetId) noexcept override {
        }

        Result<AssetId> ReadAsset(NetBitReader&) noexcept override {
            return Result<AssetId>::Failure(ErrorCode::Unsupported);
        }

        void WriteClass(NetBitWriter&, TypeId) noexcept override {
        }

        Result<TypeId> ReadClass(NetBitReader&) noexcept override {
            return Result<TypeId>::Failure(ErrorCode::Unsupported);
        }

        Result<void> CheckClass(TypeId, TypeId) noexcept override {
            return Result<void>::Success();
        }

        NameLease TextOf(Name name) noexcept override {
            return plain_.TextOf(name);
        }

        uint32 hidden = 50; // 이 slot의 객체는 이쪽에 없다

    private:
        NetReferenceCodec& plain_;
    };

    SystemAllocator system;
    const NetValueShape pair[] = {{.kind = ValueKind::Int32},
                                  {.kind = ValueKind::WeakObjectReference}};
    using Members = NetMap<int32, WeakObjectRef<Object>>;
    FieldRig rig(ContainerShape<Members>(ValueKind::Map, pair, &CountMeta));
    REQUIRE(rig.schema);
    Members members(system);
    for (int32 key = 1; key <= 5; ++key) {
        REQUIRE(members.InsertOrAssign(
            key, WeakObjectRef<Object>(ObjectHandle{1, static_cast<uint32>(key), 1})));
    }

    Reversed reversed(rig.references);
    const NetValueContext context{.references = &reversed};
    CHECK(rig.schema->Quantize(0, &members, rig.Server(), rig.context));
    CHECK(rig.schema->CopyRenumbered(0, rig.Server(), rig.Client(), context));
    CHECK(!rig.schema->IsSame(0, rig.Server(), rig.Client()));
    // 이쪽 객체를 바로 양자화한 것과 같다.
    CHECK(rig.schema->Quantize(0, &members, rig.Server(), context));
    CHECK(rig.schema->IsSame(0, rig.Server(), rig.Client()));

    CHECK(rig.schema->Quantize(0, &members, rig.Server(), rig.context));
    reversed.hidden = 3;
    CHECK(rig.schema->CopyRenumbered(0, rig.Server(), rig.Client(), context));
    REQUIRE(members.InsertOrAssign(3, WeakObjectRef<Object>()));
    CHECK(rig.schema->Quantize(0, &members, rig.Server(), context));
    CHECK(rig.schema->IsSame(0, rig.Server(), rig.Client()));
}

} // namespace net_settled_value_tests_file
} // namespace rocks::net::test

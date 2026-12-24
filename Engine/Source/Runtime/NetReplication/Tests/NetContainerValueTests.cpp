#include "NetValueTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ClassRef.h>
#include <Object/NetContainers.h>
#include <TestSupport/NFailAllocator.h>

namespace rocks::net::test {
namespace net_container_value_tests_file {

using rocks::test::NFailAllocator;

struct Item {
    explicit Item(Allocator& allocator) noexcept : label(allocator) {
    }

    int32 count = 0;
    String label;
    float weight = 0.0F;
};

enum class Grade : uint8 {
    Low,
    High
};

constexpr EnumeratorSchema GradeValues[] = {{.name = "Low", .value = 0},
                                            {.name = "High", .value = 1}};
constexpr EnumSchema GradeSchema{
    .id = {40, 9}, .name = "Grade", .underlying = ValueKind::UInt8, .values = GradeValues};

const FieldNetMeta WeightMeta{.precision = 0.5};
const FieldNetMeta LabelMeta{.maxCount = 16};

const NetValueShape ItemMembers[] = {{.id = {10, 1},
                                      .name = "count",
                                      .kind = ValueKind::Int32,
                                      .address = &MemberAddress<&Item::count>},
                                     {.id = {10, 2},
                                      .name = "label",
                                      .kind = ValueKind::Utf8String,
                                      .net = &LabelMeta,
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

bool SameItem(const Item& left, const Item& right) noexcept {
    return left.count == right.count && left.label.View() == right.label.View() &&
           left.weight == right.weight;
}

void FillItem(Item& item, int32 count, StringView label, float weight) noexcept {
    item.count = count;
    CHECK(item.label.TryAssign(label));
    item.weight = weight;
}

TEST(NetContainerValue_StructMembersRoundTrip) {
    SystemAllocator system;
    FieldRig rig(ItemShape);
    CHECK(rig.schema);
    CHECK(rig.schema->FieldNode(0).childCount == 3);
    Item item(system);
    Item received(system);
    FillItem(item, -7, "Rock", 1.5F);
    CHECK(rig.Send(&item, &received) && SameItem(item, received));

    // 멤버 하나만 바뀌어도 바뀐 것이고, 정밀도보다 작은 차이는 아니다.
    item.weight = 1.6F;
    CHECK(!rig.schema->Quantize(0, &item, rig.Server(), rig.context).Value());
    CHECK(item.label.TryAssign("Rick"));
    CHECK(rig.schema->Quantize(0, &item, rig.Server(), rig.context).Value());
    CHECK(!rig.schema->IsSame(0, rig.Server(), rig.Client()));
}

TEST(NetContainerValue_ArraysRoundTrip) {
    SystemAllocator system;
    const FieldNetMeta meta{.maxCount = 5};
    const auto shape = ContainerShape<Array<Item>>(ValueKind::Array,
                                                   Span<const NetValueShape>(&ItemShape, 1), &meta);
    FieldRig rig(shape);
    CHECK(rig.schema);
    Array<Item> items(system);
    Array<Item> received(system);
    for (int32 count = 0; count <= 5; ++count) {
        CHECK(rig.Send(&items, &received));
        CHECK(received.Size() == items.Size());
        for (usize index = 0; index < items.Size(); ++index) {
            CHECK(SameItem(items[index], received[index]));
        }

        Item item(system);
        FillItem(item, count, count % 2 == 0 ? "" : "odd", static_cast<float>(count));
        CHECK(items.TryPushBack(Move(item)));
    }

    CHECK(rig.schema->Quantize(0, &items, rig.Server(), rig.context).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(rig.schema->IsSame(0, rig.Server(), rig.Client()));
    items.Clear();
    CHECK(rig.Send(&items, &received) && received.IsEmpty() && rig.bits == 3);
}

TEST(NetContainerValue_ElementsTakeTheFieldSpecifiers) {
    SystemAllocator system;
    const FieldNetMeta range{.hasRange = true, .integerSpan = 7, .maxCount = 7};
    const NetValueShape element{.kind = ValueKind::UInt32};
    FieldRig rig(ContainerShape<Array<uint32>>(ValueKind::Array,
                                               Span<const NetValueShape>(&element, 1), &range));
    CHECK(rig.schema);
    Array<uint32> values(system);
    Array<uint32> received(system);
    for (uint32 value : {7U, 0U, 9U}) {
        CHECK(values.TryPushBack(value));
    }

    CHECK(rig.Send(&values, &received) && rig.bits == 3 + 3 * 3);
    CHECK(received.Size() == 3 && received[0] == 7 && received[1] == 0 && received[2] == 7);
    CHECK(rig.schema->ClampedCount(0) == 1);
}

TEST(NetContainerValue_MapsAreWrittenInKeyOrder) {
    SystemAllocator system;
    using Scores = OrderedMap<int32, float>;
    const FieldNetMeta meta{.precision = 0.5, .maxCount = 32};
    const NetValueShape parts[] = {{.kind = ValueKind::Int32}, {.kind = ValueKind::Float32}};
    const auto shape = ContainerShape<Scores>(ValueKind::Map, parts, &meta);
    FieldRig rig(shape);
    FieldRig other(shape);
    CHECK(rig.schema && other.schema);
    Scores forward(system);
    Scores backward(system);
    for (int32 key = -8; key < 8; ++key) {
        CHECK(forward.Insert(key, static_cast<float>(key)));
        CHECK(backward.Insert(-1 - key, static_cast<float>(-1 - key)));
    }

    Scores received(system);
    CHECK(rig.Send(&forward, &received) && received.Count() == 16);
    CHECK(received.Find(-8) != nullptr && *received.Find(-8) == -8.0F);
    CHECK(other.Send(&backward, &received));
    // 넣은 순서가 달라도 같은 bit다.
    CHECK(rig.bits == other.bits && platform::MemoryCompare(rig.wire, other.wire, 200) == 0);

    // 키가 커지지 않으면 거절한다.
    for (const int32 second : {5, 4}) {
        uint8 wire[64] = {};
        NetBitWriter writer(wire);
        writer.WriteBounded(2, 32);
        for (const int32 key : {5, second}) {
            writer.WriteVarInt(key);
            writer.WriteVarInt(0);
        }

        NetBitReader reader(writer.View());
        CHECK(!rig.schema->Read(0, reader, rig.Client(), NetAudience::Observer, rig.context));
    }
}

TEST(NetContainerValue_SetsOfStringsAndNames) {
    SystemAllocator system;
    NamePool names(system);
    CHECK(names.Initialize());
    {
        const FieldNetMeta four{.maxCount = 1};
        const NetValueShape text{.kind = ValueKind::Utf8String};
        FieldRig strings(ContainerShape<OrderedSet<String>>(
            ValueKind::Set, Span<const NetValueShape>(&text, 1), &four));
        CHECK(strings.schema);
        OrderedSet<String> words(system);
        OrderedSet<String> receivedWords(system);
        String word(system);
        CHECK(word.TryAssign("moss"));
        CHECK(words.Add(Move(word)));
        CHECK(strings.Send(&words, &receivedWords) && receivedWords == words);

        const NetValueShape name{.kind = ValueKind::Name};
        FieldRig tags(
            ContainerShape<OrderedSet<Name>>(ValueKind::Set, Span<const NetValueShape>(&name, 1)));
        CHECK(tags.schema);
        tags.references = PlainReferences(&names);
        tags.slackBits = 1024;
        OrderedSet<Name> values(system);
        OrderedSet<Name> received(system);
        for (const char* source : {"Zinc", "Ash", "Moss"}) {
            CHECK(values.Add(names.TryIntern(source).Value()));
        }

        CHECK(tags.Send(&values, &received) && received.Count() == 3);
        // 글자 순서로 늘어놓는다.
        CHECK(*received.begin() == names.TryIntern("Ash").Value());

        // 이름 표는 비교할 때마다가 아니라 이름마다 한 번 본다. 이미 순서대로인지 보는 데에는
        // 이웃한 둘씩 본다.
        values.Clear();
        constexpr uint32 Names = 60;
        for (uint32 index = 0; index < Names; ++index) {
            char text[] = "N00";
            text[1] = static_cast<char>('a' + index * 7 % Names / 10);
            text[2] = static_cast<char>('a' + index * 7 % Names % 10);
            CHECK(values.Add(names.TryIntern(text).Value()));
        }

        tags.references.textReads = 0;
        CHECK(tags.schema->Quantize(0, &values, tags.Server(), tags.context));
        CHECK(tags.references.textReads <= Names * 3);
    }

    CHECK(names.Shutdown());
}

// 겹친 키를 버릴 때 그 값의 문자열도 돌려주고, 정렬하다 할당이 실패해도 이전 상태가 남는다.
TEST(NetContainerValue_MergedEntriesReleaseTheirStrings) {
    SystemAllocator system;
    NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    const NetValueShape bag[] = {{.kind = ValueKind::Enum, .enumeration = &GradeSchema}, ItemShape};
    const FieldNetMeta six{.maxCount = 6};
    FieldRig items(ContainerShape<OrderedMap<Grade, Item>>(ValueKind::Map, bag, &six));
    REQUIRE(items.schema);
    OrderedMap<Grade, Item> values(system);
    for (uint64 key = 5; key > 0; --key) {
        Item item(system);
        FillItem(item, static_cast<int32>(key), "label", 1.0F);
        // 선언하지 않은 값은 모두 같은 열거자가 된다.
        CHECK(values.Insert(static_cast<Grade>(10 + key), Move(item)));
    }

    OrderedMap<Grade, Item> received(system);
    CHECK(items.Send(&values, &received) && received.Count() == 1);

    Item extra(system);
    FillItem(extra, 9, "extra", 1.0F);
    CHECK(values.Insert(received.Contains(Grade::Low) ? Grade::High : Grade::Low, Move(extra)));
    uint64 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        alignas(NetStateAlignment) uint8 before[64] = {};
        platform::MemoryCopy(before, items.Server().Data(), items.schema->StateSize());
        failing.FailOnAttempt(attempt);
        const auto changed = items.schema->Quantize(0, &values, items.Server(), items.context);
        failing.DisableFailure();
        if (changed) {
            CHECK(changed.Value());
            break;
        }

        ++failures;
        CHECK(changed.Error() == ErrorCode::OutOfMemory);
        CHECK(platform::MemoryCompare(before, items.Server().Data(), items.schema->StateSize()) ==
              0);
    }

    CHECK(failures == 9); // 원소 블록, 문자열 여섯, 정렬 순서, 정렬한 블록
}

TEST(NetContainerValue_ShortInputCannotAskForManyElements) {
    SystemAllocator system;
    const FieldNetMeta meta{.maxCount = 16'000};
    const NetValueShape flag{.kind = ValueKind::Bool};
    FieldRig rig(
        ContainerShape<Array<bool>>(ValueKind::Array, Span<const NetValueShape>(&flag, 1), &meta));
    CHECK(rig.schema);
    uint8 wire[4] = {};
    NetBitWriter writer(wire);
    writer.WriteBounded(15'000, 16'000);
    NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    failing.FailOnAttempt(1);
    NetBitReader reader(writer.View());
    const auto read = rig.schema->Read(0, reader, rig.Client(), NetAudience::Observer, rig.context);
    CHECK(!read && read.Error() == ErrorCode::CorruptData); // 할당하지 않았다
    failing.DisableFailure();
}

TEST(NetContainerValue_ClampedKeysKeepTheFirst) {
    SystemAllocator system;
    const NetValueShape element{.kind = ValueKind::UInt8};
    const FieldNetMeta range{.hasRange = true, .integerSpan = 3, .maxCount = 8};
    FieldRig rig(ContainerShape<OrderedSet<uint8>>(ValueKind::Set,
                                                   Span<const NetValueShape>(&element, 1), &range));
    OrderedSet<uint8> values(system);
    OrderedSet<uint8> received(system);
    for (const uint8 value : {uint8{9}, uint8{1}, uint8{8}, uint8{3}, uint8{200}}) {
        CHECK(values.Add(value));
    }

    CHECK(rig.Send(&values, &received) && received.Count() == 2);
    CHECK(received.Contains(uint8{1}) && received.Contains(uint8{3}));
    CHECK(rig.schema->ClampedCount(0) == 1);
}

TEST(NetContainerValue_ReferenceKeysMustBeInOrder) {
    SystemAllocator system;
    const FieldNetMeta meta{.maxCount = 4};
    const NetValueShape element{.kind = ValueKind::AssetId};
    FieldRig rig(ContainerShape<OrderedSet<AssetId>>(
        ValueKind::Set, Span<const NetValueShape>(&element, 1), &meta));
    REQUIRE(rig.schema);
    rig.slackBits = 512;
    const AssetId low{{1, 0}};
    const AssetId high{{3, 0}};
    OrderedSet<AssetId> values(system);
    CHECK((values.Add(high) && values.Add(low) && values.Add(AssetId{})));
    OrderedSet<AssetId> received(system);
    CHECK((rig.Send(&values, &received) && received.Count() == 3 && received.Contains(high)));

    const AssetId wrong[][2] = {{high, low}, {low, low}, {low, AssetId{}}};
    for (const auto& pair : wrong) {
        uint8 wire[64] = {};
        NetBitWriter writer(wire);
        writer.WriteBounded(2, 4);
        rig.references.WriteAsset(writer, pair[0]);
        rig.references.WriteAsset(writer, pair[1]);
        NetBitReader reader(writer.View());
        auto read = rig.schema->Read(0, reader, rig.Client(), NetAudience::Observer, rig.context);
        CHECK((!read && read.Error() == ErrorCode::CorruptData));
    }
}

using ClassKey = ClassRef<Object>;
constexpr uint64 UnknownClasses = 77;

template <class Container>
concept HoldsValues = requires(Container& container) { container.Insert(ClassKey(), 0); };

template <class Container>
void AddKey(Container& container, TypeId key, int32 value) noexcept {
    if constexpr (HoldsValues<Container>) {
        CHECK(container.Insert(ClassKey(key), value));
    } else {
        (void)value;
        CHECK(container.Add(ClassKey(key)));
    }
}

template <class Container>
bool HasKey(const Container& container, TypeId key, int32 value) noexcept {
    if constexpr (HoldsValues<Container>) {
        const int32* found = container.Find(ClassKey(key));
        return found != nullptr && *found == value;
    } else {
        (void)value;
        return container.Contains(ClassKey(key));
    }
}

// 앞에서부터 아는 클래스와 모르는 클래스를 mask대로 섞는다. withNull이면 null 키도 있다.
template <class Container>
void CheckRejectedKeys(ValueKind kind, bool map) noexcept {
    SystemAllocator system;
    const NetValueShape parts[] = {{.name = "key", .kind = ValueKind::ClassReference},
                                   {.name = "value", .kind = ValueKind::Int32}};
    const auto shape =
        ContainerShape<Container>(kind, Span<const NetValueShape>(parts, map ? 2 : 1));
    constexpr uint32 Entries = 4;
    for (uint32 mask = 0; mask < (1U << Entries); ++mask) {
        for (const bool withNull : {false, true}) {
            FieldRig rig(shape);
            REQUIRE(rig.schema);
            rig.references.unknownClasses = UnknownClasses;
            Container sent(system);
            Container received(system);
            AddKey(received, Guid{1, 100}, -1);
            usize kept = withNull ? 1 : 0;
            const auto keyOf = [&](uint32 entry) noexcept {
                // 순서는 ID로 정해지므로 모르는 것이 처음, 가운데, 끝에 모두 온다.
                return ((mask >> entry) & 1) != 0 ? Guid{UnknownClasses, entry + 1}
                                                  : Guid{UnknownClasses + entry % 2 * 2 - 1, entry};
            };
            for (uint32 entry = 0; entry < Entries; ++entry) {
                AddKey(sent, keyOf(entry), static_cast<int32>(entry));
                kept += ((mask >> entry) & 1) == 0;
            }

            if (withNull) {
                AddKey(sent, TypeId{}, 50);
            }

            CHECK((rig.Send(&sent, &received) && received.Count() == kept));
            CHECK(HasKey(received, TypeId{}, 50) == withNull);
            for (uint32 entry = 0; entry < Entries; ++entry) {
                CHECK(HasKey(received, keyOf(entry), static_cast<int32>(entry)) ==
                      (((mask >> entry) & 1) == 0));
            }
        }
    }

    // 검사를 지금 할 수 없거나 메모리가 모자라면 아무것도 바꾸지 않는다.
    FieldRig rig(shape);
    REQUIRE(rig.schema);
    rig.references.unknownClasses = UnknownClasses;
    Container sent(system);
    Container received(system);
    AddKey(sent, Guid{UnknownClasses, 1}, 1);
    AddKey(sent, Guid{1, 1}, 2);
    AddKey(received, Guid{1, 100}, -1);
    rig.references.classError = ErrorCode::Busy;
    CHECK(!rig.Send(&sent, &received));
    CHECK((received.Count() == 1 && HasKey(received, Guid{1, 100}, -1)));
    rig.references.classError = ErrorCode::None;
    NFailAllocator failing(system);
    {
        ScopedNetAllocatorOverride scope(failing);
        failing.FailFromAttempt(1);
        CHECK(rig.schema->Dequantize(0, rig.Client(), &received, rig.context).Error() ==
              ErrorCode::OutOfMemory);
        failing.DisableFailure();
    }

    CHECK((received.Count() == 1 && HasKey(received, Guid{1, 100}, -1)));
    CHECK(rig.schema->Dequantize(0, rig.Client(), &received, rig.context));
    CHECK((received.Count() == 1 && HasKey(received, Guid{1, 1}, 2)));
}

// 이쪽이 받을 수 없는 클래스가 키면 그 원소만 빠진다. null로 바꾸면 키가 겹친다.
TEST(NetContainerValue_RejectedClassKeysLeaveTheRest) {
    CheckRejectedKeys<OrderedSet<ClassKey>>(ValueKind::Set, false);
    CheckRejectedKeys<OrderedMap<ClassKey, int32>>(ValueKind::Map, true);
    CheckRejectedKeys<NetSet<ClassKey>>(ValueKind::Set, false);
    CheckRejectedKeys<NetMap<ClassKey, int32>>(ValueKind::Map, true);
}

TEST(NetContainerValue_OptionalAndFixedArray) {
    SystemAllocator system;
    const NetValueShape child = ItemShape;
    FieldRig optional(
        ContainerShape<Optional<Item>>(ValueKind::Optional, Span<const NetValueShape>(&child, 1)));
    CHECK(optional.schema);
    Optional<Item> value;
    Optional<Item> received;
    received.Emplace(system);
    CHECK(optional.Send(&value, &received) && !received.HasValue() && optional.bits == 1);
    FillItem(value.Emplace(system), 4, "slab", 2.0F);
    CHECK(optional.Send(&value, &received) && received.HasValue());
    CHECK(SameItem(*value, *received));
    value.Reset();
    CHECK(optional.Send(&value, &received) && !received.HasValue());

    const NetValueShape number{.kind = ValueKind::Int16};
    FieldRig fixed(ContainerShape<int16[3]>(ValueKind::StaticArray,
                                            Span<const NetValueShape>(&number, 1), nullptr, 3));
    CHECK(fixed.schema);
    const int16 numbers[3] = {-1, 300, 7};
    int16 receivedNumbers[3] = {};
    CHECK(fixed.Send(&numbers, &receivedNumbers));
    CHECK(receivedNumbers[0] == -1 && receivedNumbers[1] == 300 && receivedNumbers[2] == 7);
}

const NetValueShape TransformMembers[] = {{.id = {30, 1},
                                           .name = "rotation",
                                           .kind = ValueKind::Struct,
                                           .math = NetMathType::Quatd,
                                           .address = &MemberAddress<&Transform::rotation>},
                                          {.id = {30, 2},
                                           .name = "translation",
                                           .kind = ValueKind::Struct,
                                           .math = NetMathType::Vec3d,
                                           .address = &MemberAddress<&Transform::translation>},
                                          {.id = {30, 3},
                                           .name = "scale",
                                           .kind = ValueKind::Struct,
                                           .math = NetMathType::Vec3d,
                                           .address = &MemberAddress<&Transform::scale>}};

TEST(NetContainerValue_TransformSpreadsItsSpecifiers) {
    const FieldNetMeta meta{.precision = 1.0, .componentBits = 12};
    FieldRig rig({.id = {1, 0},
                  .name = "placement",
                  .kind = ValueKind::Struct,
                  .math = NetMathType::Transform,
                  .net = &meta,
                  .children = TransformMembers});
    CHECK(rig.schema);
    Transform value;
    value.translation = Vec3d(10.4, -20.6, 0.0);
    value.scale = Vec3d(0.25, 0.5, 1.0);
    Transform received;
    CHECK(rig.Send(&value, &received));
    CHECK(received.translation == Vec3d(10.0, -21.0, 0.0));
    CHECK(received.scale == value.scale); // 크기는 줄이지 않는다
    CHECK(rig.schema->Nodes()[rig.schema->FieldNode(0).firstChild].observed.bits == 12);
}

TEST(NetContainerValue_AllocationFailureKeepsTheOldState) {
    SystemAllocator system;
    NFailAllocator failing(system);
    const FieldNetMeta meta{.maxCount = 6};
    const auto shape = ContainerShape<Array<Item>>(ValueKind::Array,
                                                   Span<const NetValueShape>(&ItemShape, 1), &meta);
    ScopedNetAllocatorOverride scope(failing);
    for (uint64 attempt = 1;; ++attempt) {
        failing.FailOnAttempt(attempt);
        const NetSchemaSource source{.name = "Rig", .fields = Span<const NetValueShape>(&shape, 1)};
        const auto made = NetSchema::TryMake(source);
        failing.DisableFailure();
        if (made) {
            CHECK(attempt > 1);
            break;
        }

        CHECK(made.Error() == ErrorCode::OutOfMemory);
    }

    FieldRig rig(shape);
    Array<Item> first(system);
    Array<Item> second(system);
    for (int32 index = 0; index < 3; ++index) {
        Item a(system);
        Item b(system);
        FillItem(a, index, "first", 1.0F);
        FillItem(b, index, "second", 1.0F);
        CHECK(first.TryPushBack(Move(a)) && second.TryPushBack(Move(b)));
    }

    Array<Item> received(system);
    CHECK(rig.Send(&first, &received));
    uint64 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto changed = rig.schema->Quantize(0, &second, rig.Server(), rig.context);
        failing.DisableFailure();
        if (changed) {
            CHECK(changed.Value());
            break;
        }

        ++failures;
        CHECK(changed.Error() == ErrorCode::OutOfMemory);
        CHECK(rig.schema->IsSame(0, rig.Server(), rig.Client()));
    }

    CHECK(failures == 4); // 원소 블록 하나와 문자열 셋
    CHECK(rig.schema->RejectedCount(0) == 0);

    NetBitWriter writer(rig.wire);
    rig.schema->Write(0, rig.Server(), writer, NetAudience::Observer, rig.context);
    for (uint64 attempt = 1; attempt <= failures; ++attempt) {
        NetBitReader reader(writer.View());
        failing.FailOnAttempt(attempt);
        auto read = rig.schema->Read(0, reader, rig.Client(), NetAudience::Observer, rig.context);
        failing.DisableFailure();
        CHECK(!read && read.Error() == ErrorCode::OutOfMemory);
        CHECK(reader.HasFailed()); // 값 중간에 멈췄으므로 이어 읽지 못한다
        CHECK(!rig.schema->IsSame(0, rig.Server(), rig.Client()));
        CHECK(rig.schema->Dequantize(0, rig.Client(), &received, rig.context));
        CHECK(received[2].label.View() == "first");
    }
}

// 상대가 보낸 아무 bit나 읽어도 멈추거나 상태를 망가뜨리지 않고, 받아들인 값은 다시 쓰면 같은
// 값이다.
TEST(NetContainerValue_ArbitraryBitsAreSafe) {
    SystemAllocator system;
    using Bag = OrderedMap<int32, Item>;
    const FieldNetMeta meta{.maxCount = 6};
    const NetValueShape parts[] = {{.kind = ValueKind::Int32}, ItemShape};
    FieldRig rig(ContainerShape<Bag>(ValueKind::Map, parts, &meta));
    CHECK(rig.schema);
    RandomStream random(11);
    uint32 accepted = 0;
    for (uint32 round = 0; round < 20'000; ++round) {
        uint8 bytes[48];
        // 작은 byte를 많이 섞어 짧은 길이와 유효한 UTF-8이 자주 나오게 한다.
        for (uint8& byte : bytes) {
            const double draw = random.NextDouble01();
            byte = draw < 0.6 ? static_cast<uint8>(draw * 32.0)
                              : static_cast<uint8>(random.NextDouble01() * 256.0);
        }

        const usize size = 1 + static_cast<usize>(random.NextDouble01() * 47.0);
        NetBitReader reader(Span<const uint8>(bytes, size));
        auto read = rig.schema->Read(0, reader, rig.Client(), NetAudience::Observer, rig.context);
        CHECK(static_cast<bool>(read) == !reader.HasFailed());
        if (!read) {
            CHECK(read.Error() == ErrorCode::CorruptData);
            continue;
        }

        ++accepted;
        NetBitWriter writer(rig.wire);
        rig.schema->Write(0, rig.Client(), writer, NetAudience::Observer, rig.context);
        NetBitReader again(writer.View());
        CHECK(rig.schema->Read(0, again, rig.Server(), NetAudience::Observer, rig.context));
        CHECK(rig.schema->IsSame(0, rig.Server(), rig.Client()));
        Bag received(system);
        CHECK(rig.schema->Dequantize(0, rig.Client(), &received, rig.context));
    }

    CHECK(accepted > 100);
}

} // namespace net_container_value_tests_file
} // namespace rocks::net::test

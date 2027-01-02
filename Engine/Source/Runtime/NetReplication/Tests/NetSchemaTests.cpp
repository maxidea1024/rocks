#include "NetValueTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/NetContainers.h>

namespace rocks::net::test {
namespace net_schema_tests_file {

struct StrongHolder {
    ObjectRef<Object> item;
};

struct Pair {
    int32 first = 0;
    float second = 0.0F;
};

const NetValueShape PairMembers[] = {{.id = {10, 1},
                                      .name = "first",
                                      .kind = ValueKind::Int32,
                                      .address = &MemberAddress<&Pair::first>},
                                     {.id = {10, 2},
                                      .name = "second",
                                      .kind = ValueKind::Float32,
                                      .address = &MemberAddress<&Pair::second>}};

constexpr EnumeratorSchema Enumerator(int64 value) noexcept {
    return {.name = "Value", .value = value};
}

Span<const char> Group(StringView name) noexcept {
    return Span<const char>(name.Data(), name.ByteCount());
}

UniquePtr<NetSchema> Make(Span<const NetValueShape> fields, Guid type = {1, 1}) noexcept {
    NetSchemaFailure failure;
    auto made = NetSchema::TryMake({.type = type, .name = "Chest", .fields = fields}, &failure);
    CHECK(made);
    return made ? Move(made.Value()) : UniquePtr<NetSchema>();
}

ErrorCode FailureOf(const NetValueShape& shape) noexcept {
    NetSchemaFailure failure;
    const auto made = NetSchema::TryMake(
        {.name = "Chest", .fields = Span<const NetValueShape>(&shape, 1)}, &failure);
    CHECK(!made);
    CHECK(StringView(failure.reason).ByteCount() != 0);
    CHECK(failure.field == shape.name);
    return made ? ErrorCode::None : made.Error();
}

TEST(NetSchema_FieldsKeepOrderNamesAndLayout) {
    const NetValueShape shapes[] = {{.id = {1, 1}, .name = "open", .kind = ValueKind::Bool},
                                    {.id = {1, 2}, .name = "seed", .kind = ValueKind::UInt64},
                                    {.id = {1, 3}, .name = "small", .kind = ValueKind::UInt16}};
    const auto schema = Make(shapes);
    CHECK(schema->Fields().Size() == 3);
    CHECK(schema->Name() == "Chest");
    CHECK(schema->Fields()[1].name == "seed");
    CHECK(schema->FieldNode(0).stateOffset == 0);
    CHECK(schema->FieldNode(1).stateOffset == 8);
    CHECK(schema->FieldNode(2).stateOffset == 16);
    CHECK(schema->StateSize() == 24);
    const auto empty = Make({});
    CHECK(empty->StateSize() == 0 && empty->Fields().IsEmpty());
}

TEST(NetSchema_MasksFollowConditionsAndGroups) {
    const FieldNetMeta owner{.condition = NetFieldCondition::OwnerOnly};
    const FieldNetMeta skip{.condition = NetFieldCondition::SkipOwner, .group = Group("Team")};
    const FieldNetMeta initial{.condition = NetFieldCondition::InitialOnly};
    const FieldNetMeta team{.group = Group("Team")};
    const FieldNetMeta party{.group = Group("Party")};
    const NetValueShape shapes[] = {
        {.id = {1, 0}, .name = "a", .kind = ValueKind::Bool},
        {.id = {1, 1}, .name = "b", .kind = ValueKind::Bool, .net = &owner},
        {.id = {1, 2}, .name = "c", .kind = ValueKind::Bool, .net = &skip},
        {.id = {1, 3}, .name = "d", .kind = ValueKind::Bool, .net = &initial},
        {.id = {1, 4}, .name = "e", .kind = ValueKind::Bool, .net = &party},
        {.id = {1, 5}, .name = "f", .kind = ValueKind::Bool, .net = &team}};
    const auto schema = Make(shapes);
    CHECK(schema->OwnerFields().words[0] == 0b110011);
    CHECK(schema->OtherFields().words[0] == 0b110101);
    CHECK(schema->InitialFields().words[0] == 0b001000);
    CHECK(schema->Groups().Size() == 2);
    CHECK(schema->Groups()[0].View() == "Team");
    CHECK(schema->GroupFields(0).words[0] == 0b100100);
    CHECK(schema->GroupFields(1).words[0] == 0b010000);
    CHECK(schema->Fields()[0].group == NetSchemaField::NoGroup);
    CHECK(schema->PredictedFields().IsEmpty());
}

TEST(NetSchema_SplitGivesEveryMemberItsOwnField) {
    const FieldNetMeta split{.condition = NetFieldCondition::OwnerOnly, .split = true};
    const NetValueShape shapes[] = {{.id = {1, 0}, .name = "open", .kind = ValueKind::Bool},
                                    {.id = {1, 1},
                                     .name = "pair",
                                     .kind = ValueKind::Struct,
                                     .net = &split,
                                     .children = PairMembers}};
    const auto schema = Make(shapes);
    CHECK(schema->Fields().Size() == 3);
    CHECK(schema->Fields()[2].name == "second" && schema->Fields()[2].source == 1);
    CHECK(schema->OtherFields().words[0] == 0b001);
    alignas(NetStateAlignment) uint8 bytes[64] = {};
    const Span<uint8> state(bytes, sizeof(bytes));
    Pair pair{7, 2.0F};
    const NetValueContext context;
    CHECK(schema->Quantize(1, &pair, state, context).Value());
    CHECK(schema->Quantize(2, &pair, state, context).Value());
    pair.second = 3.0F;
    CHECK(!schema->Quantize(1, &pair, state, context).Value());
    CHECK(schema->Quantize(2, &pair, state, context).Value());
    Pair received;
    CHECK(schema->Dequantize(2, state, &received, context));
    CHECK(received.first == 0 && received.second == 3.0F);
    schema->ReleaseState(state);
}

TEST(NetSchema_RejectsWhatCannotBeReplicated) {
    const auto shape = [](ValueKind kind, const FieldNetMeta* net = nullptr,
                          NetMathType math = NetMathType::None) noexcept {
        return NetValueShape{.id = {1, 0}, .name = "bad", .kind = kind, .math = math, .net = net};
    };

    for (const ValueKind kind : {ValueKind::Opaque, ValueKind::Digest256,
                                 ValueKind::InstancedStruct, ValueKind::PropertyBag}) {
        CHECK(FailureOf(shape(kind)) == ErrorCode::Unsupported);
    }

    CHECK(FailureOf(shape(ValueKind::Enum)) == ErrorCode::InvalidArgument);
    CHECK(FailureOf(shape(ValueKind::Array)) == ErrorCode::InvalidArgument);

    const FieldNetMeta precision{.precision = 0.5};
    const FieldNetMeta negative{.precision = -0.5};
    const FieldNetMeta bits{.componentBits = 10};
    const FieldNetMeta manyBits{.componentBits = 21};
    const FieldNetMeta count{.maxCount = 4};
    const FieldNetMeta hugeCount{.maxCount = NetMaxElementCount + 1};
    const FieldNetMeta direction{.quantize = NetQuantizeMode::Direction};
    const FieldNetMeta scale{.quantize = NetQuantizeMode::Scale};
    const FieldNetMeta scaleBits{.quantize = NetQuantizeMode::Scale, .componentBits = 10};
    const FieldNetMeta scalePrecision{.quantize = NetQuantizeMode::Scale, .precision = 1.0};
    const FieldNetMeta full{.quantize = NetQuantizeMode::Full};
    const FieldNetMeta fullBits{.quantize = NetQuantizeMode::Full, .componentBits = 10};
    const FieldNetMeta fullPrecision{.quantize = NetQuantizeMode::Full, .precision = 1.0};
    const FieldNetMeta emptyRange{.hasRange = true};
    const FieldNetMeta wideRange{.hasRange = true, .integerSpan = 256};
    const FieldNetMeta lowRange{
        .hasRange = true, .integerMinimum = static_cast<uint64>(int64{-129}), .integerSpan = 1};
    const FieldNetMeta wrapRange{.hasRange = true, .integerMinimum = 255, .integerSpan = 1};
    const FieldNetMeta realRange{.hasRange = true, .realMaximum = 1.0};
    const FieldNetMeta fineRange{.hasRange = true, .realMaximum = 1.0, .precision = 1.0e-12};
    const FieldNetMeta skipped{.condition = NetFieldCondition::SkipOwner, .predicted = true};
    const FieldNetMeta initial{.condition = NetFieldCondition::InitialOnly, .predicted = true};
    const FieldNetMeta grouped{.predicted = true, .group = Group("Team")};
    const FieldNetMeta neverShown{.condition = NetFieldCondition::InitialOnly, .atViewTime = true};
    const FieldNetMeta split{.split = true};
    const NetValueShape bad[] = {shape(ValueKind::Int32, &precision),
                                 shape(ValueKind::Int32, &neverShown),
                                 shape(ValueKind::Bool, &wideRange),
                                 shape(ValueKind::Float32, &negative),
                                 shape(ValueKind::Float32, &bits),
                                 shape(ValueKind::Float32, &count),
                                 shape(ValueKind::Bool, &full),
                                 shape(ValueKind::Float32, &realRange),
                                 shape(ValueKind::Float32, &fineRange),
                                 shape(ValueKind::Float32, &direction),
                                 shape(ValueKind::Float32, &scale),
                                 shape(ValueKind::Struct, &scale, NetMathType::Quat),
                                 shape(ValueKind::Struct, &scaleBits, NetMathType::Vec3),
                                 shape(ValueKind::Struct, &scalePrecision, NetMathType::Vec3d),
                                 shape(ValueKind::UInt8, &emptyRange),
                                 shape(ValueKind::UInt8, &wideRange),
                                 shape(ValueKind::UInt8, &wrapRange),
                                 shape(ValueKind::Int8, &lowRange),
                                 shape(ValueKind::Utf8String, &hugeCount),
                                 shape(ValueKind::Utf8String, &precision),
                                 shape(ValueKind::Bool, &skipped),
                                 shape(ValueKind::Bool, &initial),
                                 shape(ValueKind::Bool, &grouped),
                                 shape(ValueKind::Bool, &split),
                                 shape(ValueKind::Struct, &precision),
                                 shape(ValueKind::Struct, &manyBits, NetMathType::Quat),
                                 shape(ValueKind::Struct, &fullBits, NetMathType::Quat),
                                 shape(ValueKind::Struct, &precision, NetMathType::Quat),
                                 shape(ValueKind::Struct, &bits, NetMathType::Rotator),
                                 shape(ValueKind::Struct, &bits, NetMathType::Vec3),
                                 shape(ValueKind::Struct, &fullPrecision, NetMathType::Vec3),
                                 shape(ValueKind::Struct, &realRange, NetMathType::Vec3),
                                 shape(ValueKind::Struct, nullptr, NetMathType::Transform),
                                 shape(ValueKind::Struct, &split, NetMathType::Vec3)};
    for (const NetValueShape& entry : bad) {
        CHECK(FailureOf(entry) == ErrorCode::InvalidArgument);
    }

    // 실수 하나는 기본도 그대로 보내므로 Full을 적어도 된다.
    const NetValueShape exact = shape(ValueKind::Float32, &full);
    CHECK(Make(Span<const NetValueShape>(&exact, 1))->FieldNode(0).observed.kind ==
          NetEncodingKind::Full);
}

TEST(NetSchema_RejectsBadStructsAndContainers) {
    const NetValueShape noAddress{.id = {5, 0}, .name = "lost", .kind = ValueKind::Bool};
    NetValueShape owner{.id = {1, 0},
                        .name = "bad",
                        .kind = ValueKind::Struct,
                        .children = Span<const NetValueShape>(&noAddress, 1)};
    CHECK(FailureOf(owner) == ErrorCode::InvalidArgument);

    const FieldNetMeta condition{.condition = NetFieldCondition::OwnerOnly};
    NetValueShape conditional = PairMembers[0];
    conditional.net = &condition;
    owner.children = Span<const NetValueShape>(&conditional, 1);
    CHECK(FailureOf(owner) == ErrorCode::InvalidArgument);

    const NetValueShape number{.kind = ValueKind::Int32};
    NetValueShape list{.id = {1, 0},
                       .name = "bad",
                       .kind = ValueKind::Array,
                       .container = rocks::detail::ContainerOpsOf<Array<int32>>(),
                       .children = Span<const NetValueShape>(&number, 1)};
    const NetValueShape inner = list;
    list.children = Span<const NetValueShape>(&inner, 1);
    CHECK(FailureOf(list) == ErrorCode::Unsupported);

    const NetValueShape real{.kind = ValueKind::Float32};
    const NetValueShape set{.id = {1, 0},
                            .name = "bad",
                            .kind = ValueKind::Set,
                            .container = rocks::detail::ContainerOpsOf<Array<int32>>(),
                            .children = Span<const NetValueShape>(&real, 1)};
    CHECK(FailureOf(set) == ErrorCode::Unsupported);

    // 상대가 모르는 에셋은 ID를 함께 싣는다. 처음 보낼 때 신뢰 메시지에 들어가지 않을 수를 막는다.
    const NetValueShape type{.kind = ValueKind::ClassReference};
    NetValueShape types{.id = {1, 0},
                        .name = "bad",
                        .kind = ValueKind::Set,
                        .container = rocks::detail::ContainerOpsOf<NetSet<Guid>>(),
                        .children = Span<const NetValueShape>(&type, 1)};
    const FieldNetMeta many{.maxCount = 14'000};
    types.net = &many;
    CHECK(FailureOf(types) == ErrorCode::CapacityExceeded);
    // 에셋은 번호와 128 bit ID, 하위 객체 경로를 함께 싣는다.
    const NetValueShape soft{.id = {1, 0}, .name = "soft", .kind = ValueKind::SoftObjectReference};
    CHECK(Make(Span<const NetValueShape>(&soft, 1))->FieldNode(0).maxBits >
          NetMaxIdReferenceBits + uint64{NetDefaultStringBytes} * NetBitsPerByte);
    const FieldNetMeta fewer{.maxCount = 6'000};
    types.net = &fewer;
    CHECK(Make(Span<const NetValueShape>(&types, 1)));

    // 강한 참조는 Registry를 거쳐 쓰는 함수가 있어야 한다.
    const NetValueShape strong{.id = {1, 0}, .name = "bad", .kind = ValueKind::ObjectReference};
    CHECK(FailureOf(strong) == ErrorCode::Unsupported);
    const NetValueShape inside{.id = {2, 0},
                               .name = "inside",
                               .kind = ValueKind::ObjectReference,
                               .address = [](void* value) noexcept { return value; }};
    const NetValueShape holder{.id = {1, 0},
                               .name = "bad",
                               .kind = ValueKind::Struct,
                               .children = Span<const NetValueShape>(&inside, 1)};
    CHECK(FailureOf(holder) == ErrorCode::Unsupported);
    const NetValueShape member{.kind = ValueKind::ObjectReference};
    NetValueShape strongList{.id = {1, 0},
                             .name = "bad",
                             .kind = ValueKind::StaticArray,
                             .container = rocks::detail::ContainerOpsOf<int32[2]>(),
                             .elementCount = 2,
                             .children = Span<const NetValueShape>(&member, 1)};
    CHECK(FailureOf(strongList) == ErrorCode::Unsupported);
    // 제자리에 쓰지만 원소가 참조가 아닌 표다.
    strongList.container = rocks::detail::ContainerOpsOf<StrongHolder[2]>();
    CHECK(FailureOf(strongList) == ErrorCode::Unsupported);
    strongList.container = rocks::detail::ContainerOpsOf<ObjectRef<Object>[2]>();
    CHECK(Make(Span<const NetValueShape>(&strongList, 1)));

    // 문자열 64개는 2 KiB를 넘을 수 있다.
    const NetValueShape text{.kind = ValueKind::Utf8String};
    list.children = Span<const NetValueShape>(&text, 1);
    CHECK(FailureOf(list) == ErrorCode::CapacityExceeded);
    // 문자열마다 상한을 주면 된다. 원소마다 길이 5 bit와 24 byte, 개수 7 bit다.
    const FieldNetMeta shortText{.maxElementBytes = 24};
    list.net = &shortText;
    const auto bounded = Make(Span<const NetValueShape>(&list, 1));
    CHECK(bounded->FieldNode(0).maxBits == 7 + 64 * (5 + 24 * 8));

    // 문자열이 없는 컨테이너와 컨테이너가 아닌 문자열에는 쓸 수 없다.
    list.children = Span<const NetValueShape>(&number, 1);
    CHECK(FailureOf(list) == ErrorCode::InvalidArgument);
    NetValueShape single = text;
    single.id = {1, 0};
    single.name = "bad";
    single.net = &shortText;
    CHECK(FailureOf(single) == ErrorCode::InvalidArgument);

    // 스스로를 가리키는 모양에서 멈춘다.
    NetValueShape loop{.id = {1, 0},
                       .name = "bad",
                       .kind = ValueKind::Struct,
                       .address = &MemberAddress<&Pair::first>};
    loop.children = Span<const NetValueShape>(&loop, 1);
    CHECK(FailureOf(loop) == ErrorCode::CapacityExceeded);

    const NetValueShape twice[] = {{.id = {1, 1}, .name = "a", .kind = ValueKind::Bool},
                                   {.id = {1, 1}, .name = "b", .kind = ValueKind::Bool}};
    CHECK(NetSchema::TryMake({.fields = twice}).Error() == ErrorCode::InvalidArgument);
}

TEST(NetSchema_Limits) {
    SystemAllocator system;
    Array<NetValueShape> shapes(system);
    CHECK(shapes.TryResize(NetMaxSchemaFields + 1));
    for (usize index = 0; index < shapes.Size(); ++index) {
        shapes[index].id = Guid{7, index};
        shapes[index].kind = ValueKind::Bool;
    }

    CHECK(NetSchema::TryMake({.fields = shapes.View()}).Error() == ErrorCode::CapacityExceeded);
    const auto largest = Make(shapes.View().Slice(0, NetMaxSchemaFields));
    CHECK(largest->OwnerFields().Test(NetMaxSchemaFields - 1));

    const char* const names[] = {"A", "B", "C", "D", "E", "F", "G", "H", "I"};
    FieldNetMeta metas[NetMaxSchemaGroups + 1];
    for (usize index = 0; index < NetMaxSchemaGroups + 1; ++index) {
        metas[index].group = Group(names[index]);
        shapes[index].net = &metas[index];
    }

    CHECK(NetSchema::TryMake({.fields = shapes.View().Slice(0, NetMaxSchemaGroups + 1)}).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(Make(shapes.View().Slice(0, NetMaxSchemaGroups))->Groups().Size() == NetMaxSchemaGroups);

    // 필드 하나씩은 되지만 합이 64 KiB를 넘는다.
    const NetValueShape byte{.kind = ValueKind::UInt8};
    Array<NetValueShape> blocks(system);
    CHECK(blocks.TryResize(33));
    for (usize index = 0; index < blocks.Size(); ++index) {
        blocks[index] = {.id = {8, index},
                         .kind = ValueKind::StaticArray,
                         .container = rocks::detail::ContainerOpsOf<uint8[2048]>(),
                         .elementCount = 2048,
                         .children = Span<const NetValueShape>(&byte, 1)};
    }

    CHECK(Make(blocks.View().Slice(0, 32))->StateSize() == NetMaxStateBytes);
    CHECK(NetSchema::TryMake({.fields = blocks.View()}).Error() == ErrorCode::CapacityExceeded);
}

ContentHash HashOf(const NetValueShape& shape) noexcept {
    return Make(Span<const NetValueShape>(&shape, 1))->Hash();
}

TEST(NetSchema_HashChangesOnlyWithTheWire) {
    const NetValueShape base{.id = {1, 1}, .name = "value", .kind = ValueKind::Int32};
    const ContentHash hash = HashOf(base);
    CHECK(HashOf(base) == hash);
    NetValueShape renamed = base;
    renamed.name = "other";
    CHECK(HashOf(renamed) == hash);

    // 받는 쪽이 언제 쓰는지만 바꾼다. 양쪽이 달라도 읽을 수 있다.
    const FieldNetMeta shown{.atViewTime = true};
    NetValueShape waiting = base;
    waiting.net = &shown;
    CHECK(HashOf(waiting) == hash);

    const FieldNetMeta metas[] = {
        {.condition = NetFieldCondition::OwnerOnly},
        {.predicted = true},
        {.group = Group("Team")},
        {.group = Group("Party")},
        {.hasRange = true, .integerSpan = 10},
        {.hasRange = true, .integerSpan = 11},
        {.hasRange = true, .integerMinimum = 1, .integerSpan = 10},
    };
    ContentHash seen[16] = {hash};
    usize count = 1;
    const auto addUnique = [&](const ContentHash& next) noexcept {
        for (usize index = 0; index < count; ++index) {
            CHECK(!(seen[index] == next));
        }

        seen[count++] = next;
    };
    for (const FieldNetMeta& meta : metas) {
        NetValueShape shape = base;
        shape.net = &meta;
        addUnique(HashOf(shape));
    }

    NetValueShape other = base;
    other.id = {1, 2};
    addUnique(HashOf(other));
    other = base;
    other.kind = ValueKind::UInt32;
    addUnique(HashOf(other));
    other = base;
    other.type = {9, 9};
    addUnique(HashOf(other));
    addUnique(Make(Span<const NetValueShape>(&base, 1), Guid{1, 2})->Hash());

    const NetValueShape pair[] = {base, {.id = {1, 2}, .name = "b", .kind = ValueKind::Int32}};
    const NetValueShape reversed[] = {pair[1], pair[0]};
    CHECK(!(Make(pair)->Hash() == Make(reversed)->Hash()));
}

// 두 빌드의 필드를 하나씩 견준다. 앞에 필드가 끼어들어도 뒤의 것은 같아야 한다.
TEST(NetSchema_FieldHashIgnoresThePlaceAndTheName) {
    const NetValueShape first{.id = {1, 1}, .name = "first", .kind = ValueKind::Int32};
    const NetValueShape second{.id = {1, 2}, .name = "second", .kind = ValueKind::Int32};
    const NetValueShape both[] = {first, second};
    const auto pair = Make(both);
    const auto alone = Make(Span<const NetValueShape>(&second, 1));
    CHECK(pair->FieldHash(1) == alone->FieldHash(0));
    CHECK(pair->FieldHash(0) != pair->FieldHash(1));
    NetValueShape renamed = second;
    renamed.name = "other";
    CHECK(Make(Span<const NetValueShape>(&renamed, 1))->FieldHash(0) == alone->FieldHash(0));
    // 소유한 타입의 ID도 들지 않는다. 물려받은 필드가 클래스마다 같다.
    CHECK(Make(Span<const NetValueShape>(&second, 1), Guid{7, 7})->FieldHash(0) ==
          alone->FieldHash(0));

    const FieldNetMeta owner{.condition = NetFieldCondition::OwnerOnly};
    const FieldNetMeta range{.hasRange = true, .integerSpan = 10};
    NetValueShape changed[] = {second, second, second};
    changed[0].net = &owner;
    changed[1].net = &range;
    changed[2].kind = ValueKind::UInt32;
    for (const NetValueShape& shape : changed) {
        CHECK(Make(Span<const NetValueShape>(&shape, 1))->FieldHash(0) != alone->FieldHash(0));
    }

    // 나뉜 필드는 원본의 자리가 달라도 같다.
    const FieldNetMeta split{.split = true};
    const NetValueShape parts{.id = {1, 3},
                              .name = "pair",
                              .kind = ValueKind::Struct,
                              .net = &split,
                              .children = PairMembers};
    const NetValueShape later[] = {first, parts};
    const auto moved = Make(later);
    const auto kept = Make(Span<const NetValueShape>(&parts, 1));
    REQUIRE(moved->Fields().Size() == 3 && kept->Fields().Size() == 2);
    CHECK(moved->FieldHash(1) == kept->FieldHash(0) && moved->FieldHash(2) == kept->FieldHash(1));
    CHECK(kept->FieldHash(0) != kept->FieldHash(1));
}

// 최상위 필드의 방식과 상한은 하나만 달라도 배치가 다르다.
TEST(NetSchema_HashCoversEncodingsAndLimits) {
    const FieldNetMeta metas[] = {{},
                                  {.precision = 1.0},
                                  {.precision = 0.5},
                                  {.hasRange = true, .realMaximum = 10.0, .precision = 1.0},
                                  {.hasRange = true, .realMaximum = 11.0, .precision = 1.0},
                                  {.hasRange = true, .realMaximum = 10.0, .precision = 0.5}};
    const FieldNetMeta rotations[] = {
        {}, {.componentBits = 12}, {.componentBits = 13}, {.quantize = NetQuantizeMode::Full}};
    const FieldNetMeta sizes[] = {{}, {.maxCount = 10}, {.maxCount = 11}};
    const NetValueShape element{.kind = ValueKind::Int32};
    const Span<const NetValueShape> elements(&element, 1);
    Array<ContentHash> seen(NetAllocator());
    const auto addUnique = [&](const NetValueShape& shape) noexcept {
        const ContentHash hash = HashOf(shape);
        for (const ContentHash& other : seen) {
            CHECK(!(other == hash));
        }

        CHECK(seen.TryPushBack(hash));
    };
    for (const FieldNetMeta& meta : metas) {
        addUnique({.id = {1, 1}, .name = "value", .kind = ValueKind::Float64, .net = &meta});
    }

    for (const FieldNetMeta& meta : rotations) {
        addUnique({.id = {1, 1},
                   .name = "value",
                   .kind = ValueKind::Struct,
                   .math = NetMathType::Quat,
                   .net = &meta});
    }

    for (const FieldNetMeta& meta : sizes) {
        addUnique({.id = {1, 1}, .name = "value", .kind = ValueKind::Utf8String, .net = &meta});
        addUnique({.id = {1, 1},
                   .name = "value",
                   .kind = ValueKind::Array,
                   .net = &meta,
                   .container = rocks::detail::ContainerOpsOf<Array<int32>>(),
                   .children = elements});
    }

    addUnique({.id = {1, 1},
               .name = "value",
               .kind = ValueKind::Set,
               .container = rocks::detail::ContainerOpsOf<OrderedSet<int32>>(),
               .children = elements});
    addUnique({.id = {1, 1},
               .name = "value",
               .kind = ValueKind::StaticArray,
               .container = rocks::detail::ContainerOpsOf<int32[2]>(),
               .elementCount = 2,
               .children = elements});
    addUnique({.id = {1, 1},
               .name = "value",
               .kind = ValueKind::StaticArray,
               .container = rocks::detail::ContainerOpsOf<int32[3]>(),
               .elementCount = 3,
               .children = elements});
}

TEST(NetSchema_HashCoversNestedValues) {
    NetValueShape members[] = {PairMembers[0], PairMembers[1]};
    const NetValueShape owner{
        .id = {1, 1}, .name = "pair", .kind = ValueKind::Struct, .children = members};
    const ContentHash whole = HashOf(owner);
    const FieldNetMeta precision{.precision = 0.5};
    const FieldNetMeta finer{.precision = 0.25};
    members[1].net = &precision;
    const ContentHash coarse = HashOf(owner);
    members[1].net = &finer;
    CHECK(!(whole == coarse) && !(coarse == HashOf(owner)));

    // 나누면 멤버마다 변경 bit가 생기므로 배치가 다르다.
    members[1].net = nullptr;
    const FieldNetMeta split{.split = true};
    NetValueShape divided = owner;
    divided.net = &split;
    CHECK(!(HashOf(divided) == whole));

    constexpr EnumeratorSchema three[] = {Enumerator(0), Enumerator(1), Enumerator(3)};
    constexpr EnumeratorSchema all[] = {Enumerator(0), Enumerator(1), Enumerator(2), Enumerator(3)};
    const EnumSchema before{
        .id = {40, 1}, .name = "Stance", .underlying = ValueKind::UInt8, .values = three};
    const EnumSchema after{
        .id = {40, 1}, .name = "Stance", .underlying = ValueKind::UInt8, .values = all};
    NetValueShape stance{
        .id = {1, 1}, .name = "stance", .kind = ValueKind::Enum, .enumeration = &before};
    const ContentHash old = HashOf(stance);
    stance.enumeration = &after;
    CHECK(!(HashOf(stance) == old));
}

} // namespace net_schema_tests_file
} // namespace rocks::net::test

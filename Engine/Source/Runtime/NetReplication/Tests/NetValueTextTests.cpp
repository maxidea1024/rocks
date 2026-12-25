#include "NetValueTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Text.h>
#include <Object/NetContainers.h>
#include <Object/SoftObjectRef.h>
#include <TestSupport/NFailAllocator.h>

// 상태의 값을 글로 쓰는 규칙의 시험이다(Docs/Design/GameNetworking 6.41절).
namespace rocks::net::test {
namespace net_value_text_tests_file {

template <usize N>
constexpr Span<const char> Letters(const char (&text)[N]) noexcept {
    return Span<const char>(text, N - 1);
}

// 상태 하나의 글이다.
struct Described {
    Described(FieldRig& rig, Span<const uint8> state, const NetValueTextOptions& options = {},
              NetAudience audience = NetAudience::Observer) noexcept {
        REQUIRE(rig.schema);
        CHECK(rig.schema->DescribeValue(0, state, audience, &rig.references, options, text));
    }

    bool Is(StringView expected) const noexcept {
        return text.View() == expected;
    }

    SystemAllocator system;
    StringBuilder<512> text{system};
};

// 값을 보낸 뒤 두 쪽의 글이 모두 expected인지다.
bool BothSay(FieldRig& rig, const void* value, void* received, StringView expected,
             NetAudience audience = NetAudience::Observer) noexcept {
    if (!rig.schema) {
        return false; // 만들지 못하는 shape이다
    }

    rig.slackBits = 1024;
    CHECK(rig.Send(value, received, audience));
    const Described server(rig, rig.Server(), {}, audience);
    const Described client(rig, rig.Client(), {}, audience);
    return server.Is(expected) && client.Is(expected);
}

template <class T>
bool Says(const NetValueShape& shape, T value, StringView expected) noexcept {
    FieldRig rig(shape);
    T received{};
    return BothSay(rig, &value, &received, expected);
}

TEST(NetValueText_Numbers) {
    CHECK(Says<bool>({.id = {1, 0}, .name = "a", .kind = ValueKind::Bool}, true, "true"));
    CHECK(Says<bool>({.id = {1, 0}, .name = "a", .kind = ValueKind::Bool}, false, "false"));
    CHECK(Says<int8>({.id = {1, 0}, .name = "a", .kind = ValueKind::Int8}, -128, "-128"));
    CHECK(Says<uint8>({.id = {1, 0}, .name = "a", .kind = ValueKind::UInt8}, 255, "255"));
    CHECK(Says<int64>({.id = {1, 0}, .name = "a", .kind = ValueKind::Int64},
                      NumericLimits<int64>::Min(), "-9223372036854775808"));
    CHECK(Says<uint64>({.id = {1, 0}, .name = "a", .kind = ValueKind::UInt64},
                       NumericLimits<uint64>::Max(), "18446744073709551615"));
    CHECK(Says<float>({.id = {1, 0}, .name = "a", .kind = ValueKind::Float32}, 0.1F, "0.1"));
    CHECK(Says<double>({.id = {1, 0}, .name = "a", .kind = ValueKind::Float64}, 1.0 / 3.0,
                       "0.3333333333333333"));
    // 범위의 거리로 담아도 원래 값으로 쓴다.
    const FieldNetMeta below{
        .hasRange = true, .integerMinimum = static_cast<uint64>(int64{-10}), .integerSpan = 110};
    CHECK(Says<int32>({.id = {1, 0}, .name = "a", .kind = ValueKind::Int32, .net = &below}, -3,
                      "-3"));
    // 줄여 보내는 값은 상대가 갖는 값으로 쓴다.
    const FieldNetMeta half{.precision = 0.5};
    CHECK(Says<float>({.id = {1, 0}, .name = "a", .kind = ValueKind::Float32, .net = &half}, 1.6F,
                      "1.5"));
}

TEST(NetValueText_VectorsAndRotations) {
    CHECK(Says<Vec3d>(
        {.id = {1, 0}, .name = "a", .kind = ValueKind::Struct, .math = NetMathType::Vec3d},
        Vec3d(1.0, -2.5, 0.0), "(1, -2.5, 0)"));
    CHECK(Says<Vec3>(
        {.id = {1, 0}, .name = "a", .kind = ValueKind::Struct, .math = NetMathType::Vec3},
        Vec3(0.1F, 0.0F, 3.0F), "(0.1, 0, 3)"));
    const FieldNetMeta full{.quantize = NetQuantizeMode::Full};
    CHECK(Says<Quaternion<double>>({.id = {1, 0},
                                    .name = "a",
                                    .kind = ValueKind::Struct,
                                    .math = NetMathType::Quatd,
                                    .net = &full},
                                   Quaternion<double>::Identity(), "(0, 0, 0, 1)"));
}

TEST(NetValueText_EnumeratorsHaveNames) {
    // 이름은 길이로 센다. 글 그대로 넣으면 끝의 0까지 이름이다.
    constexpr EnumeratorSchema values[] = {{.name = Letters("Idle"), .value = -2},
                                           {.name = Letters("Running"), .value = 5}};
    const EnumSchema stance{
        .id = {40, 1}, .name = "Stance", .underlying = ValueKind::Int8, .values = values};
    const NetValueShape shape{
        .id = {1, 0}, .name = "a", .kind = ValueKind::Enum, .enumeration = &stance};
    CHECK(Says<int8>(shape, -2, "Idle"));
    CHECK(Says<int8>(shape, 5, "Running"));

    constexpr EnumeratorSchema bits[] = {{.name = Letters("Fire"), .value = 1},
                                         {.name = Letters("Ice"), .value = 4}};
    const EnumSchema flags{.id = {40, 2},
                           .name = "Flags",
                           .underlying = ValueKind::UInt32,
                           .flags = static_cast<uint32>(EnumFlags::Flags),
                           .values = bits};
    const NetValueShape mixed{
        .id = {1, 0}, .name = "a", .kind = ValueKind::Enum, .enumeration = &flags};
    CHECK(Says<uint32>(mixed, 4, "Ice"));
    CHECK(Says<uint32>(mixed, 5, "5"));
    CHECK(Says<uint32>(mixed, 0, "0"));
}

TEST(NetValueText_References) {
    CHECK(Says<AssetId>({.id = {1, 0}, .name = "a", .kind = ValueKind::AssetId},
                        AssetId{{7, 0xabcd}}, "0000000000000007000000000000abcd"));
    CHECK(
        Says<AssetId>({.id = {1, 0}, .name = "a", .kind = ValueKind::AssetId}, AssetId{}, "null"));
    CHECK(Says<TypeId>({.id = {1, 0}, .name = "a", .kind = ValueKind::ClassReference},
                       TypeId{0x10, 2}, "00000000000000100000000000000002"));
    const NetValueShape target{.id = {1, 0}, .name = "a", .kind = ValueKind::WeakObjectReference};
    // PlainReferences는 slot + 1을 번호로, generation을 부분으로 쓴다.
    CHECK(Says(target, WeakObjectRef<Object>(ObjectHandle{3, 11, 4}), "#12.0/4"));
    CHECK(Says(target, WeakObjectRef<Object>(), "null"));

    SystemAllocator system;
    FieldRig softs({.id = {1, 0}, .name = "icon", .kind = ValueKind::SoftObjectReference});
    SoftObjectRef<> icon(system);
    SoftObjectRef<> received(system);
    CHECK(BothSay(softs, &icon, &received, "null"));
    REQUIRE(icon.TryAssign(AssetId{{0, 1}}, "Icons/Rock"));
    CHECK(BothSay(softs, &icon, &received, "00000000000000000000000000000001 \"Icons/Rock\""));

    NamePool names(system);
    REQUIRE(names.Initialize());
    {
        FieldRig rig({.id = {1, 0}, .name = "a", .kind = ValueKind::Name});
        PlainReferences references(&names);
        const auto say = [&](Name name, StringView expected) noexcept {
            const NetValueContext context{.references = &references};
            CHECK(rig.schema->Quantize(0, &name, rig.Server(), context));
            StringBuilder<> text(system);
            CHECK(rig.schema->DescribeValue(0, rig.Server(), NetAudience::Observer, &references, {},
                                            text));
            return text.View() == expected;
        };
        auto plain = names.TryIntern("Grip");
        auto none = names.TryIntern("It's \n");
        REQUIRE((plain && none));
        CHECK(say(plain.Value(), "'Grip'"));
        CHECK(say(none.Value(), "'It\\'s \\n'"));
        CHECK(say(Name{}, "None"));
    }

    CHECK(names.Shutdown());
}

// 상대가 보낸 글이 줄을 바꾸거나 글의 방향을 뒤집지 못한다.
TEST(NetValueText_StringsAreEscaped) {
    SystemAllocator system;
    FieldRig rig({.id = {1, 0}, .name = "label", .kind = ValueKind::Utf8String});
    String value(system);
    String received(system);
    CHECK(BothSay(rig, &value, &received, "\"\""));
    REQUIRE(value.TryAssign("Rocks 바위"));
    CHECK(BothSay(rig, &value, &received, "\"Rocks 바위\""));
    REQUIRE(value.TryAssign("a\"b\\c\nd\re\tf"));
    CHECK(BothSay(rig, &value, &received, "\"a\\\"b\\\\c\\nd\\re\\tf\""));
    REQUIRE(value.TryAssign("\x01\x1b[31m\x7f\xc2\x9b\xe2\x80\xa8\xe2\x80\xae\xef\xbb\xbf"));
    CHECK(BothSay(rig, &value, &received,
                  "\"\\u{1}\\u{1b}[31m\\u{7f}\\u{9b}\\u{2028}\\u{202e}\\u{feff}\""));
    // 보이지 않는 글자는 드러낸다. 글과 이모지를 잇는 U+200C, U+200D는 그대로 둔다.
    REQUIRE(
        value.TryAssign("\xd8\x9c\xe1\xa0\x8e\xe2\x80\x8b\xe2\x81\xa0\xe2\x81\xa7\xe2\x81\xaf"));
    CHECK(BothSay(rig, &value, &received,
                  "\"\\u{61c}\\u{180e}\\u{200b}\\u{2060}\\u{2067}\\u{206f}\""));
    REQUIRE(value.TryAssign("a\xe2\x80\x8c"
                            "b\xe2\x80\x8d"
                            "c\xe2\x81\xb0"));
    CHECK(BothSay(rig, &value, &received,
                  "\"a\xe2\x80\x8c"
                  "b\xe2\x80\x8d"
                  "c\xe2\x81\xb0\""));
}

TEST(NetValueText_TextsShowTheirHistoryHash) {
    FieldRig rig({.id = {1, 0}, .name = "title", .kind = ValueKind::Text});
    const Text values[] = {Text(), Text::FromValue("Hello"), Text::FromValue("Hallo")};
    Text received;
    CHECK(BothSay(rig, &values[0], &received, "text(empty)"));
    REQUIRE(rig.Send(&values[1], &received));
    const Described hello(rig, rig.Server());
    CHECK(Described(rig, rig.Client()).Is(hello.text.View()));
    CHECK((hello.text.View().StartsWith("text(") && hello.text.View().EndsWith(")")));
    REQUIRE(rig.Send(&values[2], &received));
    // 길이가 같아도 내용이 다르면 다른 글이다.
    const Described hallo(rig, rig.Server());
    CHECK((!hallo.Is(hello.text.View()) &&
           hallo.text.View().ByteCount() == hello.text.View().ByteCount()));
}

namespace {

struct Item {
    int32 count = 0;
    float weight = 0.0F;
};

const NetValueShape ItemMembers[] = {{.id = {10, 1},
                                      .name = "count",
                                      .kind = ValueKind::Int32,
                                      .address = &MemberAddress<&Item::count>},
                                     {.id = {10, 3},
                                      .name = "weight",
                                      .kind = ValueKind::Float32,
                                      .address = &MemberAddress<&Item::weight>}};
const NetValueShape ItemShape{.id = {1, 0},
                              .name = "item",
                              .kind = ValueKind::Struct,
                              .type = {20, 1},
                              .children = ItemMembers};
const NetValueShape IntPart{.kind = ValueKind::Int32};
const NetValueShape StringPart{.kind = ValueKind::Utf8String};
const NetValueShape StringAndInt[] = {StringPart, IntPart};

template <class T>
NetValueShape ContainerShape(ValueKind kind, Span<const NetValueShape> children,
                             const FieldNetMeta* net = nullptr) noexcept {
    return {.id = {2, 0},
            .name = "items",
            .kind = kind,
            .net = net,
            .container = rocks::detail::ContainerOpsOf<T>(),
            .children = children};
}

Span<const NetValueShape> One(const NetValueShape& shape) noexcept {
    return Span<const NetValueShape>(&shape, 1);
}

} // namespace

TEST(NetValueText_StructsAndContainers) {
    SystemAllocator system;
    CHECK(Says(ItemShape, Item{3, 0.5F}, "{count: 3, weight: 0.5}"));

    FieldRig list(ContainerShape<Array<Item>>(ValueKind::Array, One(ItemShape)));
    Array<Item> items(system);
    Array<Item> receivedItems(system);
    CHECK(BothSay(list, &items, &receivedItems, "[]"));
    REQUIRE((items.TryPushBack(Item{1, 2.0F}) && items.TryPushBack(Item{-1, 0.0F})));
    CHECK(BothSay(list, &items, &receivedItems, "[{count: 1, weight: 2}, {count: -1, weight: 0}]"));

    FieldRig optional(ContainerShape<Optional<int32>>(ValueKind::Optional, One(IntPart)));
    Optional<int32> value;
    Optional<int32> receivedValue;
    CHECK(BothSay(optional, &value, &receivedValue, "none"));
    value = 4;
    CHECK(BothSay(optional, &value, &receivedValue, "some 4"));

    // 원소 단위 컨테이너는 넣은 순서가 아니라 키의 순서다. 지운 키는 보이지 않는다.
    const FieldNetMeta shortKeys{.maxElementBytes = 16};
    FieldRig map(ContainerShape<NetMap<String, int32>>(ValueKind::Map, StringAndInt, &shortKeys));
    REQUIRE(map.schema);
    NetMap<String, int32> scores(system);
    NetMap<String, int32> receivedScores(system);
    for (const StringView name : {StringView("red"), StringView("blue"), StringView("gone")}) {
        String key(system);
        REQUIRE(key.TryAssign(name));
        REQUIRE(scores.InsertOrAssign(Move(key), static_cast<int32>(name.ByteCount())));
    }

    map.context.revision = 5;
    REQUIRE(map.schema->Quantize(0, &scores, map.Server(), map.context));
    String gone(system);
    REQUIRE(gone.TryAssign("gone"));
    REQUIRE(scores.Erase(gone));
    map.context.revision = 6;
    CHECK(BothSay(map, &scores, &receivedScores, "{\"blue\": 4, \"red\": 3}"));

    FieldRig set(ContainerShape<NetSet<int32>>(ValueKind::Set, One(IntPart)));
    NetSet<int32> marks(system);
    NetSet<int32> receivedMarks(system);
    REQUIRE((marks.Add(7) && marks.Add(-1)));
    CHECK(BothSay(set, &marks, &receivedMarks, "[-1, 7]"));
}

// 예측하는 값은 두 쪽의 저장 정밀도가 달라도 같은 글이다.
TEST(NetValueText_PredictedValuesMatchOnBothSides) {
    const FieldNetMeta coarse{.predicted = true, .precision = 1.0};
    const FieldNetMeta fixed{.predicted = true,
                             .hasRange = true,
                             .realMinimum = -20.0,
                             .realMaximum = 20.0,
                             .precision = 0.25};
    const FieldNetMeta plain{.predicted = true};
    const FieldNetMeta turned{.predicted = true, .componentBits = 9};
    const NetValueShape shapes[] = {
        {.id = {1, 0},
         .name = "a",
         .kind = ValueKind::Struct,
         .math = NetMathType::Vec3d,
         .net = &coarse},
        {.id = {1, 0},
         .name = "a",
         .kind = ValueKind::Struct,
         .math = NetMathType::Vec3d,
         .net = &plain},
        {.id = {1, 0},
         .name = "a",
         .kind = ValueKind::Struct,
         .math = NetMathType::Quatd,
         .net = &turned},
        {.id = {1, 0},
         .name = "a",
         .kind = ValueKind::Struct,
         .math = NetMathType::Rotatord,
         .net = &plain},
        {.id = {1, 0}, .name = "a", .kind = ValueKind::Float64, .net = &fixed},
    };
    RandomStream random(0x7e87);
    for (const NetValueShape& shape : shapes) {
        FieldRig rig(shape);
        REQUIRE(rig.schema);
        uint32 finer = 0;
        for (uint32 round = 0; round < 500; ++round) {
            double value[4] = {};
            for (double& component : value) {
                component = random.NextDouble01() * 40.0 - 20.0;
            }

            if (shape.math == NetMathType::Quatd) {
                const auto unit =
                    Quaternion<double>(value[0], value[1], value[2], value[3]).TryNormalize();
                if (!unit) {
                    continue;
                }

                value[0] = unit.Value().x;
                value[1] = unit.Value().y;
                value[2] = unit.Value().z;
                value[3] = unit.Value().w;
            }

            double received[4] = {};
            for (const NetAudience audience : {NetAudience::Controller, NetAudience::Observer}) {
                REQUIRE(rig.Send(value, received, audience));
                const Described server(rig, rig.Server(), {}, audience);
                const Described client(rig, rig.Client(), {}, audience);
                REQUIRE(client.Is(server.text.View()));
            }

            const Described exact(rig, rig.Server(), {}, NetAudience::Controller);
            const Described seen(rig, rig.Server(), {}, NetAudience::Observer);
            finer += !seen.Is(exact.text.View());
        }

        CHECK(finer > 400 || shape.net == &plain);
    }
}

// 긴 값은 글자의 중간이 아닌 곳에서 자르고 전체의 크기를 적는다.
TEST(NetValueText_LongValuesAreCut) {
    SystemAllocator system;
    FieldRig rig({.id = {1, 0}, .name = "label", .kind = ValueKind::Utf8String});
    String value(system);
    REQUIRE(value.TryAssign("ab바\nz"));
    REQUIRE(rig.schema->Quantize(0, &value, rig.Server(), rig.context));
    const StringView cuts[] = {"...",          "\"...",         "\"a...",      "\"ab...",
                               "\"ab...",      "\"ab...",       "\"ab바...",   "\"ab바...",
                               "\"ab바\\n...", "\"ab바\\nz...", "\"ab바\\nz\""};
    for (usize limit = 0; limit < 11; ++limit) {
        const Described cut(rig, rig.Server(), {.maxBytes = limit});
        StringBuilder<> expected(system);
        expected.Append(cuts[limit]);
        if (limit < 10) {
            expected.Append(" (7 bytes)");
        }

        CHECK(cut.Is(expected.View()));
    }

    const FieldNetMeta many{.maxCount = 400}; // 컨테이너 하나는 16384 bit까지다
    FieldRig list(ContainerShape<Array<int32>>(ValueKind::Array, One(IntPart), &many));
    REQUIRE(list.schema);
    Array<int32> items(system);
    REQUIRE(items.TryResize(300));
    REQUIRE(list.schema->Quantize(0, &items, list.Server(), list.context));
    CHECK(Described(list, list.Server(), {.maxBytes = 8}).Is("[0, 0, 0... (300 entries)"));
    CHECK(Described(list, list.Server(), {.maxBytes = 900}).text.View().EndsWith("0]"));

    // 자른 뒤에만 다른 두 값도 해시로 다르다. 자르지 않으면 해시가 없다.
    const Described before(list, list.Server(), {.maxBytes = 8, .hashWhole = true});
    items[299] = 1;
    REQUIRE(list.schema->Quantize(0, &items, list.Server(), list.context));
    const Described after(list, list.Server(), {.maxBytes = 8, .hashWhole = true});
    CHECK((before.text.View().StartsWith("[0, 0, 0... (300 entries) ") &&
           after.text.View().StartsWith("[0, 0, 0... (300 entries) ")));
    CHECK(!before.Is(after.text.View()));
    CHECK(Described(list, list.Server(), {.maxBytes = 900, .hashWhole = true})
              .text.View()
              .EndsWith("1]"));
}

TEST(NetValueText_FailedAllocationsAreReported) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    FieldRig rig({.id = {1, 0}, .name = "label", .kind = ValueKind::Utf8String});
    String value(system);
    REQUIRE(value.TryAssign("a string longer than the buffer"));
    REQUIRE(rig.schema->Quantize(0, &value, rig.Server(), rig.context));
    StringBuilder<8> text(failing);
    failing.FailOnAttempt(1);
    CHECK(rig.schema->DescribeValue(0, rig.Server(), NetAudience::Observer, nullptr, {}, text)
              .Error() == ErrorCode::OutOfMemory);
}

} // namespace net_value_text_tests_file
} // namespace rocks::net::test

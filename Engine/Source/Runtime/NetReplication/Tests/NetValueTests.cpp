#include "NetValueTestSupport.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <NetReplication/NetReplicationStats.h>
#include <Object/SoftObjectRef.h>
#include <Platform/FloatingPointEnvironment.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>

namespace rocks::net::test {
namespace net_value_tests_file {

constexpr double Infinity = platform::PlatformMath::Infinity<double>();
constexpr double NotANumber = platform::PlatformMath::QuietNaN<double>();

template <class T>
bool RoundTrips(FieldRig& rig, T value) noexcept {
    T received = static_cast<T>(~value);
    return rig.Send(&value, &received) && received == value;
}

template <class T>
void CheckInteger(ValueKind kind) noexcept {
    FieldRig rig({.id = {1, 0}, .name = "value", .kind = kind});
    CHECK(rig.schema);
    CHECK(rig.schema->StateSize() == NetStateAlignment);
    for (const T value : {NumericLimits<T>::Min(), static_cast<T>(-1), static_cast<T>(0),
                          static_cast<T>(1), static_cast<T>(100), NumericLimits<T>::Max()}) {
        CHECK(RoundTrips(rig, value));
        CHECK(rig.bits >= 8);
    }
}

TEST(NetValue_IntegersRoundTripAtEveryWidth) {
    CheckInteger<int8>(ValueKind::Int8);
    CheckInteger<int16>(ValueKind::Int16);
    CheckInteger<int32>(ValueKind::Int32);
    CheckInteger<int64>(ValueKind::Int64);
    CheckInteger<uint8>(ValueKind::UInt8);
    CheckInteger<uint16>(ValueKind::UInt16);
    CheckInteger<uint32>(ValueKind::UInt32);
    CheckInteger<uint64>(ValueKind::UInt64);
}

TEST(NetValue_SmallIntegersAreShort) {
    FieldRig wide({.id = {1, 0}, .name = "value", .kind = ValueKind::Int64});
    CHECK(RoundTrips<int64>(wide, -3));
    CHECK(wide.bits == 8);
    FieldRig byte({.id = {1, 0}, .name = "value", .kind = ValueKind::UInt8});
    CHECK(RoundTrips<uint8>(byte, 255));
    CHECK(byte.bits == 8);
}

TEST(NetValue_IntegerWiderThanTheTypeIsRejected) {
    FieldRig rig({.id = {1, 0}, .name = "value", .kind = ValueKind::UInt16});
    uint8 wire[16] = {};
    NetBitWriter writer(wire);
    writer.WriteVarUInt(65'536);
    NetBitReader reader(writer.View());
    CHECK(rig.schema->Read(0, reader, rig.Client(), NetAudience::Observer, rig.context).Error() ==
          ErrorCode::CorruptData);
    CHECK(reader.HasFailed());

    FieldRig signedRig({.id = {1, 0}, .name = "value", .kind = ValueKind::Int16});
    uint8 signedWire[16] = {};
    NetBitWriter signedWriter(signedWire);
    signedWriter.WriteVarInt(-32'769);
    NetBitReader signedReader(signedWriter.View());
    CHECK(!signedRig.schema->Read(0, signedReader, signedRig.Client(), NetAudience::Observer,
                                  signedRig.context));
}

TEST(NetValue_RangedIntegerUsesOnlyItsBitsAndClamps) {
    const FieldNetMeta meta{
        .hasRange = true, .integerMinimum = static_cast<uint64>(int64{-10}), .integerSpan = 110};
    FieldRig rig({.id = {1, 0}, .name = "value", .kind = ValueKind::Int32, .net = &meta});
    CHECK(rig.schema);
    for (int32 value = -10; value <= 100; ++value) {
        CHECK(RoundTrips(rig, value));
        CHECK(rig.bits == 7);
    }

    CHECK(rig.schema->ClampedCount(0) == 0);
    int32 received = 0;
    int32 low = -11;
    CHECK(rig.Send(&low, &received) && received == -10);
    int32 high = NumericLimits<int32>::Max();
    CHECK(rig.Send(&high, &received) && received == 100);
    CHECK(rig.schema->ClampedCount(0) == 2);
    CHECK(rig.schema->RejectedCount(0) == 0);

    // 7 bit에는 111부터 127까지도 들어간다.
    const uint8 outside[] = {127};
    NetBitReader reader(outside);
    CHECK(!rig.schema->Read(0, reader, rig.Client(), NetAudience::Observer, rig.context));
}

TEST(NetValue_RangeOfTheWholeTypeIsAllowed) {
    const FieldNetMeta wholeSigned{.hasRange = true,
                                   .integerMinimum = uint64{1} << 63,
                                   .integerSpan = NumericLimits<uint64>::Max()};
    FieldRig rig({.id = {1, 0}, .name = "value", .kind = ValueKind::Int64, .net = &wholeSigned});
    CHECK(rig.schema);
    CHECK(RoundTrips(rig, NumericLimits<int64>::Min()));
    CHECK(RoundTrips(rig, NumericLimits<int64>::Max()));
    CHECK(rig.bits == 64);
}

constexpr EnumeratorSchema Enumerator(int64 value) noexcept {
    return {.name = "Value", .value = value};
}

constexpr EnumeratorSchema StanceValues[] = {Enumerator(-2), Enumerator(0), Enumerator(5)};
constexpr EnumSchema StanceSchema{
    .id = {40, 1}, .name = "Stance", .underlying = ValueKind::Int8, .values = StanceValues};

TEST(NetValue_EnumAcceptsOnlyDeclaredValues) {
    FieldRig rig(
        {.id = {1, 0}, .name = "stance", .kind = ValueKind::Enum, .enumeration = &StanceSchema});
    CHECK(rig.schema);
    for (const int8 value : {int8{-2}, int8{0}, int8{5}}) {
        CHECK(RoundTrips(rig, value));
        CHECK(rig.bits == 2); // 값 셋의 순번이다
    }

    // 선언하지 않은 값은 0으로 바꿔 보낸다.
    int8 unknown = 3;
    int8 received = 9;
    CHECK(rig.Send(&unknown, &received) && received == 0);
    CHECK(rig.schema->ClampedCount(0) == 1);

    const uint8 undeclared[] = {3}; // 마지막 순번은 2다
    NetBitReader reader(undeclared);
    CHECK(!rig.schema->Read(0, reader, rig.Client(), NetAudience::Observer, rig.context));
}

// 폭은 값의 크기가 아니라 수에 달린다. 선언 순서와 겹친 값은 뜻이 없다.
TEST(NetValue_EnumBitsDependOnTheCount) {
    constexpr int64 Lowest = NumericLimits<int64>::Min();
    constexpr int64 Highest = NumericLimits<int64>::Max();
    constexpr EnumeratorSchema far[] = {Enumerator(Highest), Enumerator(Lowest),
                                        Enumerator(Highest)};
    const EnumSchema two{
        .id = {40, 3}, .name = "Far", .underlying = ValueKind::Int64, .values = far};
    FieldRig rig({.id = {1, 0}, .name = "far", .kind = ValueKind::Enum, .enumeration = &two});
    CHECK(rig.schema);
    // 처음 값은 순번 0이 아니라 선언 순서의 첫 값이다.
    int64 initial = 0;
    CHECK(rig.schema->Dequantize(0, rig.Server(), &initial, rig.context) && initial == Highest);
    for (const int64 value : {Lowest, Highest}) {
        CHECK(RoundTrips(rig, value));
        CHECK(rig.bits == 1);
    }

    CHECK(rig.schema->ClampedCount(0) == 0);
    int64 unknown = 5;
    int64 received = 0;
    CHECK(rig.Send(&unknown, &received) && received == Highest);
    CHECK(rig.schema->ClampedCount(0) == 1);

    constexpr EnumeratorSchema single[] = {Enumerator(7)};
    const EnumSchema one{
        .id = {40, 4}, .name = "Single", .underlying = ValueKind::UInt8, .values = single};
    FieldRig alone({.id = {1, 0}, .name = "one", .kind = ValueKind::Enum, .enumeration = &one});
    CHECK(alone.schema);
    CHECK(RoundTrips(alone, uint8{7}));
    CHECK(alone.bits == 0);
}

TEST(NetValue_FlagsEnumAcceptsEveryCombination) {
    constexpr EnumeratorSchema values[] = {Enumerator(1), Enumerator(4)};
    const EnumSchema schema{.id = {40, 2},
                            .name = "Flags",
                            .underlying = ValueKind::UInt32,
                            .flags = static_cast<uint32>(EnumFlags::Flags),
                            .values = values};
    FieldRig rig({.id = {1, 0}, .name = "flags", .kind = ValueKind::Enum, .enumeration = &schema});
    for (const uint32 value : {0U, 1U, 4U, 5U}) {
        CHECK(RoundTrips(rig, value));
        CHECK(rig.bits == 3);
    }

    const uint8 undeclared[] = {2};
    NetBitReader reader(undeclared);
    CHECK(!rig.schema->Read(0, reader, rig.Client(), NetAudience::Observer, rig.context));
}

TEST(NetValue_BoolAndGuid) {
    FieldRig rig({.id = {1, 0}, .name = "open", .kind = ValueKind::Bool});
    bool open = true;
    bool received = false;
    CHECK(rig.Send(&open, &received) && received && rig.bits == 1);

    FieldRig ids({.id = {1, 0}, .name = "id", .kind = ValueKind::Guid});
    const Guid id{0x0123456789ABCDEF, 0xFEDCBA9876543210};
    Guid receivedId;
    CHECK(ids.Send(&id, &receivedId) && receivedId == id && ids.bits == 128);
}

TEST(NetValue_FullRealsAreExactAndFinite) {
    FieldRig rig({.id = {1, 0}, .name = "speed", .kind = ValueKind::Float32});
    float received = 1.0F;
    for (const float value : {0.0F, -1.5F, 0.1F, NumericLimits<float>::Max(), 1.0e-40F}) {
        CHECK(rig.Send(&value, &received) && received == value && rig.bits == 32);
    }

    CHECK(rig.schema->ClampedCount(0) == 0);
    const float infinite = -static_cast<float>(Infinity);
    CHECK(rig.Send(&infinite, &received) && received == -NumericLimits<float>::Max());
    const float notANumber = static_cast<float>(NotANumber);
    CHECK(rig.Send(&notANumber, &received) && received == 0.0F);
    CHECK(rig.schema->ClampedCount(0) == 2);

    uint8 wire[8] = {};
    NetBitWriter writer(wire);
    writer.WriteFloat(static_cast<float>(Infinity));
    NetBitReader reader(writer.View());
    CHECK(!rig.schema->Read(0, reader, rig.Client(), NetAudience::Observer, rig.context));

    FieldRig wide({.id = {1, 0}, .name = "time", .kind = ValueKind::Float64});
    const double precise = 0.1 + 0.2;
    double receivedWide = 0.0;
    CHECK(wide.Send(&precise, &receivedWide) && receivedWide == precise && wide.bits == 64);
}

TEST(NetValue_NegativeZeroIsZero) {
    FieldRig rig(
        {.id = {1, 0}, .name = "velocity", .kind = ValueKind::Struct, .math = NetMathType::Vec3});
    const Vec3 zero;
    const Vec3 negative(-0.0F, 0.0F, -0.0F);
    CHECK(rig.schema->Quantize(0, &zero, rig.Server(), rig.context));
    CHECK(!rig.schema->Quantize(0, &negative, rig.Server(), rig.context).Value());
    uint8 wire[16] = {};
    NetBitWriter writer(wire);
    for (uint32 index = 0; index < 3; ++index) {
        writer.WriteFloat(-0.0F);
    }

    NetBitReader reader(writer.View());
    CHECK(!rig.schema->Read(0, reader, rig.Client(), NetAudience::Observer, rig.context).Value());
}

// float로 반올림하면 끝을 조금 넘는 값도 범위 안이다.
TEST(NetValue_FloatRangeEndsAreNotClamped) {
    for (const double end : {0.1, 0.2, 0.3, 0.7, 1.1}) {
        for (const bool predicted : {false, true}) {
            const FieldNetMeta meta{.predicted = predicted,
                                    .hasRange = true,
                                    .realMinimum = -end,
                                    .realMaximum = end,
                                    .precision = 0.05};
            FieldRig rig({.id = {1, 0}, .name = "alpha", .kind = ValueKind::Float32, .net = &meta});
            for (const float value : {static_cast<float>(end), static_cast<float>(-end)}) {
                float received = 0.0F;
                for (const NetAudience audience :
                     {NetAudience::Controller, NetAudience::Observer}) {
                    CHECK(rig.Send(&value, &received, audience) && received == value);
                }
            }

            CHECK(rig.schema->ClampedCount(0) == 0);
        }
    }

    const FieldNetMeta huge{
        .hasRange = true, .realMinimum = 0.0, .realMaximum = 1.0e39, .precision = 1.0e38};
    FieldRig rejected({.id = {1, 0}, .name = "alpha", .kind = ValueKind::Float32, .net = &huge});
    CHECK(rejected.error == ErrorCode::InvalidArgument);
}

TEST(NetValue_FullRotationIsAlwaysAUnit) {
    const FieldNetMeta full{.quantize = NetQuantizeMode::Full};
    FieldRig rig({.id = {1, 0},
                  .name = "rotation",
                  .kind = ValueKind::Struct,
                  .math = NetMathType::Quat,
                  .net = &full});
    using Quat = Quaternion<float>;
    const Quat exact = Quat(0.1F, -0.4F, 0.3F, 0.7F).TryNormalize().Value();
    Quat received;
    CHECK(rig.Send(&exact, &received) && received == exact);
    const Quat scaled(0.0F, 0.0F, 3.0F, 4.0F);
    CHECK(rig.Send(&scaled, &received) && received == Quat(0.0F, 0.0F, 0.6F, 0.8F));
    CHECK(rig.schema->ClampedCount(0) == 0);
    for (const Quat& bad :
         {Quat(0.0F, 0.0F, 0.0F, 0.0F), Quat(static_cast<float>(NotANumber), 0.0F, 0.0F, 1.0F)}) {
        CHECK(rig.Send(&bad, &received) && received == Quat::Identity());
    }

    CHECK(rig.schema->ClampedCount(0) == 2);
    for (const float w : {0.0F, 0.99F, 1.0e30F}) {
        uint8 wire[16] = {};
        NetBitWriter writer(wire);
        for (const float value : {0.0F, 0.0F, 0.0F, w}) {
            writer.WriteFloat(value);
        }

        NetBitReader reader(writer.View());
        CHECK(!rig.schema->Read(0, reader, rig.Client(), NetAudience::Observer, rig.context));
    }
}

// 되돌린 값을 상태에 다시 넣어도 바뀐 것이 없다. 예측은 매 스텝 이렇게 이어 간다.
TEST(NetValue_RequantizingARestoredValueChangesNothing) {
    RandomStream random(12);
    for (const bool predicted : {false, true}) {
        const FieldNetMeta plain{.predicted = predicted};
        const FieldNetMeta direction{.quantize = NetQuantizeMode::Direction,
                                     .predicted = predicted};
        FieldRig rotations({.id = {1, 0},
                            .name = "rotation",
                            .kind = ValueKind::Struct,
                            .math = NetMathType::Quat,
                            .net = &plain});
        FieldRig angles({.id = {1, 0},
                         .name = "angles",
                         .kind = ValueKind::Struct,
                         .math = NetMathType::Rotator,
                         .net = &plain});
        FieldRig aims({.id = {1, 0},
                       .name = "aim",
                       .kind = ValueKind::Struct,
                       .math = NetMathType::Vec3,
                       .net = &direction});
        CHECK(rotations.schema && angles.schema && aims.schema);
        for (uint32 index = 0; index < 2000; ++index) {
            const auto next = [&] { return static_cast<float>(random.NextDouble01() * 2.0 - 1.0); };
            const auto audience = index % 2 == 0 ? NetAudience::Controller : NetAudience::Observer;
            Quaternion<float> rotation(next(), next(), next(), next());
            Rotator<float> angle(next() * 360.0F, next() * 360.0F, next() * 360.0F);
            Vec3 aim(next(), next(), next());
            const auto settles = [&](FieldRig& rig, auto& value) noexcept {
                CHECK(rig.Send(&value, &value, audience));
                CHECK(!rig.schema->Quantize(0, &value, rig.Client(), rig.context).Value());
            };
            settles(rotations, rotation);
            settles(angles, angle);
            settles(aims, aim);
        }
    }
}

// 크기 배율은 1이면 1 bit, 셋이 같으면 하나만 싣는다. 받은 값은 보낸 값을 float로 줄인 것이다.
TEST(NetValue_ScaleIsShortWhenItIsUsual) {
    for (const bool predicted : {false, true}) {
        const FieldNetMeta meta{.quantize = NetQuantizeMode::Scale, .predicted = predicted};
        FieldRig single({.id = {1, 0},
                         .name = "scale",
                         .kind = ValueKind::Struct,
                         .math = NetMathType::Vec3,
                         .net = &meta});
        FieldRig wide({.id = {1, 0},
                       .name = "scale",
                       .kind = ValueKind::Struct,
                       .math = NetMathType::Vec3d,
                       .net = &meta});
        REQUIRE(single.schema && wide.schema);
        CHECK(!wide.schema->FieldNode(0).unreduced);
        CHECK(wide.schema->FieldNode(0).maxBits == 98);
        struct Case {
            Vec3d value;
            uint64 bits;
        };
        for (const Case& entry :
             {Case{Vec3d::One(), 1}, Case{Vec3d(1.0 + 1.0e-12, 1.0, 1.0), 1},
              Case{Vec3d(2.5, 2.5, 2.5), 34}, Case{Vec3d(), 34}, Case{Vec3d(-0.0, 0.0, -0.0), 34},
              Case{Vec3d(-1.0, 1.0, 1.0), 98}, Case{Vec3d(0.1, 0.2, 1.0e30), 98}}) {
            const Vec3 reduced(static_cast<float>(entry.value.x), static_cast<float>(entry.value.y),
                               static_cast<float>(entry.value.z));
            Vec3d received(9.0, 9.0, 9.0);
            CHECK(wide.Send(&entry.value, &received) && wide.bits == entry.bits);
            CHECK(received == Vec3d(reduced.x, reduced.y, reduced.z));
            // 되돌린 값을 다시 담아도 바뀌지 않는다.
            CHECK(!wide.schema->Quantize(0, &received, wide.Client(), wide.context).Value());
            Vec3 receivedSingle(9.0F, 9.0F, 9.0F);
            CHECK(single.Send(&reduced, &receivedSingle) && single.bits == entry.bits);
            CHECK(receivedSingle == reduced);
        }

        CHECK(wide.schema->ClampedCount(0) == 0);
        const Vec3d broken(platform::PlatformMath::Infinity<double>(), 1.0, 1.0);
        Vec3d received;
        CHECK(wide.Send(&broken, &received));
        CHECK(received.x == static_cast<double>(NumericLimits<float>::Max()));
        CHECK(wide.schema->ClampedCount(0) == 1);
    }
}

// 짧게 실을 수 있는 값을 길게 실은 것과 유한하지 않은 값은 받지 않는다.
TEST(NetValue_ScaleHasOneForm) {
    const FieldNetMeta meta{.quantize = NetQuantizeMode::Scale};
    FieldRig rig({.id = {1, 0},
                  .name = "scale",
                  .kind = ValueKind::Struct,
                  .math = NetMathType::Vec3d,
                  .net = &meta});
    REQUIRE(rig.schema);
    const auto accepts = [&rig](bool separate, Span<const float> values) noexcept {
        uint8 wire[16] = {};
        NetBitWriter writer(wire);
        writer.WriteBool(true);
        writer.WriteBool(separate);
        for (const float value : values) {
            writer.WriteFloat(value);
        }

        NetBitReader reader(writer.View());
        return rig.schema->Read(0, reader, rig.Client(), NetAudience::Observer, rig.context).IsOk();
    };
    const float two[] = {2.0F};
    const float one[] = {1.0F};
    const float infinite[] = {platform::PlatformMath::Infinity<float>()};
    const float mixed[] = {1.0F, 2.0F, 1.0F};
    const float same[] = {2.0F, 2.0F, 2.0F};
    const float zeros[] = {0.0F, -0.0F, 0.0F};
    const float missing[] = {1.0F, 2.0F, platform::PlatformMath::QuietNaN<float>()};
    CHECK(accepts(false, two) && accepts(true, mixed));
    CHECK(!accepts(false, one) && !accepts(false, infinite));
    CHECK(!accepts(true, same) && !accepts(true, zeros) && !accepts(true, missing));
}

TEST(NetValue_InitialStateIsAcceptedByTheOtherSide) {
    const EnumeratorSchema positive[] = {{.name = "One", .value = 1}, {.name = "Two", .value = 2}};
    const EnumeratorSchema negative[] = {{.name = "Low", .value = -3},
                                         {.name = "Zero", .value = 0}};
    const EnumSchema startsAtOne{
        .id = {9, 1}, .name = "Positive", .underlying = ValueKind::UInt8, .values = positive};
    const EnumSchema hasNegative{
        .id = {9, 2}, .name = "Negative", .underlying = ValueKind::Int8, .values = negative};
    const FieldNetMeta full{.quantize = NetQuantizeMode::Full};
    const FieldNetMeta direction{.quantize = NetQuantizeMode::Direction};
    const FieldNetMeta scale{.quantize = NetQuantizeMode::Scale};
    const FieldNetMeta away{.hasRange = true, .integerMinimum = 5, .integerSpan = 10};
    const FieldNetMeta around{
        .hasRange = true, .integerMinimum = static_cast<uint64>(int64{-5}), .integerSpan = 10};
    const FieldNetMeta below{.predicted = true,
                             .hasRange = true,
                             .realMinimum = -4.0,
                             .realMaximum = -2.0,
                             .precision = 0.5};
    const NetValueShape shapes[] = {
        {.id = {1, 1}, .name = "a", .kind = ValueKind::Enum, .enumeration = &startsAtOne},
        {.id = {1, 2}, .name = "b", .kind = ValueKind::Enum, .enumeration = &hasNegative},
        {.id = {1, 3}, .name = "c", .kind = ValueKind::Struct, .math = NetMathType::Quat},
        {.id = {1, 4},
         .name = "d",
         .kind = ValueKind::Struct,
         .math = NetMathType::Quatd,
         .net = &full},
        {.id = {1, 5},
         .name = "e",
         .kind = ValueKind::Struct,
         .math = NetMathType::Vec3,
         .net = &direction},
        {.id = {1, 6}, .name = "f", .kind = ValueKind::Int32, .net = &away},
        {.id = {1, 7}, .name = "g", .kind = ValueKind::Int32, .net = &around},
        {.id = {1, 8}, .name = "h", .kind = ValueKind::Float32, .net = &below},
        {.id = {1, 9},
         .name = "i",
         .kind = ValueKind::Struct,
         .math = NetMathType::Vec3,
         .net = &scale},
        {.id = {1, 10}, .name = "j", .kind = ValueKind::Utf8String}};
    const auto made = NetSchema::TryMake({.name = "Rig", .fields = shapes});
    REQUIRE(made);
    const NetSchema& schema = *made.Value();
    alignas(NetStateAlignment) uint8 server[256] = {};
    alignas(NetStateAlignment) uint8 client[256] = {};
    schema.InitializeState(server);
    schema.InitializeState(client);
    const NetValueContext context;
    for (usize field = 0; field < schema.Fields().Size(); ++field) {
        for (const NetAudience audience : {NetAudience::Controller, NetAudience::Observer}) {
            uint8 wire[64] = {};
            NetBitWriter writer(wire);
            schema.Write(field, server, writer, audience, context);
            NetBitReader reader(writer.View());
            const auto read = schema.Read(field, reader, client, audience, context);
            CHECK(read && !read.Value());
        }
    }

    uint8 first = 0;
    int8 second = 9;
    Quaternion<float> third(1.0F, 0.0F, 0.0F, 0.0F);
    Quaternion<double> fourth(1.0, 0.0, 0.0, 0.0);
    Vec3 fifth;
    int32 sixth = 0;
    int32 seventh = 9;
    float eighth = 0.0F;
    Vec3 ninth;
    void* const values[] = {&first, &second,  &third,  &fourth, &fifth,
                            &sixth, &seventh, &eighth, &ninth};
    for (usize field = 0; field < 9; ++field) {
        CHECK(schema.Dequantize(field, server, values[field], context));
    }

    CHECK(first == 1 && second == 0);
    CHECK(third == Quaternion<float>::Identity() && fourth == Quaternion<double>::Identity());
    CHECK(fifth == Vec3::UnitX() && sixth == 5 && seventh == 0 && eighth == -2.0F);
    CHECK(ninth == Vec3::One());
    schema.ReleaseState(server);
    schema.ReleaseState(client);
}

// 가장 큰 값도 maxBits 안에 든다. 패킷 조립이 이 값으로 자리를 센다.
TEST(NetValue_WorstCaseFitsInMaxBits) {
    SystemAllocator system;
    const auto fits = [](const NetValueShape& shape, const void* value, void* received,
                         bool exact) noexcept {
        FieldRig rig(shape);
        CHECK(rig.schema);
        CHECK(rig.Send(value, received)); // Send가 maxBits를 본다
        CHECK(!exact || rig.bits == rig.schema->FieldNode(0).maxBits);
    };
    const uint64 greatest = NumericLimits<uint64>::Max();
    const int64 lowest = NumericLimits<int64>::Min();
    uint64 receivedGreatest = 0;
    int64 receivedLowest = 0;
    fits({.id = {1, 0}, .name = "a", .kind = ValueKind::UInt64}, &greatest, &receivedGreatest,
         true);
    fits({.id = {1, 0}, .name = "b", .kind = ValueKind::Int64}, &lowest, &receivedLowest, true);
    CHECK(receivedGreatest == greatest && receivedLowest == lowest);

    const FieldNetMeta step{.precision = 1.0};
    const Vec3d far(1.0e300, -1.0e300, static_cast<double>(NetMaxStep));
    Vec3d receivedFar;
    fits({.id = {1, 0},
          .name = "c",
          .kind = ValueKind::Struct,
          .math = NetMathType::Vec3d,
          .net = &step},
         &far, &receivedFar, true);
    CHECK(receivedFar.y == -static_cast<double>(NetMaxStep));

    const Rotator<double> angles(1.0, 2.0, 3.0);
    Rotator<double> receivedAngles;
    fits({.id = {1, 0}, .name = "d", .kind = ValueKind::Struct, .math = NetMathType::Rotatord},
         &angles, &receivedAngles, true);

    const NetValueShape label{.kind = ValueKind::Utf8String};
    const auto text = [&](String& target) noexcept {
        while (target.ByteCount() < NetDefaultStringBytes) {
            CHECK(target.TryAppend("x"));
        }
    };
    Array<String> labels(system);
    Array<String> receivedLabels(system);
    String longest(system);
    text(longest);
    CHECK(labels.TryPushBack(Move(longest)));
    const FieldNetMeta one{.maxCount = 1};
    fits({.id = {1, 0},
          .name = "e",
          .kind = ValueKind::Array,
          .net = &one,
          .container = rocks::detail::ContainerOpsOf<Array<String>>(),
          .children = Span<const NetValueShape>(&label, 1)},
         &labels, &receivedLabels, true);
    CHECK(receivedLabels[0].View() == labels[0].View());
}

TEST(NetValue_LargeCellsUseTheAllocatorAndSurviveItsFailure) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    const NetValueShape number{.kind = ValueKind::UInt64};
    FieldRig rig({.id = {1, 0},
                  .name = "seeds",
                  .kind = ValueKind::StaticArray,
                  .container = rocks::detail::ContainerOpsOf<uint64[64]>(),
                  .elementCount = 64,
                  .children = Span<const NetValueShape>(&number, 1)});
    CHECK(rig.schema && rig.schema->StateSize() == 512);
    uint64 values[64] = {};
    uint64 received[64] = {};
    for (uint64 index = 0; index < 64; ++index) {
        values[index] = index * index;
    }

    CHECK(rig.Send(&values, &received));
    CHECK(platform::MemoryCompare(values, received, sizeof(values)) == 0);
    values[63] = 1;
    failing.FailOnAttempt(1);
    CHECK(rig.schema->Quantize(0, &values, rig.Server(), rig.context).Error() ==
          ErrorCode::OutOfMemory);
    CHECK(rig.schema->IsSame(0, rig.Server(), rig.Client()));
    NetBitReader reader(Span<const uint8>(rig.wire, 512));
    failing.FailOnAttempt(1);
    CHECK(rig.schema->Read(0, reader, rig.Client(), NetAudience::Observer, rig.context).Error() ==
          ErrorCode::OutOfMemory);
    CHECK(reader.HasFailed());
    failing.DisableFailure();
}

// 상대가 보낸 아무 bit나 읽어도, 받아들인 값은 다시 쓰면 같은 값이고 게임 값으로 되돌릴 수 있다.
TEST(NetValue_ArbitraryBitsAreSafeForEveryForm) {
    SystemAllocator system;
    const EnumeratorSchema stances[] = {{.name = "A", .value = -1}, {.name = "B", .value = 5}};
    const EnumSchema stance{
        .id = {9, 1}, .name = "Stance", .underlying = ValueKind::Int8, .values = stances};
    const FieldNetMeta direction{.quantize = NetQuantizeMode::Direction, .componentBits = 4};
    const FieldNetMeta scale{.quantize = NetQuantizeMode::Scale};
    const FieldNetMeta coarse{.componentBits = 4};
    const FieldNetMeta full{.quantize = NetQuantizeMode::Full};
    const FieldNetMeta small{.maxCount = 20};
    const FieldNetMeta bounded{.predicted = true,
                               .hasRange = true,
                               .realMinimum = -1.0,
                               .realMaximum = 1.0,
                               .precision = 0.1};
    const NetValueShape shapes[] = {
        {.id = {1, 0}, .name = "a", .kind = ValueKind::Enum, .enumeration = &stance},
        {.id = {1, 1},
         .name = "b",
         .kind = ValueKind::Struct,
         .math = NetMathType::Vec3,
         .net = &direction},
        {.id = {1, 2},
         .name = "c",
         .kind = ValueKind::Struct,
         .math = NetMathType::Quat,
         .net = &coarse},
        {.id = {1, 3}, .name = "d", .kind = ValueKind::Struct, .math = NetMathType::Rotator},
        {.id = {1, 4}, .name = "e", .kind = ValueKind::Text, .net = &small},
        {.id = {1, 5}, .name = "f", .kind = ValueKind::Float32, .net = &bounded},
        {.id = {1, 6},
         .name = "g",
         .kind = ValueKind::Struct,
         .math = NetMathType::Quat,
         .net = &full},
        {.id = {1, 7}, .name = "h", .kind = ValueKind::Int16},
        {.id = {1, 8}, .name = "i", .kind = ValueKind::Utf8String, .net = &small},
        {.id = {1, 9},
         .name = "j",
         .kind = ValueKind::Struct,
         .math = NetMathType::Vec3d,
         .net = &scale}};
    RandomStream random(13);
    for (const NetValueShape& shape : shapes) {
        FieldRig rig(shape);
        REQUIRE(rig.schema);
        uint32 accepted = 0;
        for (uint32 round = 0; round < 4000; ++round) {
            uint8 bytes[32] = {};
            for (uint8& byte : bytes) {
                const double draw = random.NextDouble01();
                byte = draw < 0.6 ? static_cast<uint8>(draw * 8.0)
                                  : static_cast<uint8>(random.NextDouble01() * 256.0);
            }

            const NetAudience audience =
                round % 2 == 0 ? NetAudience::Controller : NetAudience::Observer;
            NetBitReader reader(
                Span<const uint8>(bytes, 1 + static_cast<usize>(random.NextDouble01() * 31.0)));
            const auto read = rig.schema->Read(0, reader, rig.Client(), audience, rig.context);
            CHECK(static_cast<bool>(read) == !reader.HasFailed());
            if (!read) {
                continue;
            }

            ++accepted;
            NetBitWriter writer(rig.wire);
            rig.schema->Write(0, rig.Client(), writer, audience, rig.context);
            NetBitReader again(writer.View());
            CHECK(rig.schema->Read(0, again, rig.Server(), audience, rig.context));
            CHECK(rig.schema->IsSame(0, rig.Server(), rig.Client()));
        }

        // 줄이지 않는 회전은 아무 bit가 단위가 될 일이 거의 없다.
        CHECK(accepted > 100 || shape.net == &full);
    }
}

TEST(NetValue_ThreadsQuantizeWithOneSchema) {
    constexpr uint32 ThreadCount = 4;
    constexpr uint32 Rounds = 2000;
    const FieldNetMeta range{.hasRange = true, .integerSpan = 1000};
    FieldRig rig({.id = {1, 0}, .name = "value", .kind = ValueKind::Int32, .net = &range});
    struct Work {
        const NetSchema* schema = nullptr;
        bool valid = true;
    };
    Work works[ThreadCount];
    platform::Thread threads[ThreadCount];
    for (uint32 index = 0; index < ThreadCount; ++index) {
        works[index].schema = rig.schema.Get();
        const auto run = [](void* user) noexcept {
            auto& work = *static_cast<Work*>(user);
            alignas(NetStateAlignment) uint8 state[16] = {};
            work.schema->InitializeState(state);
            const NetValueContext context;
            for (uint32 round = 0; round < Rounds; ++round) {
                // 두 번에 한 번은 범위 밖이다.
                const int32 value = static_cast<int32>(round % 2 == 0 ? round % 1000 : 5000);
                int32 back = -1;
                work.valid = work.valid && work.schema->Quantize(0, &value, state, context) &&
                             work.schema->Dequantize(0, state, &back, context) &&
                             back == (round % 2 == 0 ? value : 1000);
            }
        };
        CHECK(threads[index].Start(run, &works[index]) == platform::ThreadStatus::Success);
    }

    for (uint32 index = 0; index < ThreadCount; ++index) {
        CHECK(threads[index].Join() == platform::ThreadStatus::Success);
        CHECK(works[index].valid);
    }

    CHECK(rig.schema->ClampedCount(0) == ThreadCount * Rounds / 2);
}

TEST(NetValue_FixedAndStepReals) {
    const FieldNetMeta fixed{
        .hasRange = true, .realMinimum = 0.0, .realMaximum = 1.0, .precision = 0.01};
    FieldRig rig({.id = {1, 0}, .name = "alpha", .kind = ValueKind::Float32, .net = &fixed});
    CHECK(rig.schema);
    float received = 0.0F;
    for (uint32 index = 0; index <= 100; ++index) {
        const float value = static_cast<float>(index) / 100.0F;
        CHECK(rig.Send(&value, &received) && rig.bits == 7);
        CHECK(math::Abs(received - value) <= 1.0e-6F);
    }

    const float outside = 1.5F;
    CHECK(rig.Send(&outside, &received) && received == 1.0F);
    CHECK(rig.schema->ClampedCount(0) == 1);

    const FieldNetMeta step{.precision = 0.5};
    FieldRig steps({.id = {1, 0}, .name = "height", .kind = ValueKind::Float64, .net = &step});
    const double height = -1234.6;
    double receivedHeight = 0.0;
    CHECK(steps.Send(&height, &receivedHeight) && receivedHeight == -1234.5);
}

TEST(NetValue_VectorsKeepFullPrecisionUnlessAsked) {
    FieldRig full(
        {.id = {1, 0}, .name = "scale", .kind = ValueKind::Struct, .math = NetMathType::Vec3});
    CHECK(full.schema->FieldNode(0).unreduced);
    const Vec3 scale(0.25F, 1.0F, -0.001F);
    Vec3 received(9.0F, 9.0F, 9.0F);
    CHECK(full.Send(&scale, &received) && received == scale && full.bits == 96);

    const FieldNetMeta centimeters{.precision = 1.0};
    FieldRig position({.id = {1, 0},
                       .name = "position",
                       .kind = ValueKind::Struct,
                       .math = NetMathType::Vec3d,
                       .net = &centimeters});
    CHECK(!position.schema->FieldNode(0).unreduced);
    const Vec3d place(1234.4, -0.6, 98765.5);
    Vec3d receivedPlace;
    CHECK(position.Send(&place, &receivedPlace));
    CHECK(receivedPlace == Vec3d(1234.0, -1.0, 98766.0));
    // 값이 같으면 다시 줄여도 그대로다.
    CHECK(
        !position.schema->Quantize(0, &receivedPlace, position.Client(), position.context).Value());
}

TEST(NetValue_DirectionRotationAndAngles) {
    RandomStream random(3);
    const FieldNetMeta direction{.quantize = NetQuantizeMode::Direction};
    FieldRig directions({.id = {1, 0},
                         .name = "aim",
                         .kind = ValueKind::Struct,
                         .math = NetMathType::Vec3,
                         .net = &direction});
    FieldRig rotations(
        {.id = {1, 0}, .name = "rotation", .kind = ValueKind::Struct, .math = NetMathType::Quat});
    FieldRig angles(
        {.id = {1, 0}, .name = "angles", .kind = ValueKind::Struct, .math = NetMathType::Rotatord});
    for (uint32 index = 0; index < 500; ++index) {
        const auto next = [&] { return static_cast<float>(random.NextDouble01() * 2.0 - 1.0); };
        const Vec3 aim = Vec3(next(), next(), next() + 1.5F).TryNormalize().Value();
        Vec3 receivedAim;
        CHECK(directions.Send(&aim, &receivedAim) && directions.bits == 24);
        CHECK(Dot(aim, receivedAim) > 0.99999F);

        const auto rotation =
            Quaternion<float>(next(), next(), next(), next() + 1.5F).TryNormalize().Value();
        Quaternion<float> receivedRotation;
        CHECK(rotations.Send(&rotation, &receivedRotation) && rotations.bits == 33);
        CHECK(math::Abs(Dot(rotation, receivedRotation)) > 0.99999F);

        const Rotator<double> facing(next() * 90.0, next() * 1000.0, 0.0);
        Rotator<double> receivedFacing;
        CHECK(angles.Send(&facing, &receivedFacing) && angles.bits <= 35);
        CHECK(math::Abs(Rotator<double>::NormalizeAxis(facing.yaw - receivedFacing.yaw)) < 0.003);
        CHECK(math::Abs(Rotator<double>::NormalizeAxis(facing.pitch - receivedFacing.pitch)) <
              0.003);
        CHECK(receivedFacing.roll == 0.0);
    }

    // 한 바퀴로 반올림되는 각은 0이다.
    const Rotator<double> almost(359.9999, 0.0, -0.0001);
    Rotator<double> received(1.0, 1.0, 1.0);
    CHECK(angles.Send(&almost, &received) && received == Rotator<double>() && angles.bits == 3);

    // 0인 축을 16 bit로 실은 것은 다른 표기라 거절한다.
    const uint8 verbose[] = {1, 0, 0, 0};
    NetBitReader reader(verbose);
    CHECK(!angles.schema->Read(0, reader, angles.Client(), NetAudience::Observer, angles.context));
}

TEST(NetValue_PredictedStateIsFinerThanTheObserverWire) {
    const FieldNetMeta predicted{.predicted = true, .precision = 1.0};
    FieldRig rig({.id = {1, 0},
                  .name = "position",
                  .kind = ValueKind::Struct,
                  .math = NetMathType::Vec3d,
                  .net = &predicted});
    CHECK(rig.schema->PredictedFields().Test(0));
    const Vec3d place(10.2503, -3.7498, 0.0004);
    Vec3d received;
    CHECK(rig.Send(&place, &received, NetAudience::Controller));
    CHECK((received - place).Length() <= NetPredictedPrecision);
    CHECK(received != Vec3d(10.0, -4.0, 0.0));
    const usize controllerBits = rig.bits;
    CHECK(rig.Send(&place, &received, NetAudience::Observer));
    CHECK(received == Vec3d(10.0, -4.0, 0.0));
    CHECK(rig.bits < controllerBits);

    const FieldNetMeta fixed{.predicted = true,
                             .hasRange = true,
                             .realMinimum = 0.0,
                             .realMaximum = 10.0,
                             .precision = 1.0};
    FieldRig stamina({.id = {1, 0}, .name = "stamina", .kind = ValueKind::Float32, .net = &fixed});
    const float value = 3.3F;
    float receivedValue = 0.0F;
    CHECK(stamina.Send(&value, &receivedValue, NetAudience::Controller) && receivedValue == value);
    CHECK(stamina.Send(&value, &receivedValue, NetAudience::Observer) && receivedValue == 3.0F);

    // 상태에 줄이지 않고 담아도 범위는 지킨다.
    const float outside = 12.5F;
    CHECK(stamina.schema->ClampedCount(0) == 0);
    CHECK(stamina.Send(&outside, &receivedValue, NetAudience::Controller));
    CHECK(receivedValue == 10.0F && stamina.schema->ClampedCount(0) == 1);
    uint8 wire[8] = {};
    NetBitWriter writer(wire);
    writer.WriteFloat(outside);
    NetBitReader reader(writer.View());
    CHECK(!stamina.schema->Read(0, reader, stamina.Client(), NetAudience::Controller,
                                stamina.context));
}

TEST(NetValue_StringsRoundTripAndAreNotCut) {
    SystemAllocator system;
    const FieldNetMeta meta{.maxCount = 12};
    FieldRig rig({.id = {1, 0}, .name = "label", .kind = ValueKind::Utf8String, .net = &meta});
    String value(system);
    String received(system);
    CHECK(received.TryAssign("old"));
    CHECK(rig.Send(&value, &received) && received.IsEmpty() && rig.bits == 4);
    CHECK(value.TryAssign("Rocks 바위"));
    CHECK(rig.Send(&value, &received) && received.View() == value.View());
    CHECK(rig.bits == 4 + 12 * 8);

    // 상한을 넘으면 자르지 않고 이전 값에 머문다.
    CHECK(value.TryAssign("thirteen byte"));
    CHECK(rig.schema->Quantize(0, &value, rig.Server(), rig.context).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(rig.schema->RejectedCount(0) == 1);
    CHECK(rig.schema->IsSame(0, rig.Server(), rig.Client()));

    uint8 wire[8] = {};
    NetBitWriter writer(wire);
    writer.WriteBounded(2, 12);
    writer.WriteBits(0xFFFF, 16);
    NetBitReader invalidText(writer.View());
    CHECK(!rig.schema->Read(0, invalidText, rig.Client(), NetAudience::Observer, rig.context));

    const uint8 truncated[] = {0x5C}; // 길이 12, 내용 4 bit
    NetBitReader cut(truncated);
    CHECK(!rig.schema->Read(0, cut, rig.Client(), NetAudience::Observer, rig.context));
    CHECK(rig.schema->IsSame(0, rig.Server(), rig.Client()));
}

TEST(NetValue_TextTravelsWithItsHistory) {
    FieldRig rig({.id = {1, 0}, .name = "title", .kind = ValueKind::Text});
    const Text pattern = Loc("NetValueTests.Joined", "{Player} joined with {Count}");
    const Text name = Text::FromValue("바위");
    const Text values[] = {Text(),
                           Text::FromValue("plain"),
                           Text::Localized(Guid{5, 6}, 7, "Chest").Value().Clone(),
                           Loc("NetValueTests.Save", "Save"),
                           Text::Integer(-42),
                           Text::Format(pattern, {{"Player", name}, {"Count", 3}})};
    for (const Text& value : values) {
        Text received = Text::FromValue("old");
        CHECK(rig.Send(&value, &received));
        CHECK(received.IsIdentical(value));
        // 다시 양자화하면 같은 byte다.
        CHECK(!rig.schema->Quantize(0, &received, rig.Client(), rig.context).Value());
    }

    const Text help = Text::Metadata(Guid{8, 9}, "help").Value().Clone();
    CHECK(rig.schema->Quantize(0, &help, rig.Server(), rig.context).Error() ==
          ErrorCode::Unsupported);
    CHECK(rig.schema->RejectedCount(0) == 1);

    const FieldNetMeta small{.maxCount = 4};
    FieldRig limited({.id = {1, 0}, .name = "title", .kind = ValueKind::Text, .net = &small});
    CHECK(limited.schema->Quantize(0, &values[1], limited.Server(), limited.context).Error() ==
          ErrorCode::CapacityExceeded);
}

TEST(NetValue_ReceivedTextIsCheckedBeforeUse) {
    FieldRig rig({.id = {1, 0}, .name = "title", .kind = ValueKind::Text});
    const uint8 bodies[][3] = {{0, 0, 0}, {9, 0, 0}, {1, 200, 0}, {3, 0, 0}, {4, 0, 0}};
    for (const auto& body : bodies) {
        for (uint32 size = 1; size <= sizeof(body); ++size) {
            uint8 wire[16] = {};
            NetBitWriter writer(wire);
            writer.WriteBounded(size, NetDefaultStringBytes);
            writer.WriteBytes(Span<const uint8>(body, size));
            NetBitReader reader(writer.View());
            CHECK(!rig.schema->Read(0, reader, rig.Client(), NetAudience::Observer, rig.context));
        }
    }
}

TEST(NetValue_ReferencesGoThroughTheCodec) {
    SystemAllocator system;
    FieldRig objects({.id = {1, 0}, .name = "target", .kind = ValueKind::WeakObjectReference});
    objects.slackBits = 128;
    CHECK((objects.schema->FieldNode(0).hasObjects && !objects.schema->FieldNode(0).hasBlocks));
    const WeakObjectRef<Object> target(ObjectHandle{3, 4, 5});
    WeakObjectRef<Object> received;
    CHECK(objects.Send(&target, &received) && received.Handle() == target.Handle());

    // 가리킨 대상을 null까지 구별해 알린다.
    Array<NetReferenceTarget> targets(system);
    objects.context.targets = &targets;
    const uint64 sent = NetReferenceTarget::KeyOf(target.Handle());
    CHECK(objects.schema->Quantize(0, &target, objects.Server(), objects.context));
    CHECK((targets.Size() == 1 && targets[0] == NetReferenceTarget{sent, false}));
    targets.Clear();
    CHECK(objects.schema->Dequantize(0, objects.Client(), &received, objects.context));
    CHECK((targets.Size() == 1 && !targets[0].missing));
    objects.references.missingObjects = true;
    targets.Clear();
    CHECK(objects.schema->Dequantize(0, objects.Client(), &received, objects.context));
    CHECK((targets.Size() == 1 && targets[0].missing && received.Handle().IsNull()));
    targets.Clear();
    CHECK(objects.schema->Quantize(0, &target, objects.Server(), objects.context).Value());
    CHECK((targets.Size() == 1 && targets[0] == NetReferenceTarget{sent, true}));
    targets.Clear();
    received = WeakObjectRef<Object>();
    CHECK(!objects.schema->Quantize(0, &received, objects.Server(), objects.context).Value());
    CHECK(targets.IsEmpty());

    FieldRig assets({.id = {1, 0}, .name = "mesh", .kind = ValueKind::AssetId});
    assets.slackBits = 128;
    const AssetId mesh{{7, 8}};
    AssetId receivedMesh;
    CHECK(assets.Send(&mesh, &receivedMesh) && receivedMesh == mesh);

    FieldRig softs({.id = {1, 0}, .name = "icon", .kind = ValueKind::SoftObjectReference});
    softs.slackBits = 128;
    SoftObjectRef<> icon(system);
    SoftObjectRef<> receivedIcon(system);
    CHECK(icon.TryAssign(mesh, "Icons/Rock"));
    CHECK(softs.Send(&icon, &receivedIcon) && receivedIcon == icon);
    // null은 앞의 bit로만 온다.
    uint8 wire[32] = {};
    NetBitWriter writer(wire);
    writer.WriteBool(true);
    softs.references.WriteAsset(writer, AssetId{});
    writer.WriteBounded(0, NetDefaultStringBytes);
    NetBitReader reader(writer.View());
    auto refused =
        softs.schema->Read(0, reader, softs.Client(), NetAudience::Observer, softs.context);
    CHECK((!refused && refused.Error() == ErrorCode::CorruptData));
    // 변환의 오류는 그대로 나오고 상태는 남는다.
    for (FieldRig* rig : {&assets, &softs}) {
        rig->references.readError = ErrorCode::OutOfMemory;
        NetBitWriter again(rig->wire);
        rig->schema->Write(0, rig->Server(), again, NetAudience::Observer, rig->context);
        NetBitReader retried(again.View());
        auto failed =
            rig->schema->Read(0, retried, rig->Client(), NetAudience::Observer, rig->context);
        CHECK((!failed && failed.Error() == ErrorCode::OutOfMemory && retried.HasFailed()));
        CHECK(rig->schema->IsSame(0, rig->Server(), rig->Client()));
        rig->references.readError = ErrorCode::None;
    }

    // 에셋이 없는 참조의 경로는 상태에 남지 않는다.
    CHECK(icon.TryAssign(AssetId{}, ""));
    CHECK(softs.Send(&icon, &receivedIcon) && receivedIcon.IsNull() && softs.bits == 1);
}

// 받은 참조를 필드가 담을 수 없으면 null이다. 지금 알 수 없을 뿐이면 값을 두고 다음에 다시 쓴다.
TEST(NetValue_ReferencesThatCannotBeWrittenYetStay) {
    CHECK(TryRegisterNetReplicationStats());
    NetStatBlock stats;
    CHECK(stats.TryInitialize(NetStatScope::Host));
    FieldRig objects({.id = {1, 0}, .name = "target", .kind = ValueKind::WeakObjectReference});
    FieldRig classes(
        {.id = {1, 0}, .name = "kind", .kind = ValueKind::ClassReference, .type = Guid{5, 6}});
    REQUIRE((objects.schema && classes.schema));
    objects.slackBits = 128;
    classes.slackBits = 128;
    objects.context.stats = &stats;
    classes.context.stats = &stats;
    const WeakObjectRef<Object> target(ObjectHandle{3, 4, 5});
    WeakObjectRef<Object> received;
    const TypeId kind{7, 8};
    TypeId receivedKind;
    REQUIRE((objects.Send(&target, &received) && received.Handle() == target.Handle()));
    REQUIRE((classes.Send(&kind, &receivedKind) && receivedKind == kind));

    for (const ErrorCode error : {ErrorCode::Busy, ErrorCode::OutOfMemory}) {
        objects.references.objectError = error;
        classes.references.classError = error;
        const auto object =
            objects.schema->Dequantize(0, objects.Client(), &received, objects.context);
        const auto type =
            classes.schema->Dequantize(0, classes.Client(), &receivedKind, classes.context);
        CHECK((!object && object.Error() == error && received.Handle() == target.Handle()));
        CHECK((!type && type.Error() == error && receivedKind == kind));
    }

    CHECK(stats.Total(StatReplApplyRejected) == 0);
    objects.references.objectError = ErrorCode::TypeMismatch;
    classes.references.classError = ErrorCode::TypeMismatch;
    CHECK(objects.schema->Dequantize(0, objects.Client(), &received, objects.context));
    CHECK(classes.schema->Dequantize(0, classes.Client(), &receivedKind, classes.context));
    CHECK((received.Handle().IsNull() && receivedKind == TypeId{}));
    CHECK(stats.Total(StatReplApplyRejected) == 2);
    // null은 물어볼 것이 없다.
    const TypeId none{};
    CHECK((classes.Send(&none, &receivedKind) && receivedKind == TypeId{}));
    CHECK(stats.Total(StatReplApplyRejected) == 2);
}

// 부동소수점 환경을 바꾼 채 function()을 부르고 되돌린다.
template <class Function>
void WithSettings(uint64 change, Function&& function) noexcept {
    const uint64 usual = platform::detail::ReadFloatingPointControl();
    platform::detail::WriteFloatingPointControl(usual | change);
    function();
    platform::detail::WriteFloatingPointControl(usual);
}

// 필드 하나를 싣고 풀어 글로 쓴 것이다.
struct Carried {
    uint8 wire[64] = {};
    usize bits = 0;
    uint8 state[64] = {};
    bool accepted = false;
    char text[256] = {};
    alignas(double) uint8 value[4 * sizeof(double)] = {};
};

// 서버 상태는 이미 담겨 있다. 쓰기·읽기·되돌리기·글이 모두 지금 스레드의 환경에서 불린다.
void Carry(FieldRig& rig, NetAudience audience, Carried& out) noexcept {
    NetBitWriter writer(out.wire);
    rig.schema->Write(0, rig.Server(), writer, audience, rig.context);
    out.bits = writer.BitPosition();
    uint8 again[sizeof(out.wire)] = {};
    NetBitWriter since(again);
    rig.schema->WriteSince(0, rig.Server(), 0, since, audience, rig.context);
    CHECK(since.BitPosition() == out.bits);
    CHECK(platform::MemoryCompare(again, out.wire, sizeof(again)) == 0);
    NetBitReader reader(writer.View());
    rig.schema->ReleaseState(rig.Client());
    rig.schema->InitializeState(rig.Client());
    out.accepted =
        rig.schema->Read(0, reader, rig.Client(), audience, rig.context) && !reader.HasFailed();
    platform::MemoryCopy(out.state, rig.Client().Data(), rig.schema->StateSize());
    CHECK(rig.schema->Dequantize(0, rig.Client(), out.value, rig.context));
    SystemAllocator system;
    StringBuilder<> text(system);
    CHECK(rig.schema->DescribeValue(0, rig.Server(), audience, &rig.references, {}, text));
    REQUIRE(text.View().ByteCount() <= sizeof(out.text));
    platform::MemoryCopy(out.text, text.View().Data(), text.View().ByteCount());
}

// 다른 라이브러리가 반올림을 바꿔 놓은 쪽도 같은 bit를 싣고, 옳은 레코드를 받아들인다. 그러지
// 않으면 클라이언트가 정상 레코드를 손상으로 보고 끊는다.
TEST(NetValue_CarryingIgnoresTheFloatingPointSettings) {
    const FieldNetMeta ranged{.predicted = true,
                              .hasRange = true,
                              .realMinimum = 0.0,
                              .realMaximum = 0.1,
                              .precision = 0.001};
    const FieldNetMeta scale{.quantize = NetQuantizeMode::Scale};
    const FieldNetMeta predictedStep{.predicted = true, .precision = 0.1};
    const FieldNetMeta full{.quantize = NetQuantizeMode::Full};
    const FieldNetMeta predicted{.predicted = true};
    const float largest = 0.1F;
    const Vec3d tiny(1.0e-39, 1.0e-39, 3.0e-39);
    const Vec3d place(10.2503, -3.7498, 1234.56789);
    const float denormal = 1.0e-40F;
    const Quaternion<float> turn =
        Quaternion<float>(0.1F, -0.4F, 0.3F, 0.7F).TryNormalize().Value();
    const auto shape = [](const FieldNetMeta& meta, NetMathType math) noexcept {
        return NetValueShape{.id = {1, 0},
                             .name = "value",
                             .kind =
                                 math == NetMathType::None ? ValueKind::Float32 : ValueKind::Struct,
                             .math = math,
                             .net = &meta};
    };
    struct Case {
        NetValueShape shape;
        const void* value;
    };
    for (const Case& entry : {Case{shape(ranged, NetMathType::None), &largest},
                              Case{shape(scale, NetMathType::Vec3d), &tiny},
                              Case{shape(predictedStep, NetMathType::Vec3d), &place},
                              Case{shape(full, NetMathType::None), &denormal},
                              Case{shape(predicted, NetMathType::Quat), &turn}}) {
        FieldRig rig(entry.shape);
        REQUIRE(rig.schema);
        REQUIRE(rig.schema->Quantize(0, entry.value, rig.Server(), rig.context));
        for (const NetAudience audience : {NetAudience::Controller, NetAudience::Observer}) {
            Carried expected;
            Carry(rig, audience, expected);
            CHECK(expected.accepted);
            for (const uint64 change :
                 {platform::detail::RoundTowardZeroBits(), platform::detail::FlushToZeroBit(),
                  platform::detail::DenormalsAreZeroBit()}) {
                Carried changed;
                WithSettings(change, [&]() noexcept { Carry(rig, audience, changed); });
                CHECK(changed.accepted);
                CHECK(changed.bits == expected.bits);
                CHECK(platform::MemoryCompare(changed.wire, expected.wire, sizeof(expected.wire)) ==
                      0);
                CHECK(platform::MemoryCompare(changed.state, expected.state,
                                              sizeof(expected.state)) == 0);
                CHECK(platform::MemoryCompare(changed.value, expected.value,
                                              sizeof(expected.value)) == 0);
                CHECK(platform::MemoryCompare(changed.text, expected.text, sizeof(expected.text)) ==
                      0);
            }
        }
    }
}

// schema를 만드는 것, 그 해시와 첫 상태, 따로 세는 필드 해시도 환경에 달리지 않는다.
TEST(NetValue_SchemaIgnoresTheFloatingPointSettings) {
    // 0이 범위 밖이면 첫 상태는 범위의 끝을 float로 반올림한 것이다.
    const FieldNetMeta low{.predicted = true,
                           .hasRange = true,
                           .realMinimum = 0.1,
                           .realMaximum = 1.0,
                           .precision = 0.01};
    // 해시에 드는 끝이 비정규 수다.
    const FieldNetMeta tiny{
        .hasRange = true, .realMinimum = 1.0e-310, .realMaximum = 1.0, .precision = 0.01};
    // 폭이 double을 넘으므로 받지 않는다. 0 쪽으로 반올림하면 유한한 수가 된다.
    const FieldNetMeta wide{
        .hasRange = true, .realMinimum = -1.0e308, .realMaximum = 1.0e308, .precision = 1.0e300};
    const auto shape = [](const FieldNetMeta& meta, ValueKind kind) noexcept {
        return NetValueShape{.id = {1, 0}, .name = "value", .kind = kind, .net = &meta};
    };
    const uint64 changes[] = {platform::detail::RoundTowardZeroBits(),
                              platform::detail::FlushToZeroBit(),
                              platform::detail::DenormalsAreZeroBit()};
    for (const NetValueShape& made :
         {shape(low, ValueKind::Float32), shape(tiny, ValueKind::Float64)}) {
        FieldRig rig(made);
        REQUIRE(rig.schema);
        const uint32 field = rig.schema->FieldHash(0);
        for (const uint64 change : changes) {
            uint32 changedField = 0;
            ContentHash changedHash;
            bool sameState = false;
            WithSettings(change, [&]() noexcept {
                changedField = rig.schema->FieldHash(0);
                FieldRig again(made);
                REQUIRE(again.schema);
                changedHash = again.schema->Hash();
                sameState = platform::MemoryCompare(again.Server().Data(), rig.Server().Data(),
                                                    rig.schema->StateSize()) == 0;
            });
            CHECK(changedField == field);
            CHECK(changedHash == rig.schema->Hash());
            CHECK(sameState);
        }
    }

    const NetValueShape refused = shape(wide, ValueKind::Float64);
    CHECK(FieldRig(refused).error == ErrorCode::InvalidArgument);
    for (const uint64 change : changes) {
        ErrorCode error = ErrorCode::None;
        WithSettings(change, [&]() noexcept { error = FieldRig(refused).error; });
        CHECK(error == ErrorCode::InvalidArgument);
    }
}

TEST(NetValue_NameIgnoresPaddingBytes) {
    SystemAllocator system;
    NamePool names(system);
    CHECK(names.Initialize());
    {
        FieldRig rig({.id = {1, 0}, .name = "tag", .kind = ValueKind::Name});
        rig.slackBits = 256;
        alignas(Name) uint8 dirty[sizeof(Name)];
        platform::MemorySet(dirty, 0xCD, sizeof(dirty));
        auto* value = ::new (static_cast<void*>(dirty)) Name(names.TryIntern("Rock_3").Value());
        Name received;
        CHECK(rig.Send(value, &received) && received == *value);
        const Name clean = names.TryIntern("Rock_3").Value();
        CHECK(!rig.schema->Quantize(0, &clean, rig.Server(), rig.context).Value());

        // 보낼 수 없는 이름이면 전의 값이 남는다. 표시만 다른 None은 모두 같다.
        const Name other = names.TryIntern("Moss").Value();
        rig.references.nameError = ErrorCode::InvalidArgument;
        auto refused = rig.schema->Quantize(0, &other, rig.Server(), rig.context);
        CHECK((!refused && refused.Error() == ErrorCode::InvalidArgument));
        CHECK(rig.schema->RejectedCount(0) == 1);
        CHECK(!rig.schema->Quantize(0, &clean, rig.Client(), rig.context));
        const Name none = names.TryIntern("nONE").Value();
        CHECK(none.kind == NameKind::NoneDisplay);
        CHECK((rig.Send(&none, &received) && received.kind == NameKind::None));
    }

    CHECK(names.Shutdown());
}

TEST(NetValue_ClampedAndRejectedAreCountedOnTheHost) {
    CHECK(TryRegisterNetReplicationStats());
    NetStatBlock stats;
    CHECK(stats.TryInitialize(NetStatScope::Host));
    const FieldNetMeta range{.hasRange = true, .integerSpan = 1};
    FieldRig rig({.id = {1, 0}, .name = "value", .kind = ValueKind::UInt8, .net = &range});
    rig.context.stats = &stats;
    const uint8 value = 2;
    CHECK(rig.schema->Quantize(0, &value, rig.Server(), rig.context));
    CHECK(stats.Total(StatQuantizeClamped) == 1);
    CHECK(stats.Total(StatQuantizeRejected) == 0);

    SystemAllocator system;
    const FieldNetMeta small{.maxCount = 1};
    FieldRig text({.id = {1, 0}, .name = "text", .kind = ValueKind::Utf8String, .net = &small});
    text.context.stats = &stats;
    String two(system);
    CHECK(two.TryAssign("ab"));
    CHECK(!text.schema->Quantize(0, &two, text.Server(), text.context));
    CHECK(stats.Total(StatQuantizeRejected) == 1);
}

} // namespace net_value_tests_file
} // namespace rocks::net::test

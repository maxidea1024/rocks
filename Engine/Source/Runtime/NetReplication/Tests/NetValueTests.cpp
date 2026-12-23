#include "NetValueTestSupport.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <NetReplication/NetReplicationStats.h>
#include <Object/SoftObjectRef.h>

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
        CHECK(rig.bits == 3);
    }

    // 선언하지 않은 값은 0으로 바꿔 보낸다.
    int8 unknown = 3;
    int8 received = 9;
    CHECK(rig.Send(&unknown, &received) && received == 0);
    CHECK(rig.schema->ClampedCount(0) == 1);

    const uint8 undeclared[] = {1}; // -2 + 1
    NetBitReader reader(undeclared);
    CHECK(!rig.schema->Read(0, reader, rig.Client(), NetAudience::Observer, rig.context));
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
        CHECK(rotations.Send(&rotation, &receivedRotation) && rotations.bits == 32);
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
    const WeakObjectRef<Object> target(ObjectHandle{3, 4, 5});
    WeakObjectRef<Object> received;
    CHECK(objects.Send(&target, &received) && received.Handle() == target.Handle());
    CHECK(objects.references.storedObjects == 1);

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
    // 받는 쪽에 없는 에셋이면 경로도 남기지 않는다.
    softs.references.missingAssets = true;
    CHECK(softs.Send(&icon, &receivedIcon) && receivedIcon.IsNull());
    CHECK(icon.TryAssign(AssetId{}, ""));
    CHECK(softs.Send(&icon, &receivedIcon) && receivedIcon.IsNull() && softs.bits == 1);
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

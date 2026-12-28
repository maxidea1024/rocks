#include "RigNodeCase.h"

#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/InitializerList.h>
#include <ControlRig/ControlRigModule.h>
#include <ControlRig/RigCurveProperties.generated.h>
#include <ControlRig/RigCurveProperties.h>
#include <ControlRig/RigEaseType.h>
#include <Curves/CurveTypes.generated.h>
#include <Curves/TangentCurve.generated.h>
#include <ObjectSerialization/StructRecord.h>

// 시간과, 시간에 따라 변하는 값의 모양을 정하는 노드를 시험한다(Docs/Design/ControlRig 10.8절).
using namespace rocks;
using namespace rocks::rig_test;

namespace {

using Type = RigValueType;

constexpr StringView TimeNodes[] = {"Rig.DeltaSeconds", "Rig.WorldSeconds", "Rig.Math.Ease",
                                    "Rig.EvaluateCurve"};

struct EaseCase {
    static constexpr double Values[4] = {0.15, 0.4, 0.8, 0.95};

    RigEaseType type;
    // Values의 결과다.
    double expected[4];
};

// UE가 쓰는 AHEasing의 원래 식으로 따로 계산한 값이다.
constexpr EaseCase EaseCases[] = {
    {RigEaseType::Linear, {0.15, 0.4, 0.8, 0.95}},
    {RigEaseType::QuadraticIn, {0.0225, 0.16000000000000003, 0.6400000000000001, 0.9025}},
    {RigEaseType::QuadraticOut, {0.2775, 0.6400000000000001, 0.96, 0.9974999999999999}},
    {RigEaseType::QuadraticInOut,
     {0.045, 0.32000000000000006, 0.9199999999999999, 0.9949999999999999}},
    {RigEaseType::CubicIn,
     {0.0033749999999999995, 0.06400000000000002, 0.5120000000000001, 0.8573749999999999}},
    {RigEaseType::CubicOut, {0.3858750000000001, 0.784, 0.992, 0.999875}},
    {RigEaseType::CubicInOut,
     {0.013499999999999998, 0.25600000000000006, 0.968, 0.9994999999999999}},
    {RigEaseType::QuarticIn,
     {0.00050625, 0.025600000000000005, 0.4096000000000001, 0.8145062499999999}},
    {RigEaseType::QuarticOut, {0.4779937500000001, 0.8704000000000001, 0.9984, 0.99999375}},
    {RigEaseType::QuarticInOut, {0.00405, 0.20480000000000004, 0.9872, 0.99995}},
    {RigEaseType::QuinticIn,
     {7.593749999999998e-05, 0.010240000000000003, 0.3276800000000001, 0.7737809374999998}},
    {RigEaseType::QuinticOut, {0.5562946875000001, 0.9222400000000001, 0.99968, 0.9999996875}},
    {RigEaseType::QuinticInOut, {0.0012149999999999997, 0.16384000000000004, 0.99488, 0.999995}},
    {RigEaseType::SineIn,
     {0.027630079602323443, 0.19098300562505255, 0.6909830056250527, 0.921540904272155}},
    {RigEaseType::SineOut,
     {0.2334453638559054, 0.5877852522924731, 0.9510565162951535, 0.996917333733128}},
    {RigEaseType::SineInOut,
     {0.05449673790581605, 0.3454915028125263, 0.9045084971874737, 0.9938441702975689}},
    {RigEaseType::CircularIn,
     {0.011314003335740508, 0.08348486100883201, 0.40000000000000013, 0.6877501000800801}},
    {RigEaseType::CircularOut, {0.5267826876426369, 0.8, 0.9797958971132712, 0.998749217771909}},
    {RigEaseType::CircularInOut,
     {0.02303039929152717, 0.20000000000000007, 0.958257569495584, 0.9974937185533099}},
    {RigEaseType::ExponentialIn,
     {0.0027621358640099515, 0.015625, 0.25000000000000006, 0.7071067811865474}},
    {RigEaseType::ExponentialOut, {0.6464466094067263, 0.9375, 0.99609375, 0.998618932067995}},
    {RigEaseType::ExponentialInOut, {0.00390625, 0.125, 0.9921875, 0.9990234375}},
    {RigEaseType::ElasticIn,
     {0.00021671468216767083, 0.014860258067111767, -0.1469463130731189, 0.36946227827088474}},
    {RigEaseType::ElasticOut,
     {1.3524635034825536, 1.0193135621484342, 1.003160222634277, 0.9988224460114711}},
    {RigEaseType::ElasticInOut,
     {-0.0006110721290634027, -0.07347315653655945, 0.9925698709664441, 0.9991298764412223}},
    {RigEaseType::BackIn,
     {-0.064723574960932, -0.3164226065180614, 0.0417717981660215, 0.7087622582117805}},
    {RigEaseType::BackOut,
     {0.771766924778615, 1.354633909777092, 1.1095570504584946, 1.0076967232520115}},
    {RigEaseType::BackInOut,
     {-0.10785254915624211, 0.02088589908301075, 1.1582113032590307, 1.0149508497187474}},
    {RigEaseType::BounceIn,
     {0.07404432132963912, 0.273000000000001, 0.6975000000000001, 0.98109375}},
    {RigEaseType::BounceOut,
     {0.17015624999999998, 0.8919999999999995, 0.9122437673130204, 0.9730000000000008}},
    {RigEaseType::BounceInOut, {0.04162500000000047, 0.34875000000000006, 0.8634999999999997, 1.0}},
};

// 곡선 노드 하나를 연결한 결과다.
ErrorCode LinkCurve(const RigNodeSettings& settings) noexcept {
    RigScene scene;
    RigTestTables tables(scene.allocator);
    const uint32 node = tables.Node("Rig.EvaluateCurve", Type::Float, settings.View());
    const RigOperand result = tables.Work(Type::Float);
    tables.Event(RigEvent::Forward);
    (void)tables.CallNode(node, tables.Number(0.5), result);
    (void)tables.Emit(RigOpcode::End);
    RigProgram program(scene.allocator);
    return program.Link(tables.View(), EngineRigNodes(), scene.names).Error();
}

// 편집기가 저장하는 것과 같은 길로 곡선을 노드의 속성으로 바꾼다.
struct CurveRecords {
    CurveRecords() noexcept {
        CHECK(env.Ready() && RegisterControlRigTypes(env.modules));
    }

    RigNodeSettings Save(const TangentCurve& curve) noexcept {
        RigCurveProperties properties(env.allocator);
        CHECK(properties.curve.TrySetKeys(curve.Keys()));
        properties.curve.defaultValue = curve.defaultValue;
        properties.curve.preExtrapolation = curve.preExtrapolation;
        properties.curve.postExtrapolation = curve.postExtrapolation;
        auto type =
            env.types.AcquireValueType(GeneratedType<RigCurveProperties>::Id(), TypeKind::Struct);
        CHECK(type);
        if (!type) {
            return RigNodeSettings();
        }

        auto bytes = SaveStructRecord(env.allocator, *env.source, env.source->OwnerAccess(),
                                      type.Value(), &properties);
        CHECK(bytes);
        return bytes ? RigNodeSettings(Move(bytes.Value())) : RigNodeSettings();
    }

    asset_test::AssetEnv env;
};

// 키 하나의 필드 하나를 바꾼 곡선이다. 곡선의 객체로는 만들 수 없는 것을 적는다.
struct RawCurve {
    explicit RawCurve(Allocator& memory) noexcept : allocator(memory) {
    }

    // 시간이 times인 키들이다. 마지막 키에 change를 부른다.
    template <typename Change>
    RigNodeSettings Write(Span<const float> times, Change change) const noexcept {
        Array<Array<uint8>> keys(allocator);
        for (usize index = 0; index < times.Size(); ++index) {
            nodegraph::NodePropertyWriter key(allocator, GeneratedType<TangentCurveKey>::Schema());
            CHECK(key.WriteFloat("time", times[index]));
            if (index + 1 == times.Size()) {
                change(key);
            }

            CHECK(keys.TryPushBack(Take(key)));
        }

        nodegraph::NodePropertyWriter curve(allocator, GeneratedType<TangentCurve>::Schema());
        CHECK(
            curve.WriteRecordArray("keys_", GeneratedType<TangentCurveKey>::Schema(), keys.View()));
        return Wrap(curve);
    }

    RigNodeSettings Wrap(nodegraph::NodePropertyWriter& curve) const noexcept {
        nodegraph::NodePropertyWriter properties(allocator,
                                                 GeneratedType<RigCurveProperties>::Schema());
        const Array<uint8> bytes = Take(curve);
        CHECK(properties.WriteRecord("curve", GeneratedType<TangentCurve>::Schema(), bytes.View()));
        return RigNodeSettings(Take(properties));
    }

    Array<uint8> Take(nodegraph::NodePropertyWriter& writer) const noexcept {
        auto bytes = writer.Finish();
        CHECK(bytes);
        return bytes ? Move(bytes.Value()) : Array<uint8>(allocator);
    }

    Allocator& allocator;
};

// 속성의 writer는 유한하지 않은 수를 적지 않는다. Marker를 적고 그 자리를 바꾼다.
constexpr float Marker = 12345.75f;

RigNodeSettings ReplaceMarker(const RigNodeSettings& settings, float value,
                              Allocator& allocator) noexcept {
    Array<uint8> bytes(allocator);
    CHECK(bytes.TryAppend(settings.View()));
    usize found = 0;
    for (usize index = 0; index + sizeof(float) <= bytes.Size(); ++index) {
        if (platform::MemoryCompare(bytes.Data() + index, &Marker, sizeof(float)) == 0) {
            platform::MemoryCopy(bytes.Data() + index, &value, sizeof(float));
            ++found;
        }
    }

    CHECK(found == 1);
    return RigNodeSettings(Move(bytes));
}

// 노드의 결과가 곡선의 것과 같은지다.
bool MatchesCurve(const TangentCurve& curve, const RigNodeSettings& settings) noexcept {
    RigNodeProbe probe("Rig.EvaluateCurve", Type::Float, settings);
    bool isSame = probe.outputs.Size() == 1;
    for (int32 step = -30; isSame && step <= 50; ++step) {
        const double time = step * 0.0973;
        probe.Input(0).Get<double>() = time;
        const RigExecuteResult result = probe.Run();
        const float expected = curve.Evaluate(static_cast<float>(time));
        isSame = result.isComplete && result.failureCount == 0 &&
                 probe.Output(0).Get<double>() == static_cast<double>(expected);
    }

    return isSame;
}

} // namespace

namespace rocks::rig_test {

Span<const StringView> TimeNodeTests() noexcept {
    return TimeNodes;
}

} // namespace rocks::rig_test

TEST(RigTimeNodes_GiveTheTimesOfTheUpdate) {
    RigNodeProbe elapsed("Rig.DeltaSeconds", Type::Float);
    elapsed.input.deltaSeconds = 0.25;
    elapsed.input.worldSeconds = 12.5;
    CHECK(elapsed.Run().failureCount == 0 && elapsed.Output(0).Get<double>() == 0.25);
    RigNodeProbe world("Rig.WorldSeconds", Type::Float);
    world.input = elapsed.input;
    CHECK(world.Run().failureCount == 0 && world.Output(0).Get<double>() == 12.5);
    world.input.worldSeconds = 13.0;
    CHECK(world.Run().failureCount == 0 && world.Output(0).Get<double>() == 13.0);
}

// 입력이 그대로인 rig를 다시 풀지 않으려면 이 표시가 맞아야 한다.
TEST(RigTimeNodes_NodesThatReadTheWorldAreMarked) {
    constexpr StringView Changing[] = {"Rig.DeltaSeconds", "Rig.WorldSeconds", "Rig.ToWorldSpace",
                                       "Rig.ToRigSpace"};
    uint32 count = 0;
    for (const RegisteredRigNode& node : EngineRigNodes().Nodes()) {
        if (node.type.changesOverTime) {
            ++count;
            bool isKnown = false;
            for (const StringView key : Changing) {
                isKnown = isKnown || key == node.type.key;
            }

            CHECK(isKnown);
        }
    }

    CHECK(count == 4);
}

TEST(RigTimeNodes_EaseMatchesTheReference) {
    static_assert(sizeof(EaseCases) / sizeof(EaseCases[0]) == RigEaseTypeCount);
    RigNodeProbe probe("Rig.Math.Ease", Type::Float);
    CHECK(probe.Input(1).Get<int32>() == static_cast<int32>(RigEaseType::CubicInOut));
    const auto ease = [&probe](RigEaseType type, double value) noexcept {
        probe.Input(0).Get<double>() = value;
        probe.Input(1).Get<int32>() = static_cast<int32>(type);
        CHECK(probe.Run().failureCount == 0);
        return probe.Output(0).Get<double>();
    };
    uint32 number = 0;
    for (const EaseCase& each : EaseCases) {
        CHECK(static_cast<uint32>(each.type) == number++);
        for (uint32 index = 0; index < 4; ++index) {
            const double found = ease(each.type, EaseCase::Values[index]);
            const bool isNear = math::Abs(found - each.expected[index]) < 1.0e-12;
            CHECK(isNear);
            if (!isNear) {
                fprintf(stderr, "  ease %u at %g: %.17g\n", number - 1, EaseCase::Values[index],
                        found);
            }
        }

        CHECK(ease(each.type, 0.0) == 0.0 && ease(each.type, 1.0) == 1.0);
        CHECK(ease(each.type, -3.0) == 0.0 && ease(each.type, 1.0e300) == 1.0);
    }

    for (uint32 type = 3; type < RigEaseTypeCount; type += 3) {
        CHECK(math::Abs(ease(static_cast<RigEaseType>(type), 0.5) - 0.5) < 1.0e-12);
    }
}

TEST(RigTimeNodes_EaseReportsWrongInputs) {
    RigNodeProbe probe("Rig.Math.Ease", Type::Float);
    probe.Input(0).Get<double>() = NotNumber;
    CHECK(IsFailure(probe.Run(), NotFinite, RigElementKey()));
    CHECK(probe.Output(0).Get<double>() == 0.0);
    probe.Input(0).Get<double>() = 0.5;
    for (const int32 type : {-1, static_cast<int32>(RigEaseTypeCount), Lowest, Highest}) {
        probe.Input(1).Get<int32>() = type;
        CHECK(IsFailure(probe.Run(), Invalid, RigElementKey()));
        CHECK(probe.Output(0).Get<double>() == 0.0);
    }
}

TEST(RigTimeNodes_CurveStartsAsAStraightLine) {
    RigNodeProbe probe("Rig.EvaluateCurve", Type::Float);
    const auto at = [&probe](double value) noexcept {
        probe.Input(0).Get<double>() = value;
        CHECK(probe.Run().failureCount == 0);
        return probe.Output(0).Get<double>();
    };
    CHECK(at(0.0) == 0.0 && at(0.25) == 0.25 && at(1.0) == 1.0);
    // 끝의 값을 이어 쓴다. float로 담을 수 없는 시간도 같다.
    CHECK(at(-5.0) == 0.0 && at(5.0) == 1.0 && at(Huge) == 1.0 && at(-Huge) == 0.0);
    probe.Input(0).Get<double>() = NotNumber;
    CHECK(IsFailure(probe.Run(), NotFinite, RigElementKey()));
    CHECK(probe.Output(0).Get<double>() == 0.0);

    SystemAllocator allocator;
    const RigCurveProperties initial(allocator);
    CHECK(initial.curve.KeyCount() == 2 && initial.curve.Evaluate(0.25f) == 0.25f);
}

TEST(RigTimeNodes_CurveMatchesTheSavedCurve) {
    CurveRecords records;
    TangentCurve curve(records.env.allocator);
    // 키가 없으면 0이고, 기본값이 있으면 그 값이다.
    CHECK(MatchesCurve(curve, records.Save(curve)));
    curve.defaultValue = 2.5f;
    CHECK(MatchesCurve(curve, records.Save(curve)));
    // 처음 값과 키가 같고 나머지만 다른 곡선이다.
    CHECK(curve.TryAddKey(0.0f, 0.0f) && curve.TryAddKey(1.0f, 1.0f));
    CHECK(MatchesCurve(curve, records.Save(curve)));
    curve.preExtrapolation = CurveExtrapolation::Linear;
    curve.postExtrapolation = CurveExtrapolation::Cycle;
    CHECK(MatchesCurve(curve, records.Save(curve)));

    RandomStream random(7);
    const auto number = [&random](float low, float high) noexcept {
        return low + (high - low) * static_cast<float>(random.NextDouble01());
    };
    for (uint32 round = 0; round < 40; ++round) {
        TangentCurve drawn(records.env.allocator);
        Array<TangentCurveKey> keys(records.env.allocator);
        const uint32 count = 1 + random.NextUInt32Below(6);
        float time = number(-1.0f, 0.0f);
        for (uint32 index = 0; index < count; ++index) {
            TangentCurveKey key;
            key.time = time;
            key.value = number(-5.0f, 5.0f);
            key.interp = static_cast<CurveInterp>(random.NextUInt32Below(3));
            key.tangentMode = static_cast<CurveTangentMode>(random.NextUInt32Below(3));
            key.tangentWeight = static_cast<CurveTangentWeight>(random.NextUInt32Below(4));
            key.arriveTangent = number(-3.0f, 3.0f);
            key.leaveTangent = number(-3.0f, 3.0f);
            key.arriveTangentWeight = number(0.0f, 1.0f);
            key.leaveTangentWeight = number(0.0f, 1.0f);
            CHECK(keys.TryPushBack(key));
            // 시간이 같은 키도 된다.
            time += random.NextUInt32Below(5) == 0 ? 0.0f : number(0.1f, 1.0f);
        }

        CHECK(drawn.TrySetKeys(keys.View()));
        drawn.preExtrapolation = static_cast<CurveExtrapolation>(random.NextUInt32Below(5));
        drawn.postExtrapolation = static_cast<CurveExtrapolation>(random.NextUInt32Below(5));
        CHECK(MatchesCurve(drawn, records.Save(drawn)));
    }
}

// 노드는 곡선 객체의 검사를 거치지 않는다. 손상된 것은 로드에서 거절한다.
TEST(RigTimeNodes_WrongCurvesAreRefused) {
    SystemAllocator allocator;
    const RawCurve raw(allocator);
    constexpr float Times[] = {0.0f, 1.0f};
    const auto keep = [](nodegraph::NodePropertyWriter&) noexcept {};
    CHECK(LinkCurve(raw.Write(Times, keep)) == ErrorCode::None);
    CHECK(LinkCurve(RigNodeSettings()) == ErrorCode::None);
    constexpr float Backward[] = {1.0f, 0.5f};
    CHECK(LinkCurve(raw.Write(Backward, keep)) != ErrorCode::None);

    // 유한하지 않은 값이 있는 기록은 어느 것이든 거절한다.
    const auto linkMarked = [&](const RigNodeSettings& settings, float value) noexcept {
        return LinkCurve(ReplaceMarker(settings, value, allocator));
    };
    const auto refusesNotFinite = [&](const RigNodeSettings& settings) noexcept {
        return linkMarked(settings, 3.0f) == ErrorCode::None &&
               linkMarked(settings, static_cast<float>(NotNumber)) != ErrorCode::None &&
               linkMarked(settings, __builtin_inff()) != ErrorCode::None &&
               linkMarked(settings, -__builtin_inff()) != ErrorCode::None;
    };
    constexpr float MarkedTimes[] = {0.0f, Marker};
    CHECK(refusesNotFinite(raw.Write(MarkedTimes, keep)));
    for (const StringView field :
         {StringView("value"), StringView("arriveTangent"), StringView("arriveTangentWeight"),
          StringView("leaveTangent"), StringView("leaveTangentWeight")}) {
        CHECK(refusesNotFinite(raw.Write(Times, [&](nodegraph::NodePropertyWriter& key) noexcept {
            CHECK(key.WriteFloat(field, Marker));
        })));
    }

    const auto keyEnum = [&](StringView field, auto value) noexcept {
        return LinkCurve(raw.Write(Times, [&](nodegraph::NodePropertyWriter& key) noexcept {
            CHECK(key.WriteEnum(field, value));
        }));
    };
    CHECK(keyEnum("interp", CurveInterp::Cubic) == ErrorCode::None);
    CHECK(keyEnum("interp", static_cast<CurveInterp>(3)) != ErrorCode::None);
    CHECK(keyEnum("tangentWeight", CurveTangentWeight::Both) == ErrorCode::None);
    CHECK(keyEnum("tangentWeight", static_cast<CurveTangentWeight>(4)) != ErrorCode::None);

    for (const StringView field :
         {StringView("preExtrapolation"), StringView("postExtrapolation")}) {
        const auto write = [&](uint32 value) noexcept {
            nodegraph::NodePropertyWriter curve(allocator, GeneratedType<TangentCurve>::Schema());
            CHECK(curve.WriteEnum(field, static_cast<CurveExtrapolation>(value)));
            return LinkCurve(raw.Wrap(curve));
        };
        CHECK(write(4) == ErrorCode::None && write(5) != ErrorCode::None);
    }

    CurveRecords records;
    TangentCurve curve(allocator);
    curve.defaultValue = Marker;
    CHECK(refusesNotFinite(records.Save(curve)));
}

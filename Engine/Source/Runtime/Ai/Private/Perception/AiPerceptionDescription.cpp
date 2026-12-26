#include <Ai/Perception/AiPerceptionComponent.generated.h>
#include <Ai/Perception/AiPerceptionComponent.h>
#include <Ai/Perception/AiPerceptionSystem.h>
#include <Ai/Perception/AiSense.h>
#include <Ai/Perception/AiSenseConfig.h>
#include <Ai/Perception/AiSenseConfigHearing.h>
#include <Ai/Perception/AiSenseConfigSight.h>
#include <Ai/Perception/AiSenseSight.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <GameplayDebugger/GameplayDebuggerReport.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// 감각과 감각 설정이 게임플레이 디버거에 쓰는 글과 도형이다(Docs/Design/AiRuntime 15.5절, 15.6절).
namespace rocks {

namespace {

constexpr float RangeHalfHeight = 25.0f;
constexpr Color SightRangeColor = Color::Green();
// UE FColorList::NeonPink다.
constexpr Color LoseSightRangeColor(255, 110, 199);
constexpr Color HearingRangeColor = Color::Yellow();

} // namespace

void AiSense::DescribeTo(GameplayDebuggerReport& out) const noexcept {
    out.Line().Text(SenseName());
}

void AiSenseSight::DescribeTo(GameplayDebuggerReport& out) const noexcept {
    const usize inRange = InRangeQueryCount();
    const usize outOfRange = OutOfRangeQueryCount();
    out.Line()
        .Text(SenseName())
        .Text(": ")
        .Value(static_cast<uint64>(TargetCount()))
        .Text(" Targets, ")
        .Value(static_cast<uint64>(inRange + outOfRange))
        .Text(" Queries (InRange: ")
        .Value(static_cast<uint64>(inRange))
        .Text(", OutOfRange: ")
        .Value(static_cast<uint64>(outOfRange))
        .Text(")");
}

void AiPerceptionSystem::DescribeConfigTo(const InstancedStruct<AiSenseConfig>& config,
                                          const AiPerceptionComponent& perception,
                                          GameplayDebuggerReport& out) const noexcept {
    const AiSenseId sense = SenseIdOfConfig(config);
    if (sense == InvalidAiSenseId || senseTypes_[sense].info.describeConfig == nullptr) {
        return;
    }

    senseTypes_[sense].info.describeConfig(config, SenseText(sense), perception, out);
}

void AiSenseConfig::DescribeTo(StringView sense, const AiPerceptionComponent&,
                               GameplayDebuggerReport& out) const noexcept {
    out.Line().Text(sense).Text(": ").Colored(debugColor, "color");
}

void AiSenseConfigSight::DescribeTo(StringView sense, const AiPerceptionComponent& perception,
                                    GameplayDebuggerReport& out) const noexcept {
    // UE UAISenseConfig_Sight::DescribeSelfToGameplayDebugger(AISense.cpp:207).
    out.Line()
        .Text(sense)
        .Text(": ")
        .Colored(debugColor, "color")
        .Text(", sight range: ")
        .Colored(SightRangeColor, sightRadius)
        .Text(", lose range: ")
        .Colored(LoseSightRangeColor, loseSightRadius);

    Vec3d eyes;
    Vec3d forward;
    if (!perception.LocationAndDirection(eyes, forward)) {
        return;
    }

    out.AddCylinder(eyes, loseSightRadius, RangeHalfHeight, LoseSightRangeColor);
    out.AddCylinder(eyes, sightRadius, RangeHalfHeight, SightRangeColor);

    const Vec3d apex = eyes - forward * static_cast<double>(pointOfViewBackwardOffset);
    const double length =
        static_cast<double>(math::Max(sightRadius, loseSightRadius) + pointOfViewBackwardOffset);
    const double nearDistance = static_cast<double>(nearClippingRadius);
    const double angle = math::DegreesToRadians(static_cast<double>(peripheralVisionAngleDegrees));
    const Vec3d left = Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), -angle).RotateVector(forward);
    const Vec3d right = Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), angle).RotateVector(forward);
    for (const Vec3d& direction : {left, forward, right}) {
        out.AddSegment(apex + direction * nearDistance, apex + direction * length, SightRangeColor);
    }

    if (nearClippingRadius > 0.0f) {
        out.AddSegment(apex + left * nearDistance, apex + forward * nearDistance, SightRangeColor);
        out.AddSegment(apex + forward * nearDistance, apex + right * nearDistance, SightRangeColor);
    }
}

void AiSenseConfigHearing::DescribeTo(StringView sense, const AiPerceptionComponent& perception,
                                      GameplayDebuggerReport& out) const noexcept {
    // UE UAISenseConfig_Hearing::DescribeSelfToGameplayDebugger(AISense.cpp:263).
    out.Line()
        .Text(sense)
        .Text(": ")
        .Colored(debugColor, "color")
        .Text(", range: ")
        .Colored(HearingRangeColor, hearingRange);

    const ObjectHandle body = perception.BodyActor();
    if (!perception.HasWorld()) {
        return;
    }

    const auto location = perception.GetWorld().With<Actor>(
        body, [](Actor& actor) noexcept { return actor.ActorLocation(); });
    if (location) {
        out.AddCylinder(location.Value(), hearingRange, RangeHalfHeight, HearingRangeColor);
    }
}

} // namespace rocks

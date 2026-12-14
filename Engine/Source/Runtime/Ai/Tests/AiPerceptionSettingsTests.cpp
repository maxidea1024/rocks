#include <Ai/AiPerceptionDefaults.h>
#include <Ai/AiSettings.generated.h>
#include <Ai/AiSettings.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// AI 설정의 perception 값 시험이다(Docs/Design/AiRuntime 9.7절, AI5a).
namespace rocks::ai_perception_settings_tests_file {

// 9.7절: 기본값은 AiPerceptionDefaults(UE 기본)이고, 비유한·음수·0 trace·0 중요도 상한은 거부한다.
TEST(AiSettings_PerceptionValidate) {
    const AiSettings settings;
    CHECK(settings.forgetStaleActors == AiPerceptionDefaults::ForgetStaleActors);
    CHECK(settings.defaultSightCollisionChannel == CollisionChannel::Visibility);
    CHECK(settings.perceptionAgingRate == AiPerceptionDefaults::PerceptionAgingRate);
    CHECK(settings.hearingSpeedOfSoundSq == 0.0f);
    CHECK(settings.sightMaxTracesPerTick == AiPerceptionDefaults::SightMaxTracesPerTick);
    CHECK(settings.sightMinQueriesPerTimeSliceCheck ==
          AiPerceptionDefaults::SightMinQueriesPerTimeSliceCheck);
    CHECK(settings.sightMaxTimeSlicePerTick == AiPerceptionDefaults::SightMaxTimeSlicePerTick);
    CHECK(settings.sightHighImportanceQueryDistanceThreshold ==
          AiPerceptionDefaults::SightHighImportanceQueryDistanceThreshold);
    CHECK(settings.sightMaxQueryImportance == AiPerceptionDefaults::SightMaxQueryImportance);
    CHECK(settings.sightLimitQueryImportance == AiPerceptionDefaults::SightLimitQueryImportance);
    CHECK(AiSettings::Validate(settings));

    AiSettings negativeAging;
    negativeAging.perceptionAgingRate = -1.0f;
    CHECK(AiSettings::Validate(negativeAging).Error() == ErrorCode::InvalidArgument);

    AiSettings nanSpeed;
    nanSpeed.hearingSpeedOfSoundSq = platform::PlatformMath::QuietNaN<float>();
    CHECK(AiSettings::Validate(nanSpeed).Error() == ErrorCode::InvalidArgument);

    AiSettings noTraces;
    noTraces.sightMaxTracesPerTick = 0;
    CHECK(AiSettings::Validate(noTraces).Error() == ErrorCode::InvalidArgument);

    AiSettings noQueries;
    noQueries.sightMinQueriesPerTimeSliceCheck = 0;
    CHECK(AiSettings::Validate(noQueries).Error() == ErrorCode::InvalidArgument);

    AiSettings noImportance;
    noImportance.sightMaxQueryImportance = 0.0f;
    CHECK(AiSettings::Validate(noImportance).Error() == ErrorCode::InvalidArgument);

    AiSettings zeroAging;
    zeroAging.perceptionAgingRate = 0.0f;
    CHECK(AiSettings::Validate(zeroAging));
}

} // namespace rocks::ai_perception_settings_tests_file

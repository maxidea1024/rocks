#include "GameFeatureGameScene.h"

#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 기능 상태 기계의 할당 실패 시험이다(Docs/Design/ModularGameplay 6.4절): 요청은 아무것도 바꾸지
// 않고 실패하고, 가는 도중의 실패는 답 하나로 끝나며, 끄기는 할당 없이 된다.
using namespace rocks;

namespace game_feature_memory_tests_file {

using game_feature_test::FeatureGame;
using State = GameFeatureState;

namespace {

// 켜는 데 드는 프레임보다 넉넉하다.
constexpr uint32 RoundFrames = 8;
// 이만큼 돌아도 실패 자리가 끝나지 않으면 잘못이다.
constexpr uint64 MaxAttempts = 2000;

// 한 프레임에 기능과 에셋이 하는 일만 한다(다른 하위 시스템의 할당을 빼고 센다).
void StepSubsystems(FeatureGame& game) noexcept {
    game.engine->GetSubsystem<EngineAssetsSubsystem>()->OnFrameBegin(*game.engine);
    game.features->OnFrameBegin(*game.engine);
}

} // namespace

TEST(GameFeatureMemory_RequestFailsWithoutChanges) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    FeatureGame game("requestmemory");
    REQUIRE(game.Add("Fish", "Dock") != nullptr);
    REQUIRE(game.Add("Dock") != nullptr);
    REQUIRE(game.Start({.allocator = &allocator}));
    GameFeatureCallback done = game.log.Answer("up");
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt < MaxAttempts; ++attempt) {
        allocator.FailOnAttempt(attempt);
        auto asked = game.features->SetTargetState("Fish", State::Active, Move(done));
        allocator.DisableFailure();
        if (asked) {
            break;
        }

        ++failures;
        CHECK(asked.Error() == ErrorCode::OutOfMemory);
        CHECK(static_cast<bool>(done));
        CHECK(game.features->At(1).wanted == State::Installed);
    }

    CHECK(failures != 0 && !static_cast<bool>(done));
    REQUIRE(game.Frame(RoundFrames));
    CHECK(game.features->IsActive("Fish") && game.log.Text().EndsWith("up:ok"));
}

// 켜는 길의 할당을 하나씩 실패시킨다: 켜지거나 오류로 끝나고, 답은 한 번이고, 그 뒤 끝까지
// 내려간다.
TEST(GameFeatureMemory_EveryStepSurvives) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    constexpr uint64 Assets[] = {2};
    FeatureGame game("stepmemory");
    REQUIRE(game.Add("Fish", "Dock", "ab") != nullptr);
    REQUIRE(game.Add("Dock") != nullptr);
    REQUIRE(game.Bundle("Fish", "Client", Assets));
    REQUIRE(game.Start({.allocator = &allocator}));
    uint32 answers = 0;
    ErrorCode answered = ErrorCode::None;
    uint64 failures = 0;
    bool finished = false;
    for (uint64 attempt = 1; attempt < MaxAttempts && !finished; ++attempt) {
        answers = 0;
        auto done = GameFeatureCallback::TryCreate(
            game.disk.env.allocator, [&answers, &answered](Result<void> result) noexcept {
                ++answers;
                answered = result ? ErrorCode::None : result.Error();
            });
        REQUIRE(done);
        REQUIRE(game.features->SetTargetState("Fish", State::Active, Move(done.Value())));
        allocator.FailOnAttempt(attempt);
        for (uint32 frame = 0; frame < RoundFrames; ++frame) {
            StepSubsystems(game);
        }

        finished = allocator.Attempts() < attempt;
        allocator.DisableFailure();
        for (uint32 frame = 0; frame < RoundFrames && answers == 0; ++frame) {
            StepSubsystems(game);
        }

        CHECK(answers == 1);
        CHECK(game.features->IsActive("Fish") == (answered == ErrorCode::None));
        if (answered != ErrorCode::None) {
            ++failures;
            CHECK(!game.features->LastError("Fish").IsEmpty());
        }

        // 끄는 길은 할당이 모두 실패해도 된다.
        REQUIRE(game.features->SetTargetState("Fish", State::Installed));
        allocator.FailFromAttempt(1);
        game.features->OnFrameBegin(*game.engine);
        allocator.DisableFailure();
        REQUIRE(game.IsAt("Fish", State::Installed) && game.IsAt("Dock", State::Installed));
        StepSubsystems(game);
        game.log.Clear();
    }

    CHECK(finished && failures != 0);
}

} // namespace game_feature_memory_tests_file

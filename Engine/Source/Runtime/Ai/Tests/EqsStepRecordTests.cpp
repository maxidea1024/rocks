#include "AiVariablesTestSupport.h"
#include "EqsRecordTestSupport.h"

#include <Ai/Eqs/EnvQueryRequest.h>
#include <TestSupport/Test.h>

// 질의의 단계마다 남기는 기록의 시험이다(Docs/Design/AiRuntime 16.2.3절).
namespace rocks::eqs_test::step_record_file {

namespace {

const Vec3d FourPoints[] = {Vec3d(100.0, 0.0, 0.0), Vec3d(200.0, 0.0, 0.0), Vec3d(300.0, 0.0, 0.0),
                            Vec3d(400.0, 0.0, 0.0)};
const float RankValues[] = {10.0f, 30.0f, 20.0f, 0.0f};
// 아무 item도 지나지 못하는 하한이다.
constexpr float Unreachable = 100.0f;
// 시계를 읽을 때마다 가는 시간과, 그 둘 사이의 한도다(초). item을 하나 볼 때마다 시계를 한 번
// 읽으므로 조각마다 item 하나를 본다. 한 칸보다 짧으면 하나도 보지 못하고 시험이 끝난다.
constexpr double SliceStep = 0.001;
constexpr double SliceLimit = 0.0015;
// 끝나지 않는 질의를 막는 상한이다.
constexpr uint32 MaxSlices = 100;

Span<const Vec3d> Points() noexcept {
    return Span<const Vec3d>(FourPoints);
}

Span<const float> Ranks() noexcept {
    return Span<const float>(RankValues);
}

using Records = Array<SharedPtr<const EnvQueryRecord>>;

struct StepScene : RecordScene {
    // 값이 lowest보다 작은 item을 거르는 시험을 더한다.
    bool AddGate(ObjectHandle query, float lowest) noexcept {
        auto* const test = AddTest(query, EnvTestPurpose::Filter, Ranks());
        if (test == nullptr) {
            return false;
        }

        test->filterType = EnvTestFilterType::Minimum;
        test->floatValueMin.defaultValue = lowest;
        return true;
    }

    SharedPtr<EnvQueryInstance> Prepare(ObjectHandle query, EnvQueryRunMode mode) noexcept {
        const EnvQueryRequest request(world.allocator, Build(query), owner);
        return world.Manager().PrepareQueryInstance(request, mode);
    }

    // 끝까지 돌리며 단계의 기록을 모은다. 돌린 횟수를 준다.
    uint32 Run(EnvQueryInstance& query, double limit, Records& steps) noexcept {
        uint32 slices = 0;
        while (!query.IsFinished() && slices < MaxSlices) {
            query.ExecuteOneStep(limit);
            ++slices;
            if (auto record = query.TakeRecord()) {
                CHECK(steps.TryPushBack(Move(record)));
            }

            CHECK(!query.TakeRecord());
        }

        CHECK(query.IsFinished());
        return slices;
    }
};

} // namespace

// 생성기와 시험이 끝날 때마다 하나씩이다. 마지막 것은 점수 차례다.
TEST(EqsSteps_RecordsTheGeneratorAndEachTest) {
    StepScene s;
    REQUIRE(s.ready);
    const ObjectHandle query = s.Query(520, "Cover", Points());
    REQUIRE(s.AddTest(query, EnvTestPurpose::Score, Ranks()) != nullptr);
    REQUIRE(s.AddGate(query, 5.0f));
    const auto instance = s.Prepare(query, EnvQueryRunMode::AllMatching);
    REQUIRE(instance);
    instance->RecordSteps();
    Records steps(s.world.allocator);
    CHECK(s.Run(*instance, EnvQueryUnlimitedStepTime, steps) == 3);
    REQUIRE(steps.Size() == 3);

    const EnvQueryRecord& generated = *steps[0];
    CHECK(generated.testsRun == 0 && generated.TestCount() == 2);
    CHECK(generated.validCount == 4 && generated.items.Size() == 4);
    for (usize item = 0; item < 4; ++item) {
        CHECK(s.ItemX(generated, item) == FourPoints[item].x);
        CHECK(generated.items[item].score == 0.0f);
    }

    CHECK(steps[1]->testsRun == 1 && !steps[1]->singleResult);
    CHECK(steps[1]->items.Size() == 4);
    const EnvQueryRecord& last = *steps[2];
    CHECK(last.testsRun == 2 && last.validCount == 3 && last.items.Size() == 4);
    CHECK(s.ItemX(last, 0) == 200.0 && s.ItemX(last, 1) == 300.0);
    CHECK(s.ItemX(last, 2) == 100.0 && s.ItemX(last, 3) == 400.0);
    CHECK(last.owner == s.owner && last.queryId == instance->queryId);
}

// 끝나기 전에는 고른 item이 없다.
TEST(EqsSteps_PicksOnlyAtTheEnd) {
    StepScene s;
    REQUIRE(s.ready);
    const ObjectHandle query = s.Query(521, "Cover", Points());
    REQUIRE(s.AddTest(query, EnvTestPurpose::Score, Ranks()) != nullptr);
    const auto instance = s.Prepare(query, EnvQueryRunMode::SingleResult);
    REQUIRE(instance);
    instance->RecordSteps();
    Records steps(s.world.allocator);
    (void)s.Run(*instance, EnvQueryUnlimitedStepTime, steps);
    REQUIRE(steps.Size() == 2);
    CHECK(!steps[0]->singleResult && steps[1]->singleResult);
    CHECK(steps[1]->testsRun == 1 && steps[1]->items.Size() == 4);
    CHECK(s.ItemX(*steps[1], 0) == 200.0);
}

// 시험이 없는 질의는 생성기의 단계가 마지막이다.
TEST(EqsSteps_RecordsAQueryWithoutTests) {
    StepScene s;
    REQUIRE(s.ready);
    const auto instance = s.Prepare(s.Query(522, "Cover", Points()), EnvQueryRunMode::AllMatching);
    REQUIRE(instance);
    instance->RecordSteps();
    Records steps(s.world.allocator);
    (void)s.Run(*instance, EnvQueryUnlimitedStepTime, steps);
    REQUIRE(steps.Size() == 1);
    CHECK(steps[0]->testsRun == 0 && steps[0]->validCount == 4);
}

// item을 내지 못한 option의 단계도 남는다.
TEST(EqsSteps_KeepsStepsOfAFailedOption) {
    StepScene s;
    REQUIRE(s.ready);
    const ObjectHandle query = s.Query(523, "Cover", Points());
    REQUIRE(s.AddGate(query, Unreachable));
    s.option = s.scene.AddOption(query, s.scene.Points(query, Points()));
    REQUIRE(s.AddGate(query, 5.0f));
    const auto instance = s.Prepare(query, EnvQueryRunMode::AllMatching);
    REQUIRE(instance);
    instance->RecordSteps();
    Records steps(s.world.allocator);
    (void)s.Run(*instance, EnvQueryUnlimitedStepTime, steps);
    REQUIRE(steps.Size() == 4);
    const usize options[] = {0, 0, 1, 1};
    const usize tests[] = {0, 1, 0, 1};
    const usize valid[] = {4, 0, 4, 3};
    for (usize step = 0; step < 4; ++step) {
        CHECK(steps[step]->option == options[step]);
        CHECK(steps[step]->testsRun == tests[step]);
        CHECK(steps[step]->validCount == valid[step]);
        CHECK(steps[step]->items.Size() == 4);
    }
}

// 시간이 모자라 여러 번에 나눠 돈 시험은 끝났을 때 한 번만 남는다.
TEST(EqsSteps_SkipsUnfinishedSteps) {
    StepScene s;
    REQUIRE(s.ready);
    const ObjectHandle query = s.Query(524, "Cover", Points());
    REQUIRE(s.AddTest(query, EnvTestPurpose::Score, Ranks()) != nullptr);
    const auto instance = s.Prepare(query, EnvQueryRunMode::AllMatching);
    REQUIRE(instance);
    instance->RecordSteps();
    ResetClock(SliceStep);
    Records steps(s.world.allocator);
    CHECK(s.Run(*instance, SliceLimit, steps) > 2);
    ResetClock(0.0);
    REQUIRE(steps.Size() == 2);
    CHECK(steps[0]->testsRun == 0 && steps[1]->testsRun == 1);
    CHECK(steps[1]->validCount == 4 && s.ItemX(*steps[1], 0) == 200.0);
}

// 켠 질의는 디버거의 기록 설정과 관계없이 남고, 디버거의 목록에는 들지 않는다. 켜지 않은 질의는
// 끝나기 전에 남지 않는다.
TEST(EqsSteps_IgnoresTheDebuggerSetting) {
    test::AiVariables variables;
    REQUIRE(variables.Run("ai.eqs.recorded_queries 0"));
    StepScene s;
    REQUIRE(s.ready);
    const ObjectHandle query = s.Query(525, "Cover", Points());
    REQUIRE(s.AddTest(query, EnvTestPurpose::Score, Ranks()) != nullptr);
    const auto recorded = s.Prepare(query, EnvQueryRunMode::AllMatching);
    REQUIRE(recorded);
    recorded->RecordSteps();
    Records steps(s.world.allocator);
    (void)s.Run(*recorded, EnvQueryUnlimitedStepTime, steps);
    CHECK(steps.Size() == 2);
    CHECK(s.RecordsOf(s.owner).IsEmpty());

    REQUIRE(variables.Run("ai.eqs.recorded_queries 8"));
    const auto plain = s.Prepare(query, EnvQueryRunMode::AllMatching);
    REQUIRE(plain);
    plain->ExecuteOneStep(EnvQueryUnlimitedStepTime);
    REQUIRE(!plain->IsFinished());
    CHECK(!plain->TakeRecord());
}

} // namespace rocks::eqs_test::step_record_file

#include <Ai/Tests/EqsTestSupport.h>

#include <Ai/DataProviders/AiDataProviderQueryParams.generated.h>
#include <Ai/DataProviders/AiDataProviderQueryParams.h>
#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.generated.h>
#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.h>
#include <Ai/Eqs/Contexts/EnvQueryContextRegistry.h>
#include <Ai/Eqs/EnvQueryContextData.h>
#include <Ai/Eqs/EnvQueryRecord.h>
#include <AiTestFixtures/TestEqsContext.generated.h>
#include <AiTestFixtures/TestEqsContext.h>
#include <Core/Math/RandomStream.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Controller.generated.h>
#include <TestSupport/Test.h>

// EQS 실행·manager 시험이다(Docs/Design/AiRuntime 11.17절, AI8a1). 기대값은 UE 식(EnvQueryInstance·
// EnvQueryTest::NormalizeItemScores·EnvQueryManager::Tick)으로 손계산한 golden이다.
namespace rocks::eqs_test::execution_file {

namespace {

constexpr const char* GenerationWarning =
    "Query {Query} is over generation time warning. {Seconds} second (limit is {Limit} second)";
constexpr const char* FinishedWarning =
    "Query {Query} has finished in {Milliseconds} ms, exceeding the configured limit of {Limit} "
    "ms. Execution details: {Details}";
constexpr const char* HandlingWarning =
    "FinishDelegate for EQS query {Query} took {Seconds} seconds and is over handling time limit "
    "warning of {Limit}.";
constexpr const char* CountWarning =
    "The number of EQS queries ({Count}) has reached the warning threshold ({Threshold}).  Logging "
    "queries.";
constexpr const char* MissingParam = "Query [{Query}] has no parameter {Param}; using zero";
constexpr const char* BoolRangeError =
    "Filtering Type set to 'Range' for boolean test.  Will consider test as failed in all cases.";
constexpr const char* InvalidVectors =
    "PrepareContext found {Count} invalid vectors from context {Context}";
constexpr const char* ControllerQuerier =
    "Using Controller as query's owner is dangerous since Controller's location is usually not "
    "what you expect it to be!";
constexpr const char* NotRunning = "EQS manager is not running; the query is not started";
constexpr const char* MissingContextValues =
    "Query [{Query}] is missing values for context [{Context}], skipping test {Option}:{Test} "
    "[{TestName}]";

const Vec3d FourPoints[] = {Vec3d(100.0, 0.0, 0.0), Vec3d(200.0, 0.0, 0.0), Vec3d(300.0, 0.0, 0.0),
                            Vec3d(400.0, 0.0, 0.0)};
const float RankValues[] = {10.0f, 30.0f, 20.0f, 0.0f};
// RandomBest 시험의 seed 수다.
constexpr uint64 RandomSeedCount = 16;

// --- 시험 context(TestEqsContext) ---

struct ContextProbe {
    int32 provides = 0;
    bool empty = false;
    // 값을 내기 전에 안에서 Querier context를 준비한다(캐시 중첩 준비).
    bool nested = false;
};

ContextProbe& Probe() noexcept {
    static ContextProbe probe;
    return probe;
}

class TestEqsContextRuntime final : public EnvQueryRuntimeContext {
public:
    void ProvideContext(EnvQueryInstance& query, EnvQueryContextData& out) const noexcept override {
        ++Probe().provides;
        if (Probe().nested) {
            Array<Vec3d> inner(query.ScratchAllocator());
            (void)query.PrepareContext(TypeIdOf<EnvQueryContextQuerier>(), inner);
        }

        if (Probe().empty) {
            return;
        }

        const Vec3d centers[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(0.0, 1000.0, 0.0)};
        (void)EnvQueryItemTypePoint::SetContextHelper(out, Span<const Vec3d>(centers, 2));
    }
};

Result<UniquePtr<EnvQueryRuntimeContext>> MakeTestEqsContext(Allocator& allocator) noexcept {
    auto made = UniquePtr<TestEqsContextRuntime>::TryMake(allocator);
    if (!made) {
        return Result<UniquePtr<EnvQueryRuntimeContext>>::Failure(made.Error());
    }

    return Result<UniquePtr<EnvQueryRuntimeContext>>::Success(
        UniquePtr<EnvQueryRuntimeContext>(Move(made.Value())));
}

// 시험 동안 시험 context를 전역 표에 넣는다(실패해도 끝에 뺀다).
struct ContextRegistration {
    ContextRegistration() noexcept
        : registered(RegisterEnvQueryContext(GeneratedType<ai_fixture::TestEqsContext>::Id(),
                                             &MakeTestEqsContext)
                         .IsOk()) {
    }

    ~ContextRegistration() {
        if (registered) {
            (void)UnregisterEnvQueryContext(GeneratedType<ai_fixture::TestEqsContext>::Id());
        }
    }

    bool registered = false;
};

// --- 질의 만들기 ---

struct Basic {
    ObjectHandle query;
    ObjectHandle generator;
    ObjectHandle option;
    ObjectHandle test;
};

// 네 점 생성기와 값 시험 하나(values가 비면 시험 없음)의 질의다.
Basic MakeBasic(EqsScene& scene, uint64 id, EnvTestPurpose purpose,
                Span<const float> values) noexcept {
    Basic made;
    made.query = scene.Query(id);
    made.generator = scene.Points(made.query, Span<const Vec3d>(FourPoints, 4));
    made.option = scene.AddOption(made.query, made.generator);
    if (!values.IsEmpty()) {
        made.test = scene.AddTest(made.query, made.option, purpose, values);
    }

    return made;
}

// x 위치 item의 점수다(없으면 -1).
float ScoreAt(EqsWorld& world, const EnvQueryResult& result, double x) noexcept {
    for (usize index = 0; index < result.items.Size(); ++index) {
        if (ItemAt(world, result, index).x == x) {
            return result.items[index].score;
        }
    }

    return -1.0f;
}

struct FinishLog {
    static constexpr usize MaxRecords = 8;
    int32 ids[MaxRecords] = {};
    EnvQueryStatus statuses[MaxRecords] = {};
    usize count = 0;

    void Add(const SharedPtr<EnvQueryResult>& result) noexcept {
        if (count < MaxRecords) {
            ids[count] = result->queryId;
            statuses[count] = result->Status();
            ++count;
        }
    }

    EnvQueryFinishedDelegate Delegate() noexcept {
        return EnvQueryFinishedDelegate::CreateLambda(
            [this](const SharedPtr<EnvQueryResult>& result) noexcept { Add(result); });
    }
};

struct Setup {
    Setup() noexcept {
        ResetClock(0.0);
        ready = scene.registered && world.Start().IsOk();
        if (ready) {
            owner = world.ActorAt(Vec3d(0.0, 0.0, 0.0));
            world.Current().GetSubsystem<AiSystem>()->SetRandomSeed(AiSystem::DefaultAiRandomSeed);
        }
    }

    SharedPtr<const EnvQueryTemplate> Build(ObjectHandle query) noexcept {
        auto built = scene.BuildQuery(query);
        return built ? built.Value() : SharedPtr<const EnvQueryTemplate>();
    }

    SharedPtr<EnvQueryResult> Run(ObjectHandle query, EnvQueryRunMode mode) noexcept {
        return world.RunInstant(Build(query), owner, mode);
    }

    ai_bt_test::TreeLogs logs;
    LogInstallScope installed{logs.logs};
    EqsScene scene;
    EqsWorld world;
    ObjectHandle owner;
    bool ready = false;
};

} // namespace

TEST(Eqs_AllMatchingScores) {
    Setup setup;
    REQUIRE(setup.ready);
    const Basic made =
        MakeBasic(setup.scene, 1, EnvTestPurpose::Score, Span<const float>(RankValues, 4));
    auto result = setup.Run(made.query, EnvQueryRunMode::AllMatching);
    REQUIRE(result);
    REQUIRE(result->IsSuccessful());
    REQUIRE(result->items.Size() == 4);
    // 점수 v/30: P1 1, P2 0.667, P0 0.333, P3 0 — 큰 것부터.
    const double expectedX[] = {200.0, 300.0, 100.0, 400.0};
    const float expectedScore[] = {1.0f, 2.0f / 3.0f, 1.0f / 3.0f, 0.0f};
    for (usize index = 0; index < 4; ++index) {
        CHECK(ItemAt(setup.world, *result, index).x == expectedX[index]);
        CHECK(Near(result->items[index].score, expectedScore[index]));
    }
}

TEST(Eqs_FilterKeepsLaterItemFirstOnTies) {
    Setup setup;
    REQUIRE(setup.ready);
    const Basic made =
        MakeBasic(setup.scene, 2, EnvTestPurpose::Filter, Span<const float>(RankValues, 4));
    setup.scene.TestData(made.test)->floatValueMin.defaultValue = 5.0f;
    setup.scene.TestData(made.test)->floatValueMax.defaultValue = 25.0f;
    auto result = setup.Run(made.query, EnvQueryRunMode::AllMatching);
    REQUIRE(result);
    REQUIRE(result->items.Size() == 2);
    // 점수가 같으면(0) 나중에 만든 item이 앞이다(UE TGreater).
    CHECK(ItemAt(setup.world, *result, 0).x == 300.0);
    CHECK(ItemAt(setup.world, *result, 1).x == 100.0);
    CHECK(result->items[0].score == 0.0f);
}

TEST(Eqs_SingleResultFinalFilter) {
    Setup setup;
    REQUIRE(setup.ready);
    const Basic made =
        MakeBasic(setup.scene, 3, EnvTestPurpose::Score, Span<const float>(RankValues, 4));
    const float gate[] = {0.0f, 0.0f, 50.0f, 50.0f};
    const ObjectHandle filter = setup.scene.AddTest(made.query, made.option, EnvTestPurpose::Filter,
                                                    Span<const float>(gate, 4));
    setup.scene.TestData(filter)->filterType = EnvTestFilterType::Minimum;
    setup.scene.TestData(filter)->floatValueMin.defaultValue = 1.0f;
    auto result = setup.Run(made.query, EnvQueryRunMode::SingleResult);
    REQUIRE(result);
    REQUIRE(result->IsSuccessful());
    REQUIRE(result->items.Size() == 1);
    // 점수 순(P1, P2, P0, P3)으로 마지막 거름을 돌아 처음 통과한 P2다.
    CHECK(ItemAt(setup.world, *result, 0).x == 300.0);
    CHECK(Near(result->items[0].score, 2.0f / 3.0f));

    // 거름이 없으면 정렬 뒤 0번이다.
    const Basic plain =
        MakeBasic(setup.scene, 4, EnvTestPurpose::Score, Span<const float>(RankValues, 4));
    auto best = setup.Run(plain.query, EnvQueryRunMode::SingleResult);
    REQUIRE(best);
    REQUIRE(best->items.Size() == 1);
    CHECK(ItemAt(setup.world, *best, 0).x == 200.0);
}

TEST(Eqs_RandomBestPicks) {
    Setup setup;
    REQUIRE(setup.ready);
    const float close[] = {30.0f, 28.0f, 0.0f, 10.0f};
    const Basic made =
        MakeBasic(setup.scene, 5, EnvTestPurpose::Score, Span<const float>(close, 4));
    // 25%: 점수 1·0.933이 0.75 이상 — 두 개 중 AiSystem 난수로 고른다. seed 여럿에서 두 item이
    // 모두 나오고 고른 것이 같은 seed의 난수와 맞는다.
    const SharedPtr<const EnvQueryTemplate> query = setup.Build(made.query);
    auto* system = setup.world.Current().GetSubsystem<AiSystem>();
    REQUIRE(system != nullptr);
    bool sawFirst = false;
    bool sawSecond = false;
    for (uint64 seed = 1; seed <= RandomSeedCount; ++seed) {
        system->SetRandomSeed(seed);
        RandomStream expected(seed);
        const uint32 pick = expected.NextUInt32Below(2);
        auto result = setup.world.RunInstant(query, setup.owner, EnvQueryRunMode::RandomBest25Pct);
        REQUIRE(result);
        REQUIRE(result->items.Size() == 1);
        const double x = ItemAt(setup.world, *result, 0).x;
        CHECK(x == (pick == 0 ? 100.0 : 200.0));
        sawFirst = sawFirst || x == 100.0;
        sawSecond = sawSecond || x == 200.0;
    }

    CHECK(sawFirst);
    CHECK(sawSecond);
    // 5%: 0.933 < 0.95라 가장 좋은 하나뿐이다.
    auto narrow = setup.Run(made.query, EnvQueryRunMode::RandomBest5Pct);
    REQUIRE(narrow);
    REQUIRE(narrow->items.Size() == 1);
    CHECK(ItemAt(setup.world, *narrow, 0).x == 100.0);
}

TEST(Eqs_MultipleContextOperators) {
    Setup setup;
    REQUIRE(setup.ready);
    const float first[] = {10.0f, 30.0f};
    const float second[] = {30.0f, 10.0f};
    auto runFilter = [&](uint64 id, EnvTestFilterOperator op) noexcept {
        const Basic made =
            MakeBasic(setup.scene, id, EnvTestPurpose::Filter, Span<const float>(first, 2));
        auto* data = setup.scene.TestData(made.test);
        (void)data->secondValues.TryAppend(Span<const float>(second, 2));
        data->floatValueMin.defaultValue = 5.0f;
        data->floatValueMax.defaultValue = 25.0f;
        data->multipleContextFilterOp = op;
        return setup.Run(made.query, EnvQueryRunMode::AllMatching);
    };

    // 두 item 모두 값 하나가 범위 밖이다: AllPass는 둘 다 실패(질의 실패), AnyPass는 둘 다 통과.
    // P2·P3은 값이 없어 0 — 둘 다 범위 밖이다.
    auto all = runFilter(10, EnvTestFilterOperator::AllPass);
    REQUIRE(all);
    CHECK(all->Status() == EnvQueryStatus::Failed);
    auto any = runFilter(11, EnvTestFilterOperator::AnyPass);
    REQUIRE(any);
    CHECK(any->items.Size() == 2);

    auto runScore = [&](uint64 id, EnvTestScoreOperator op) noexcept {
        const Basic made =
            MakeBasic(setup.scene, id, EnvTestPurpose::Score, Span<const float>(first, 2));
        auto* data = setup.scene.TestData(made.test);
        (void)data->secondValues.TryAppend(Span<const float>(second, 2));
        data->multipleContextScoreOp = op;
        setup.scene.Get<ai_fixture::TestEqsGenerator>(made.generator)->normalization =
            EnvQueryResultNormalization::Unaltered;
        return setup.Run(made.query, EnvQueryRunMode::AllMatching);
    };

    // P0 (10, 30), P1 (30, 10): Min 10·10, Max 30·30, Average 20·20, Multiply 300·300 — 같다.
    // P2·P3은 (0) 하나라 0이다. 정규화(0 기준)는 첫 둘이 1, 나머지 0.
    const EnvTestScoreOperator ops[] = {
        EnvTestScoreOperator::MinScore, EnvTestScoreOperator::MaxScore,
        EnvTestScoreOperator::AverageScore, EnvTestScoreOperator::Multiply};
    for (usize index = 0; index < 4; ++index) {
        auto result = runScore(20 + index, ops[index]);
        REQUIRE(result);
        CHECK(ScoreAt(setup.world, *result, 100.0) == 1.0f);
        CHECK(ScoreAt(setup.world, *result, 200.0) == 1.0f);
        CHECK(ScoreAt(setup.world, *result, 300.0) == 0.0f);
    }
}

TEST(Eqs_ScoreOperatorsDiffer) {
    Setup setup;
    REQUIRE(setup.ready);
    const float first[] = {10.0f, 30.0f};
    const float second[] = {20.0f, 0.0f};
    auto run = [&](uint64 id, EnvTestScoreOperator op) noexcept {
        const Basic made =
            MakeBasic(setup.scene, id, EnvTestPurpose::Score, Span<const float>(first, 2));
        auto* data = setup.scene.TestData(made.test);
        (void)data->secondValues.TryAppend(Span<const float>(second, 2));
        data->multipleContextScoreOp = op;
        setup.scene.Get<ai_fixture::TestEqsGenerator>(made.generator)->normalization =
            EnvQueryResultNormalization::Unaltered;
        return setup.Run(made.query, EnvQueryRunMode::AllMatching);
    };

    // P0 (10, 20), P1 (30, 0).
    auto minimum = run(30, EnvTestScoreOperator::MinScore);     // 10, 0 → 1, 0
    auto maximum = run(31, EnvTestScoreOperator::MaxScore);     // 20, 30 → 0.667, 1
    auto average = run(32, EnvTestScoreOperator::AverageScore); // 15, 15 → 1, 1
    auto product = run(33, EnvTestScoreOperator::Multiply);     // 200, 0 → 1, 0
    REQUIRE((minimum && maximum && average && product));
    CHECK(ScoreAt(setup.world, *minimum, 100.0) == 1.0f);
    CHECK(ScoreAt(setup.world, *minimum, 200.0) == 0.0f);
    CHECK(Near(ScoreAt(setup.world, *maximum, 100.0), 2.0 / 3.0));
    CHECK(ScoreAt(setup.world, *maximum, 200.0) == 1.0f);
    CHECK(ScoreAt(setup.world, *average, 100.0) == 1.0f);
    CHECK(ScoreAt(setup.world, *average, 200.0) == 1.0f);
    CHECK(ScoreAt(setup.world, *product, 100.0) == 1.0f);
    CHECK(ScoreAt(setup.world, *product, 200.0) == 0.0f);
}

TEST(Eqs_BoolTest) {
    Setup setup;
    REQUIRE(setup.ready);
    const float flags[] = {1.0f, 0.0f, 1.0f, 0.0f};
    const Basic made =
        MakeBasic(setup.scene, 40, EnvTestPurpose::FilterAndScore, Span<const float>(flags, 4));
    setup.scene.TestData(made.test)->UseBoolValues();
    auto result = setup.Run(made.query, EnvQueryRunMode::AllMatching);
    REQUIRE(result);
    REQUIRE(result->items.Size() == 2);
    CHECK(ItemAt(setup.world, *result, 0).x == 300.0);
    CHECK(ItemAt(setup.world, *result, 1).x == 100.0);
    CHECK(result->items[0].score == 1.0f);

    // bool 시험의 Range 거르기는 item마다 Error 뒤 실패다.
    const Basic wrong =
        MakeBasic(setup.scene, 41, EnvTestPurpose::FilterAndScore, Span<const float>(flags, 4));
    setup.scene.TestData(wrong.test)->UseBoolValues();
    setup.scene.TestData(wrong.test)->filterType = EnvTestFilterType::Range;
    auto failed = setup.Run(wrong.query, EnvQueryRunMode::AllMatching);
    REQUIRE(failed);
    CHECK(failed->Status() == EnvQueryStatus::Failed);
    CHECK(setup.logs.Count(LogLevel::Error, BoolRangeError) == 4);
}

TEST(Eqs_ForcedItemStates) {
    Setup setup;
    REQUIRE(setup.ready);
    const float values[] = {0.0f, 0.0f, 10.0f};
    const Basic made =
        MakeBasic(setup.scene, 50, EnvTestPurpose::FilterAndScore, Span<const float>(values, 3));
    auto* data = setup.scene.TestData(made.test);
    const int32 forces[] = {1, 2, 0, 2};
    (void)data->forceStates.TryAppend(Span<const int32>(forces, 4));
    data->floatValueMin.defaultValue = 5.0f;
    data->floatValueMax.defaultValue = 25.0f;
    auto result = setup.Run(made.query, EnvQueryRunMode::AllMatching);
    REQUIRE(result);
    REQUIRE(result->items.Size() == 2);
    // P0 강제 통과(건너뛴 값 — 점수 0), P1·P3 강제 실패, P2 통과(10 → 1).
    CHECK(ItemAt(setup.world, *result, 0).x == 300.0);
    CHECK(result->items[0].score == 1.0f);
    CHECK(ItemAt(setup.world, *result, 1).x == 100.0);
    CHECK(result->items[1].score == 0.0f);
}

TEST(Eqs_NormalizeEquations) {
    Setup setup;
    REQUIRE(setup.ready);
    const float values[] = {0.0f, 10.0f, 20.0f};
    struct Case {
        EnvTestScoreEquation equation;
        float factor;
        float expected[3];
    };

    const Case cases[] = {
        {EnvTestScoreEquation::Linear, 1.0f, {0.0f, 0.5f, 1.0f}},
        {EnvTestScoreEquation::Square, 1.0f, {0.0f, 0.25f, 1.0f}},
        {EnvTestScoreEquation::SquareRoot, 1.0f, {0.0f, 0.70710678f, 1.0f}},
        {EnvTestScoreEquation::InverseLinear, 1.0f, {1.0f, 0.5f, 0.0f}},
        {EnvTestScoreEquation::Constant, 1.0f, {0.0f, 1.0f, 1.0f}},
        {EnvTestScoreEquation::Linear, -1.0f, {1.0f, 0.5f, 0.0f}},
        {EnvTestScoreEquation::Linear, 2.0f, {0.0f, 1.0f, 2.0f}},
    };
    uint64 id = 60;
    for (const Case& item : cases) {
        const Basic made =
            MakeBasic(setup.scene, id++, EnvTestPurpose::Score, Span<const float>(values, 3));
        auto* data = setup.scene.TestData(made.test);
        data->scoringEquation = item.equation;
        data->scoringFactor.defaultValue = item.factor;
        setup.scene.Get<ai_fixture::TestEqsGenerator>(made.generator)->normalization =
            EnvQueryResultNormalization::Unaltered;
        auto result = setup.Run(made.query, EnvQueryRunMode::AllMatching);
        REQUIRE(result);
        for (usize index = 0; index < 3; ++index) {
            CHECK(Near(ScoreAt(setup.world, *result, 100.0 * (index + 1)), item.expected[index]));
        }
    }

    // reference 10: 가까울수록 높다(0, 1, 0).
    const Basic reference =
        MakeBasic(setup.scene, id++, EnvTestPurpose::Score, Span<const float>(values, 3));
    setup.scene.TestData(reference.test)->defineReferenceValue = true;
    setup.scene.TestData(reference.test)->referenceValue.defaultValue = 10.0f;
    setup.scene.Get<ai_fixture::TestEqsGenerator>(reference.generator)->normalization =
        EnvQueryResultNormalization::Unaltered;
    auto centered = setup.Run(reference.query, EnvQueryRunMode::AllMatching);
    REQUIRE(centered);
    CHECK(Near(ScoreAt(setup.world, *centered, 100.0), 0.0));
    CHECK(Near(ScoreAt(setup.world, *centered, 200.0), 1.0));
    CHECK(Near(ScoreAt(setup.world, *centered, 300.0), 0.0));

    // 지정 clamp 5–15: (0, 0.5, 1).
    const Basic clamped =
        MakeBasic(setup.scene, id++, EnvTestPurpose::Score, Span<const float>(values, 3));
    auto* clamp = setup.scene.TestData(clamped.test);
    clamp->clampMinType = EnvQueryTestClamping::SpecifiedValue;
    clamp->clampMaxType = EnvQueryTestClamping::SpecifiedValue;
    clamp->scoreClampMin.defaultValue = 5.0f;
    clamp->scoreClampMax.defaultValue = 15.0f;
    setup.scene.Get<ai_fixture::TestEqsGenerator>(clamped.generator)->normalization =
        EnvQueryResultNormalization::Unaltered;
    auto bounded = setup.Run(clamped.query, EnvQueryRunMode::AllMatching);
    REQUIRE(bounded);
    CHECK(Near(ScoreAt(setup.world, *bounded, 100.0), 0.0));
    CHECK(Near(ScoreAt(setup.world, *bounded, 200.0), 0.5));
    CHECK(Near(ScoreAt(setup.world, *bounded, 300.0), 1.0));

    // RelativeToScores: 가장 낮은 item 값이 아래 끝이다(세 점 10, 20, 30 → 0, 0.5, 1). Absolute면
    // 0이 아래 끝이라 1/3, 2/3, 1이다.
    const float shifted[] = {10.0f, 20.0f, 30.0f};
    auto runShifted = [&](EnvQueryNormalizationType type) noexcept {
        const ObjectHandle query = setup.scene.Query(id++);
        const ObjectHandle generator = setup.scene.Points(query, Span<const Vec3d>(FourPoints, 3));
        setup.scene.Get<ai_fixture::TestEqsGenerator>(generator)->normalization =
            EnvQueryResultNormalization::Unaltered;
        const ObjectHandle option = setup.scene.AddOption(query, generator);
        const ObjectHandle test = setup.scene.AddTest(query, option, EnvTestPurpose::Score,
                                                      Span<const float>(shifted, 3));
        setup.scene.TestData(test)->normalizationType = type;
        return setup.Run(query, EnvQueryRunMode::AllMatching);
    };

    auto relative = runShifted(EnvQueryNormalizationType::RelativeToScores);
    auto absolute = runShifted(EnvQueryNormalizationType::Absolute);
    REQUIRE((relative && absolute));
    CHECK(Near(ScoreAt(setup.world, *relative, 100.0), 0.0));
    CHECK(Near(ScoreAt(setup.world, *relative, 200.0), 0.5));
    CHECK(Near(ScoreAt(setup.world, *relative, 300.0), 1.0));
    CHECK(Near(ScoreAt(setup.world, *absolute, 100.0), 1.0 / 3.0));
    CHECK(Near(ScoreAt(setup.world, *absolute, 200.0), 2.0 / 3.0));
    CHECK(Near(ScoreAt(setup.world, *absolute, 300.0), 1.0));
}

TEST(Eqs_ZeroScoresStayZero) {
    Setup setup;
    REQUIRE(setup.ready);
    const float zeros[] = {0.0f, 0.0f, 0.0f, 0.0f};
    const Basic made =
        MakeBasic(setup.scene, 80, EnvTestPurpose::Score, Span<const float>(zeros, 4));
    auto result = setup.Run(made.query, EnvQueryRunMode::AllMatching);
    REQUIRE(result);
    REQUIRE(result->items.Size() == 4);
    for (const EnvQueryItem& item : result->items) {
        CHECK(item.score == 0.0f);
    }
}

TEST(Eqs_OptionFallthroughAndOwnerLost) {
    Setup setup;
    REQUIRE(setup.ready);
    const Basic made =
        MakeBasic(setup.scene, 90, EnvTestPurpose::Filter, Span<const float>(RankValues, 4));
    setup.scene.TestData(made.test)->floatValueMin.defaultValue = 1000.0f;
    setup.scene.TestData(made.test)->floatValueMax.defaultValue = 2000.0f;
    // 첫 option이 다 걸러지면 다음 option이다.
    const ObjectHandle backup = setup.scene.Points(made.query, Span<const Vec3d>(FourPoints, 1));
    REQUIRE(!setup.scene.AddOption(made.query, backup).IsNull());
    auto result = setup.Run(made.query, EnvQueryRunMode::AllMatching);
    REQUIRE(result);
    CHECK(result->IsSuccessful());
    CHECK(result->optionIndex == 1);
    CHECK(result->items.Size() == 1);

    const Basic lonely =
        MakeBasic(setup.scene, 91, EnvTestPurpose::Filter, Span<const float>(RankValues, 4));
    setup.scene.TestData(lonely.test)->floatValueMin.defaultValue = 1000.0f;
    auto failed = setup.Run(lonely.query, EnvQueryRunMode::AllMatching);
    REQUIRE(failed);
    CHECK(failed->Status() == EnvQueryStatus::Failed);
    CHECK(failed->items.IsEmpty());

    // 주인이 없으면 OwnerLost다.
    auto lost = setup.world.RunInstant(setup.Build(made.query), ObjectHandle(),
                                       EnvQueryRunMode::AllMatching);
    REQUIRE(lost);
    CHECK(lost->Status() == EnvQueryStatus::OwnerLost);
}

TEST(Eqs_NamedParams) {
    Setup setup;
    REQUIRE(setup.ready);
    const Basic made =
        MakeBasic(setup.scene, 100, EnvTestPurpose::Filter, Span<const float>(RankValues, 4));
    auto* data = setup.scene.TestData(made.test);
    data->floatValueMin.defaultValue = 0.0f;
    REQUIRE(data->floatValueMax.binding.Emplace<AiDataProviderQueryParams>(
        setup.scene.registry.Types(), setup.scene.env.allocator));
    const Name limit = setup.scene.N("Limit");
    data->floatValueMax.binding.Get<AiDataProviderQueryParams>()->paramName = limit;
    const SharedPtr<const EnvQueryTemplate> query = setup.Build(made.query);
    REQUIRE(query);

    EnvQueryRequest request(setup.world.allocator, query, setup.owner);
    REQUIRE(request.SetFloatParam(limit, 15.0f));
    auto passed = setup.world.Manager().RunInstantQuery(request, EnvQueryRunMode::AllMatching);
    REQUIRE(passed);
    CHECK(passed->items.Size() == 2); // 10과 0
    CHECK(setup.logs.Count(LogLevel::Warning, MissingParam) == 0);

    // 매개변수가 없으면 질의마다 한 번 Warning 뒤 0이다(0만 통과).
    auto missing = setup.world.RunInstant(query, setup.owner, EnvQueryRunMode::AllMatching);
    REQUIRE(missing);
    CHECK(missing->items.Size() == 1);
    CHECK(setup.logs.Count(LogLevel::Warning, MissingParam) == 1);
}

TEST(Eqs_QuerierContext) {
    Setup setup;
    REQUIRE(setup.ready);
    const ObjectHandle query = setup.scene.Query(110);
    const Vec3d offset[] = {Vec3d(1.0, 0.0, 0.0)};
    const ObjectHandle generator = setup.scene.Points(query, Span<const Vec3d>(offset, 1));
    setup.scene.Get<ai_fixture::TestEqsGenerator>(generator)->around =
        TypeIdOf<EnvQueryContextQuerier>();
    REQUIRE(!setup.scene.AddOption(query, generator).IsNull());
    const SharedPtr<const EnvQueryTemplate> made = setup.Build(query);
    REQUIRE(made);

    const ObjectHandle actor = setup.world.ActorAt(Vec3d(10.0, 20.0, 30.0));
    auto around = setup.world.RunInstant(made, actor, EnvQueryRunMode::AllMatching);
    REQUIRE(around);
    REQUIRE(around->items.Size() == 1);
    CHECK(ItemAt(setup.world, *around, 0) == Vec3d(11.0, 20.0, 30.0));

    // Actor가 아닌 주인은 null 값 하나라 위치가 무효다(Warning 뒤 item 없음).
    auto root = setup.world.Current().With<Actor>(
        actor, [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(root);
    auto component = setup.world.RunInstant(made, root.Value(), EnvQueryRunMode::AllMatching);
    REQUIRE(component);
    CHECK(component->Status() == EnvQueryStatus::Failed);
    CHECK(setup.logs.Count(LogLevel::Warning, InvalidVectors) == 1);

    // Controller 주인은 설정이 허락하지 않으면 Warning이다.
    auto controller = setup.world.Current().SpawnActor<AiController>();
    REQUIRE(controller);
    (void)setup.world.RunInstant(made, controller.Value(), EnvQueryRunMode::AllMatching);
    CHECK(setup.logs.Count(LogLevel::Warning, ControllerQuerier) == 1);
    EnvQueryManagerConfig config = setup.world.Manager().Config();
    config.allowControllersAsEqsQuerier = true;
    setup.world.Manager().Configure(config);
    (void)setup.world.RunInstant(made, controller.Value(), EnvQueryRunMode::AllMatching);
    CHECK(setup.logs.Count(LogLevel::Warning, ControllerQuerier) == 1);
}

TEST(Eqs_CustomContextCachedPerQuery) {
    Setup setup;
    REQUIRE(setup.ready);
    const TypeId context = GeneratedType<ai_fixture::TestEqsContext>::Id();
    ContextRegistration registration;
    REQUIRE(registration.registered);
    Probe() = ContextProbe{};

    const ObjectHandle query = setup.scene.Query(120);
    const Vec3d offset[] = {Vec3d(5.0, 0.0, 0.0)};
    const ObjectHandle generator = setup.scene.Points(query, Span<const Vec3d>(offset, 1));
    setup.scene.Get<ai_fixture::TestEqsGenerator>(generator)->around = context;
    const ObjectHandle option = setup.scene.AddOption(query, generator);
    const float values[] = {1.0f, 1.0f};
    const ObjectHandle test =
        setup.scene.AddTest(query, option, EnvTestPurpose::Score, Span<const float>(values, 2));
    setup.scene.TestData(test)->checkedContext = context;
    const SharedPtr<const EnvQueryTemplate> made = setup.Build(query);
    REQUIRE(made);

    auto first = setup.world.RunInstant(made, setup.owner, EnvQueryRunMode::AllMatching);
    REQUIRE(first);
    CHECK(first->items.Size() == 2);
    CHECK(Probe().provides == 1);
    // 질의마다 다시 계산한다(instance 캐시).
    (void)setup.world.RunInstant(made, setup.owner, EnvQueryRunMode::AllMatching);
    CHECK(Probe().provides == 2);

    // 값이 없으면 Info 뒤 생성기가 아무것도 만들지 않는다.
    Probe().empty = true;
    auto empty = setup.world.RunInstant(made, setup.owner, EnvQueryRunMode::AllMatching);
    REQUIRE(empty);
    CHECK(empty->Status() == EnvQueryStatus::Failed);
    CHECK(setup.logs.Count(LogLevel::Info, MissingContextValues) == 1);

    // 값을 내는 동안 안에서 다른 context를 준비해도(캐시가 다시 할당돼도) 값이 맞다.
    Probe().empty = false;
    Probe().nested = true;
    auto nested = setup.world.RunInstant(made, setup.owner, EnvQueryRunMode::AllMatching);
    REQUIRE(nested);
    REQUIRE(nested->items.Size() == 2);
    CHECK(ScoreAt(setup.world, *nested, 5.0) >= 0.0f);
}

TEST(Eqs_ManagerRunAndAbort) {
    Setup setup;
    REQUIRE(setup.ready);
    const Basic made =
        MakeBasic(setup.scene, 130, EnvTestPurpose::Score, Span<const float>(RankValues, 4));
    const SharedPtr<const EnvQueryTemplate> query = setup.Build(made.query);
    EnvQueryManager& manager = setup.world.Manager();
    manager.SetAllowTimeSlicing(false);
    FinishLog log;
    EnvQueryRequest request(setup.world.allocator, query, setup.owner);
    const int32 first = manager.RunQuery(request, EnvQueryRunMode::AllMatching, log.Delegate());
    const int32 second = manager.RunQuery(request, EnvQueryRunMode::AllMatching, log.Delegate());
    CHECK(second == first + 1);
    CHECK(manager.AbortQuery(second));
    REQUIRE(log.count == 1);
    CHECK(log.ids[0] == second);
    CHECK(log.statuses[0] == EnvQueryStatus::Aborted);
    CHECK(!manager.AbortQuery(second));
    CHECK(!manager.AbortQuery(first + 100));
    CHECK(manager.RunningQueryCount() == 2);

    manager.Tick();
    REQUIRE(log.count == 2);
    CHECK(log.ids[1] == first);
    CHECK(log.statuses[1] == EnvQueryStatus::Success);
    CHECK(manager.RunningQueryCount() == 0);
}

TEST(Eqs_ManagerRemoveByQuerier) {
    Setup setup;
    REQUIRE(setup.ready);
    const Basic made =
        MakeBasic(setup.scene, 140, EnvTestPurpose::Score, Span<const float>(RankValues, 4));
    const SharedPtr<const EnvQueryTemplate> query = setup.Build(made.query);
    EnvQueryManager& manager = setup.world.Manager();
    const ObjectHandle other = setup.world.ActorAt(Vec3d(0.0, 0.0, 0.0));
    FinishLog log;
    EnvQueryRequest mine(setup.world.allocator, query, setup.owner);
    EnvQueryRequest theirs(setup.world.allocator, query, other);
    (void)manager.RunQuery(mine, EnvQueryRunMode::AllMatching, log.Delegate());
    (void)manager.RunQuery(mine, EnvQueryRunMode::AllMatching, log.Delegate());
    (void)manager.RunQuery(theirs, EnvQueryRunMode::AllMatching, log.Delegate());
    manager.RemoveAllQueriesByQuerier(setup.owner, true);
    CHECK(log.count == 2);
    manager.SilentlyRemoveAllQueriesByQuerier(other);
    CHECK(log.count == 2);
    CHECK(manager.RunningQueryCount() == 3);
    manager.Tick();
    CHECK(manager.RunningQueryCount() == 0);
    CHECK(log.count == 2);
}

TEST(Eqs_ManagerBreadthAndDepth) {
    Setup setup;
    REQUIRE(setup.ready);
    const Basic twoTests =
        MakeBasic(setup.scene, 150, EnvTestPurpose::Score, Span<const float>(RankValues, 4));
    (void)setup.scene.AddTest(twoTests.query, twoTests.option, EnvTestPurpose::Score,
                              Span<const float>(RankValues, 4));
    const Basic noTests = MakeBasic(setup.scene, 151, EnvTestPurpose::Score, Span<const float>());
    const SharedPtr<const EnvQueryTemplate> slow = setup.Build(twoTests.query);
    const SharedPtr<const EnvQueryTemplate> fast = setup.Build(noTests.query);
    EnvQueryManager& manager = setup.world.Manager();
    manager.SetAllowTimeSlicing(false);

    auto run = [&](bool breadth, FinishLog& log) noexcept {
        EnvQueryManagerConfig config = manager.Config();
        config.testQueriesUsingBreadth = breadth;
        manager.Configure(config);
        EnvQueryRequest slowRequest(setup.world.allocator, slow, setup.owner);
        EnvQueryRequest fastRequest(setup.world.allocator, fast, setup.owner);
        const int32 slowId =
            manager.RunQuery(slowRequest, EnvQueryRunMode::AllMatching, log.Delegate());
        (void)manager.RunQuery(fastRequest, EnvQueryRunMode::AllMatching, log.Delegate());
        manager.Tick();
        return slowId;
    };

    // breadth: 생성 단계를 번갈아 돌아 시험 없는 질의가 먼저 끝난다.
    FinishLog breadth;
    const int32 slowBreadth = run(true, breadth);
    REQUIRE(breadth.count == 2);
    CHECK(breadth.ids[1] == slowBreadth);
    // depth: 한 질의를 끝까지 돌린다.
    FinishLog depth;
    const int32 slowDepth = run(false, depth);
    REQUIRE(depth.count == 2);
    CHECK(depth.ids[0] == slowDepth);
}

TEST(Eqs_ManagerReentrantRun) {
    Setup setup;
    REQUIRE(setup.ready);
    const Basic made =
        MakeBasic(setup.scene, 160, EnvTestPurpose::Score, Span<const float>(RankValues, 4));
    const SharedPtr<const EnvQueryTemplate> query = setup.Build(made.query);
    EnvQueryManager& manager = setup.world.Manager();
    manager.SetAllowTimeSlicing(false);
    EnvQueryRequest request(setup.world.allocator, query, setup.owner);
    FinishLog inner;
    struct Chain {
        EnvQueryManager* manager;
        EnvQueryRequest* request;
        FinishLog* inner;
        int32 started = EnvQueryInvalidId;
    } chain{&manager, &request, &inner};
    (void)manager.RunQuery(
        request, EnvQueryRunMode::AllMatching,
        EnvQueryFinishedDelegate::CreateLambda([&chain](const SharedPtr<EnvQueryResult>&) noexcept {
            chain.started = chain.manager->RunQuery(*chain.request, EnvQueryRunMode::AllMatching,
                                                    chain.inner->Delegate());
        }));
    manager.Tick();
    // delegate 안에서 더한 질의는 다음 Tick부터 돈다.
    CHECK(chain.started != EnvQueryInvalidId);
    CHECK(inner.count == 0);
    CHECK(manager.RunningQueryCount() == 1);
    manager.Tick();
    CHECK(inner.count == 1);
    CHECK(manager.RunningQueryCount() == 0);
}

TEST(Eqs_ManagerTimeSlicing) {
    Setup setup;
    REQUIRE(setup.ready);
    const Basic made =
        MakeBasic(setup.scene, 170, EnvTestPurpose::Score, Span<const float>(RankValues, 4));
    const SharedPtr<const EnvQueryTemplate> query = setup.Build(made.query);
    EnvQueryManager& manager = setup.world.Manager();
    FinishLog log;
    EnvQueryRequest request(setup.world.allocator, query, setup.owner);
    ResetClock(0.004);
    (void)manager.RunQuery(request, EnvQueryRunMode::AllMatching, log.Delegate());
    manager.Tick();
    CHECK(log.count == 0);
    for (int32 tick = 0; tick < 16 && log.count == 0; ++tick) {
        manager.Tick();
    }

    REQUIRE(log.count == 1);
    CHECK(log.statuses[0] == EnvQueryStatus::Success);
}

TEST(Eqs_ManagerTimeRunsOutSkipsItems) {
    Setup setup;
    REQUIRE(setup.ready);
    const Basic made =
        MakeBasic(setup.scene, 180, EnvTestPurpose::Filter, Span<const float>(RankValues, 4));
    setup.scene.TestData(made.test)->floatValueMin.defaultValue = 1000.0f;
    const SharedPtr<const EnvQueryTemplate> query = setup.Build(made.query);
    EnvQueryManager& manager = setup.world.Manager();
    SharedPtr<EnvQueryResult> finished;
    EnvQueryRequest request(setup.world.allocator, query, setup.owner);
    ResetClock(1.0);
    (void)manager.RunQuery(
        request, EnvQueryRunMode::AllMatching,
        EnvQueryFinishedDelegate::CreateLambda(
            [&finished](const SharedPtr<EnvQueryResult>& result) noexcept { finished = result; }));
    for (int32 tick = 0; tick < 8 && !finished; ++tick) {
        manager.Tick();
    }

    // 시간이 item 하나에도 못 미쳐 거름이 item을 하나도 보지 못한 채 끝난다(UE와 같다).
    REQUIRE(finished);
    CHECK(finished->IsSuccessful());
    CHECK(finished->items.Size() == 4);
    CHECK(ItemAt(setup.world, *finished, 0).x == 400.0);
}

TEST(Eqs_ManagerWarnings) {
    Setup setup;
    REQUIRE(setup.ready);
    const Basic made =
        MakeBasic(setup.scene, 190, EnvTestPurpose::Score, Span<const float>(RankValues, 4));
    setup.scene.Get<ai_fixture::TestEqsGenerator>(made.generator)->generationSeconds = 1.0f;
    const SharedPtr<const EnvQueryTemplate> query = setup.Build(made.query);
    EnvQueryManager& manager = setup.world.Manager();
    manager.SetAllowTimeSlicing(false);
    EnvQueryManagerConfig config = manager.Config();
    config.queryCountWarningThreshold = 2;
    manager.Configure(config);
    EnvQueryRequest request(setup.world.allocator, query, setup.owner);
    FinishLog log;
    (void)manager.RunQuery(request, EnvQueryRunMode::AllMatching, log.Delegate());
    (void)manager.RunQuery(
        request, EnvQueryRunMode::AllMatching,
        EnvQueryFinishedDelegate::CreateLambda(
            [](const SharedPtr<EnvQueryResult>&) noexcept { Clock().now += 1.0; }));
    manager.Tick();
    CHECK(log.count == 1);
    CHECK(setup.logs.Count(LogLevel::Warning, CountWarning) == 1);
    CHECK(setup.logs.Count(LogLevel::Warning, GenerationWarning) == 2);
    CHECK(setup.logs.Count(LogLevel::Warning, FinishedWarning) == 2);
    CHECK(setup.logs.Count(LogLevel::Warning, HandlingWarning) == 1);

    // 경고 간격 안에서는 질의 수 경고를 다시 내지 않는다.
    (void)manager.RunQuery(request, EnvQueryRunMode::AllMatching, log.Delegate());
    (void)manager.RunQuery(request, EnvQueryRunMode::AllMatching, log.Delegate());
    manager.Tick();
    CHECK(setup.logs.Count(LogLevel::Warning, CountWarning) == 1);
}

TEST(Eqs_ManagerTemplateCacheAndCleanup) {
    Setup setup;
    REQUIRE(setup.ready);
    const Basic made =
        MakeBasic(setup.scene, 200, EnvTestPurpose::Score, Span<const float>(RankValues, 4));
    EnvQueryManager& manager = setup.world.Manager();
    auto first = manager.AcquireTemplate(setup.scene.registry, setup.scene.access, made.query);
    auto again = manager.AcquireTemplate(setup.scene.registry, setup.scene.access, made.query);
    REQUIRE((first && again));
    CHECK(first.Value().Get() == again.Value().Get());
    manager.ClearTemplateCache();
    auto rebuilt = manager.AcquireTemplate(setup.scene.registry, setup.scene.access, made.query);
    REQUIRE(rebuilt);
    CHECK(rebuilt.Value().Get() != first.Value().Get());

    // 정리는 끝나지 않은 질의를 Failed로 알리고 비운다.
    FinishLog log;
    EnvQueryRequest request(setup.world.allocator, rebuilt.Value(), setup.owner);
    (void)manager.RunQuery(request, EnvQueryRunMode::AllMatching, log.Delegate());
    manager.Deinitialize(setup.world.Current());
    REQUIRE(log.count == 1);
    CHECK(log.statuses[0] == EnvQueryStatus::Failed);
    CHECK(manager.RunningQueryCount() == 0);
}

TEST(Eqs_ManagerAbortInDelegate) {
    Setup setup;
    REQUIRE(setup.ready);
    const Basic twoTests =
        MakeBasic(setup.scene, 210, EnvTestPurpose::Score, Span<const float>(RankValues, 4));
    (void)setup.scene.AddTest(twoTests.query, twoTests.option, EnvTestPurpose::Score,
                              Span<const float>(RankValues, 4));
    const Basic noTests = MakeBasic(setup.scene, 211, EnvTestPurpose::Score, Span<const float>());
    EnvQueryManager& manager = setup.world.Manager();
    manager.SetAllowTimeSlicing(false);
    EnvQueryRequest slowRequest(setup.world.allocator, setup.Build(twoTests.query), setup.owner);
    EnvQueryRequest fastRequest(setup.world.allocator, setup.Build(noTests.query), setup.owner);
    FinishLog log;
    const int32 slow = manager.RunQuery(slowRequest, EnvQueryRunMode::AllMatching, log.Delegate());
    struct Abort {
        EnvQueryManager* manager;
        int32 target;
    } abort{&manager, slow};
    // breadth: 시험 없는 질의가 먼저 끝나고 그 delegate가 앞 번호의 느린 질의를 중단한다.
    (void)manager.RunQuery(
        fastRequest, EnvQueryRunMode::AllMatching,
        EnvQueryFinishedDelegate::CreateLambda([&abort](const SharedPtr<EnvQueryResult>&) noexcept {
            (void)abort.manager->AbortQuery(abort.target);
        }));
    manager.Tick();
    REQUIRE(log.count == 1);
    CHECK(log.ids[0] == slow);
    CHECK(log.statuses[0] == EnvQueryStatus::Aborted);
    CHECK(manager.RunningQueryCount() == 0);
}

TEST(Eqs_ManagerShutdownRejectsQueries) {
    Setup setup;
    REQUIRE(setup.ready);
    const Basic made =
        MakeBasic(setup.scene, 220, EnvTestPurpose::Score, Span<const float>(RankValues, 4));
    EnvQueryManager& manager = setup.world.Manager();
    EnvQueryRequest request(setup.world.allocator, setup.Build(made.query), setup.owner);
    struct Rerun {
        EnvQueryManager* manager;
        EnvQueryRequest* request;
        int32 id = 0;
    } rerun{&manager, &request};
    (void)manager.RunQuery(
        request, EnvQueryRunMode::AllMatching,
        EnvQueryFinishedDelegate::CreateLambda([&rerun](const SharedPtr<EnvQueryResult>&) noexcept {
            rerun.id = rerun.manager->RunQuery(*rerun.request, EnvQueryRunMode::AllMatching,
                                               EnvQueryFinishedDelegate());
        }));
    // 정리 중 delegate가 넣는 질의는 Error 뒤 무효 id다(버려지지 않는다).
    manager.Deinitialize(setup.world.Current());
    CHECK(rerun.id == EnvQueryInvalidId);
    CHECK(manager.RunningQueryCount() == 0);
    CHECK(setup.logs.Count(LogLevel::Error, NotRunning) == 1);
}

TEST(Eqs_DestroyedOwnerIsLost) {
    Setup setup;
    REQUIRE(setup.ready);
    const Basic made =
        MakeBasic(setup.scene, 230, EnvTestPurpose::Score, Span<const float>(RankValues, 4));
    EnvQueryManager& manager = setup.world.Manager();
    const ObjectHandle doomed = setup.world.ActorAt(Vec3d(0.0, 0.0, 0.0));
    EnvQueryRequest request(setup.world.allocator, setup.Build(made.query), doomed);
    FinishLog log;
    (void)manager.RunQuery(request, EnvQueryRunMode::AllMatching, log.Delegate());
    REQUIRE(setup.world.Current().DestroyActor(doomed));
    manager.Tick();
    REQUIRE(log.count == 1);
    CHECK(log.statuses[0] == EnvQueryStatus::OwnerLost);
}

TEST(Eqs_SingleResultTimeRunsOutKeepsItems) {
    Setup setup;
    REQUIRE(setup.ready);
    const Basic made =
        MakeBasic(setup.scene, 240, EnvTestPurpose::Filter, Span<const float>(RankValues, 4));
    setup.scene.TestData(made.test)->floatValueMin.defaultValue = 1000.0f;
    EnvQueryManager& manager = setup.world.Manager();
    SharedPtr<EnvQueryResult> finished;
    EnvQueryRequest request(setup.world.allocator, setup.Build(made.query), setup.owner);
    ResetClock(1.0);
    (void)manager.RunQuery(
        request, EnvQueryRunMode::SingleResult,
        EnvQueryFinishedDelegate::CreateLambda(
            [&finished](const SharedPtr<EnvQueryResult>& result) noexcept { finished = result; }));
    for (int32 tick = 0; tick < 8 && !finished; ++tick) {
        manager.Tick();
    }

    // 마지막 거름 탐색이 item을 하나도 못 보고 끝나면 고르기를 건너뛰어 여러 item이 남는다(UE와
    // 같다).
    REQUIRE(finished);
    CHECK(finished->IsSuccessful());
    CHECK(finished->items.Size() == 4);
    // 고르지 못했어도 성공한 질의이므로 디버거의 기록에 남는다.
    Array<SharedPtr<const EnvQueryRecord>> records(setup.world.allocator);
    REQUIRE(manager.RecordsOf(setup.owner, records));
    REQUIRE(records.Size() == 1);
    CHECK(records[0]->singleResult && records[0]->validCount == 4);
}

TEST(Eqs_TemplateCacheKeyedByRegistry) {
    Setup setup;
    REQUIRE(setup.ready);
    EqsScene other;
    REQUIRE(other.registered);
    const Basic first =
        MakeBasic(setup.scene, 250, EnvTestPurpose::Score, Span<const float>(RankValues, 4));
    const Basic second =
        MakeBasic(other, 250, EnvTestPurpose::Score, Span<const float>(RankValues, 4));
    REQUIRE(
        !other.AddOption(second.query, other.Points(second.query, Span<const Vec3d>(FourPoints, 1)))
             .IsNull());
    EnvQueryManager& manager = setup.world.Manager();
    auto mine = manager.AcquireTemplate(setup.scene.registry, setup.scene.access, first.query);
    auto theirs = manager.AcquireTemplate(other.registry, other.access, second.query);
    REQUIRE((mine && theirs));
    CHECK(mine.Value().Get() != theirs.Value().Get());
    CHECK(mine.Value()->Options().Size() == 1);
    CHECK(theirs.Value()->Options().Size() == 2);
}

} // namespace rocks::eqs_test::execution_file

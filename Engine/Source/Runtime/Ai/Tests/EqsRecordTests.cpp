#include "AiVariablesTestSupport.h"
#include "EqsRecordTestSupport.h"

#include <Ai/Eqs/Generators/EnvQueryGeneratorActorsOfClass.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorActorsOfClass.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 질의 기록의 시험이다(Docs/Design/AiRuntime 15.7.1절).
namespace rocks::eqs_test::record_file {

namespace {

constexpr const char* NotRecorded = "Query [{Query}] is not recorded for the debugger: {Error}";

const Vec3d FourPoints[] = {Vec3d(100.0, 0.0, 0.0), Vec3d(200.0, 0.0, 0.0), Vec3d(300.0, 0.0, 0.0),
                            Vec3d(400.0, 0.0, 0.0)};
const float RankValues[] = {10.0f, 30.0f, 20.0f, 0.0f};

Span<const Vec3d> Points() noexcept {
    return Span<const Vec3d>(FourPoints);
}

Span<const float> Ranks() noexcept {
    return Span<const float>(RankValues);
}

} // namespace

// 결과에서 빠진 item도 떨어진 시험과 값을 가지고 남는다.
TEST(EqsRecord_KeepsDiscardedItems) {
    RecordScene s;
    REQUIRE(s.ready);
    const ObjectHandle query = s.Query(500, "Cover", Points());
    auto* const test = s.AddTest(query, EnvTestPurpose::Filter, Ranks());
    REQUIRE(test != nullptr);
    test->floatValueMin.defaultValue = 5.0f;
    test->floatValueMax.defaultValue = 25.0f;
    const auto result = s.Run(s.Build(query), EnvQueryRunMode::AllMatching);
    REQUIRE(result && result->items.Size() == 2);

    const auto records = s.RecordsOf(s.owner);
    REQUIRE(records.Size() == 1);
    const EnvQueryRecord& record = *records[0];
    CHECK(record.owner == s.owner && record.queryId == result->queryId);
    CHECK(record.mode == EnvQueryRunMode::AllMatching && !record.singleResult);
    CHECK(record.query->Name() == "Cover");
    CHECK(record.TestCount() == 1 && record.validCount == 2);
    REQUIRE(record.items.Size() == 4);
    const double expectedX[] = {300.0, 100.0, 400.0, 200.0};
    for (usize item = 0; item < 4; ++item) {
        CHECK(s.ItemX(record, item) == expectedX[item]);
    }

    CHECK(record.Value(0, 0) == 20.0f && record.Value(1, 0) == 10.0f);
    CHECK(record.items[0].failedTest == -1 && !record.items[0].failedValue.HasValue());
    CHECK(record.items[2].failedTest == 0 && record.items[3].failedTest == 0);
    REQUIRE(record.items[2].failedValue.HasValue() && record.items[3].failedValue.HasValue());
    CHECK(record.items[2].failedValue.Value() == 0.0f);
    CHECK(record.items[3].failedValue.Value() == 30.0f);
    // 범위 밖은 0이고 자리가 없다.
    CHECK(record.Value(0, 1) == 0.0f && record.Score(4, 0) == 0.0f);
    CHECK(!record.ItemLocation(s.world.Current(), 4).HasValue());
}

// 마지막 거름으로 고른 item이 맨 앞이다. 값과 점수는 정렬 뒤에도 그 item의 것이다.
TEST(EqsRecord_KeepsTheChosenFirst) {
    RecordScene s;
    REQUIRE(s.ready);
    const ObjectHandle query = s.Query(501, "Cover", Points());
    REQUIRE(s.AddTest(query, EnvTestPurpose::Score, Ranks()) != nullptr);
    const float gate[] = {0.0f, 0.0f, 50.0f, 50.0f};
    auto* const filter = s.AddTest(query, EnvTestPurpose::Filter, Span<const float>(gate));
    REQUIRE(filter != nullptr);
    filter->filterType = EnvTestFilterType::Minimum;
    filter->floatValueMin.defaultValue = 1.0f;
    REQUIRE(s.Run(s.Build(query), EnvQueryRunMode::SingleResult));

    const auto records = s.RecordsOf(s.owner);
    REQUIRE(records.Size() == 1);
    const EnvQueryRecord& record = *records[0];
    CHECK(record.singleResult && record.validCount == 3 && record.items.Size() == 4);
    REQUIRE(record.items.Size() == 4 && record.TestCount() == 2);
    // 점수 차례(200, 300, 100, 400)로 거르다가 300에서 멈췄다.
    const double expectedX[] = {300.0, 100.0, 400.0, 200.0};
    const float expectedValue[] = {20.0f, 10.0f, 0.0f, 30.0f};
    const float expectedScore[] = {2.0f / 3.0f, 1.0f / 3.0f, 0.0f, 1.0f};
    for (usize item = 0; item < 4; ++item) {
        CHECK(s.ItemX(record, item) == expectedX[item]);
        CHECK(record.Value(item, 0) == expectedValue[item]);
        CHECK(Near(record.Score(item, 0), expectedScore[item]));
        CHECK(Near(record.items[item].score, expectedScore[item]));
    }

    CHECK(record.items[3].failedTest == 1);
    REQUIRE(record.items[3].failedValue.HasValue());
    CHECK(record.items[3].failedValue.Value() == 0.0f);
}

TEST(EqsRecord_KeepsARandomPickFirst) {
    RecordScene s;
    REQUIRE(s.ready);
    const float close[] = {30.0f, 28.0f, 0.0f, 10.0f};
    const ObjectHandle query = s.Query(502, "Cover", Points());
    REQUIRE(s.AddTest(query, EnvTestPurpose::Score, Span<const float>(close)) != nullptr);
    const auto built = s.Build(query);
    bool pickedSecond = false;
    for (int32 round = 0; round < 16; ++round) {
        const auto result = s.Run(built, EnvQueryRunMode::RandomBest25Pct);
        REQUIRE(result && result->items.Size() == 1);
        const auto records = s.RecordsOf(s.owner);
        REQUIRE(records.Size() == 1);
        const EnvQueryRecord& record = *records[0];
        REQUIRE(record.items.Size() == 4 && record.validCount == 4);
        CHECK(record.singleResult);
        CHECK(s.ItemX(record, 0) == ItemAt(s.world, *result, 0).x);
        CHECK(record.items[1].score > record.items[2].score);
        CHECK(s.ItemX(record, 2) == 400.0 && s.ItemX(record, 3) == 300.0);
        pickedSecond = pickedSecond || s.ItemX(record, 0) == 200.0;
    }

    CHECK(pickedSecond);
}

// 앞의 option이 item을 내지 못하면 마지막으로 돈 option이 남는다. 모두 떨어져도 item이 남는다.
TEST(EqsRecord_KeepsTheLastOption) {
    RecordScene s;
    REQUIRE(s.ready);
    const ObjectHandle query = s.Query(503, "Cover", Points());
    const auto addGate = [&](float lowest) noexcept {
        auto* const test = s.AddTest(query, EnvTestPurpose::Filter, Ranks());
        if (test != nullptr) {
            test->filterType = EnvTestFilterType::Minimum;
            test->floatValueMin.defaultValue = lowest;
        }

        return test != nullptr;
    };
    REQUIRE(addGate(100.0f));
    s.option = s.scene.AddOption(query, s.scene.Points(query, Points()));
    REQUIRE(addGate(25.0f));
    REQUIRE(s.Run(s.Build(query), EnvQueryRunMode::AllMatching));
    auto records = s.RecordsOf(s.owner);
    REQUIRE(records.Size() == 1);
    CHECK(records[0]->option == 1 && records[0]->validCount == 1);
    CHECK(records[0]->items.Size() == 4 && s.ItemX(*records[0], 0) == 200.0);

    const ObjectHandle strict = s.Query(504, "Strict", Points());
    auto* const none = s.AddTest(strict, EnvTestPurpose::Filter, Ranks());
    REQUIRE(none != nullptr);
    none->filterType = EnvTestFilterType::Minimum;
    none->floatValueMin.defaultValue = 100.0f;
    const auto failed = s.Run(s.Build(strict), EnvQueryRunMode::SingleResult);
    REQUIRE(failed);
    CHECK(failed->Status() == EnvQueryStatus::Failed && failed->items.IsEmpty());
    records = s.RecordsOf(s.owner);
    REQUIRE(records.Size() == 2);
    CHECK(records[0]->query->Name() == "Strict" && records[0]->validCount == 0);
    CHECK(records[0]->items.Size() == 4 && records[0]->items[0].failedTest == 0);

    // item을 하나도 만들지 못한 질의다.
    const ObjectHandle empty = s.Query(505, "Empty", Span<const Vec3d>());
    REQUIRE(s.Run(s.Build(empty), EnvQueryRunMode::AllMatching));
    records = s.RecordsOf(s.owner);
    REQUIRE(records.Size() == 3);
    CHECK(records[0]->query->Name() == "Empty" && records[0]->items.IsEmpty());
}

// 주인과 template마다 마지막 하나다. 새것부터 나오고 상한을 넘으면 오래된 것부터 빠진다.
TEST(EqsRecord_ReplacesAndLimits) {
    test::AiVariables variables;
    RecordScene s;
    REQUIRE(s.ready);
    const auto first = s.Build(s.Query(506, "First", Points()));
    const auto second = s.Build(s.Query(507, "Second", Points()));
    REQUIRE(first && second);
    const ObjectHandle other = s.world.ActorAt(Vec3d(0.0, 50.0, 0.0));
    REQUIRE(s.Run(first, EnvQueryRunMode::AllMatching));
    REQUIRE(s.Run(second, EnvQueryRunMode::AllMatching));
    REQUIRE(s.world.RunInstant(first, other, EnvQueryRunMode::AllMatching));
    auto records = s.RecordsOf(s.owner);
    REQUIRE(records.Size() == 2);
    CHECK(records[0]->query == second && records[1]->query == first);
    CHECK(s.RecordsOf(other).Size() == 1);

    const auto again = s.Run(first, EnvQueryRunMode::AllMatching);
    REQUIRE(again);
    records = s.RecordsOf(s.owner);
    REQUIRE(records.Size() == 2);
    CHECK(records[0]->query == first && records[0]->queryId == again->queryId);

    REQUIRE(variables.Run("ai.eqs.recorded_queries 2"));
    s.world.Manager().Tick();
    CHECK(s.RecordsOf(other).Size() == 1);
    records = s.RecordsOf(s.owner);
    REQUIRE(records.Size() == 1);
    CHECK(records[0]->query == first);
    REQUIRE(s.Run(second, EnvQueryRunMode::AllMatching));
    CHECK(s.RecordsOf(other).IsEmpty() && s.RecordsOf(s.owner).Size() == 2);

    REQUIRE(variables.Run("ai.eqs.recorded_queries 0"));
    CHECK(!s.world.Manager().RecordsQueries());
    s.world.Manager().Tick();
    CHECK(s.RecordsOf(s.owner).IsEmpty());
    REQUIRE(s.Run(first, EnvQueryRunMode::AllMatching));
    CHECK(s.RecordsOf(s.owner).IsEmpty());
}

// 같은 에셋으로 다시 만든 template의 기록도 앞의 것을 바꾼다. 에셋이 다르면 이름이 같아도 따로다.
TEST(EqsRecord_ReplacesARebuiltQuery) {
    RecordScene s;
    REQUIRE(s.ready);
    const ObjectHandle query = s.Query(511, "Cover", Points());
    const auto first = s.Build(query);
    const auto rebuilt = s.Build(query);
    const auto other = s.Build(s.Query(512, "Cover", Points()));
    REQUIRE(first && rebuilt && other && first != rebuilt);
    REQUIRE(s.Run(first, EnvQueryRunMode::AllMatching));
    REQUIRE(s.Run(other, EnvQueryRunMode::AllMatching));
    REQUIRE(s.Run(rebuilt, EnvQueryRunMode::AllMatching));
    const auto records = s.RecordsOf(s.owner);
    REQUIRE(records.Size() == 2);
    CHECK(records[0]->query == rebuilt && records[1]->query == other);
}

// 주인이 사라지면 다음 기록이 들어온 뒤 Tick에 빠진다.
TEST(EqsRecord_DropsRecordsOfDestroyedOwners) {
    RecordScene s;
    REQUIRE(s.ready);
    const auto query = s.Build(s.Query(513, "Cover", Points()));
    REQUIRE(query);
    const ObjectHandle doomed = s.world.ActorAt(Vec3d(0.0, 50.0, 0.0));
    REQUIRE(s.world.RunInstant(query, doomed, EnvQueryRunMode::AllMatching));
    s.world.Manager().Tick();
    CHECK(s.RecordsOf(doomed).Size() == 1);
    REQUIRE(s.world.Current().DestroyActor(doomed));
    REQUIRE(s.world.engine->RunFrame());
    REQUIRE(s.Run(query, EnvQueryRunMode::AllMatching));
    s.world.Manager().Tick();
    CHECK(s.RecordsOf(doomed).IsEmpty() && s.RecordsOf(s.owner).Size() == 1);
}

// 끝나기 전에 그만둔 질의는 남지 않는다. Tick이 끝낸 질의는 완료 delegate보다 먼저 남는다.
TEST(EqsRecord_KeepsOnlyFinishedQueries) {
    RecordScene s;
    REQUIRE(s.ready);
    const ObjectHandle query = s.Query(508, "Cover", Points());
    REQUIRE(s.AddTest(query, EnvTestPurpose::Score, Ranks()) != nullptr);
    const auto built = s.Build(query);
    REQUIRE(built);
    EnvQueryManager& manager = s.world.Manager();
    EnvQueryRequest request(s.world.allocator, built, s.owner);
    const int32 aborted = manager.RunQuery(request, EnvQueryRunMode::AllMatching, {});
    CHECK(manager.AbortQuery(aborted));
    manager.Tick();
    CHECK(s.RecordsOf(s.owner).IsEmpty());
    const auto lost = s.world.RunInstant(built, ObjectHandle(), EnvQueryRunMode::AllMatching);
    REQUIRE(lost);
    CHECK(s.RecordsOf(ObjectHandle()).IsEmpty());

    usize seen = 0;
    const int32 running = manager.RunQuery(
        request, EnvQueryRunMode::AllMatching,
        EnvQueryFinishedDelegate::CreateLambda([&](const SharedPtr<EnvQueryResult>&) noexcept {
            seen = s.RecordsOf(s.owner).Size();
        }));
    manager.SetAllowTimeSlicing(false);
    manager.Tick();
    CHECK(seen == 1);
    auto records = s.RecordsOf(s.owner);
    REQUIRE(records.Size() == 1);
    CHECK(records[0]->queryId == running);

    manager.ClearTemplateCache();
    CHECK(s.RecordsOf(s.owner).IsEmpty());
    // 가진 쪽의 기록은 그대로 읽힌다.
    CHECK(records[0]->query->Name() == "Cover" && records[0]->validCount == 4);
}

// Actor가 사라진 item은 자리가 없다.
TEST(EqsRecord_LosesItemsOfDestroyedActors) {
    RecordScene s;
    REQUIRE(s.ready);
    const ObjectHandle query = s.scene.Query(509, "Actors");
    const ObjectHandle generator = s.scene.Node<EnvQueryGeneratorActorsOfClass>(query);
    REQUIRE(!s.scene.AddOption(query, generator).IsNull());
    const ObjectHandle seeker = s.world.ActorAt(Vec3d(5000.0, 0.0, 0.0));
    const ObjectHandle near = s.world.ActorAt(Vec3d(5100.0, 0.0, 0.0));
    REQUIRE(s.world.RunInstant(s.Build(query), seeker, EnvQueryRunMode::AllMatching));
    const auto records = s.RecordsOf(seeker);
    REQUIRE(records.Size() == 1);
    const EnvQueryRecord& record = *records[0];
    const auto placed = [&]() noexcept {
        usize count = 0;
        for (usize item = 0; item < record.items.Size(); ++item) {
            count += record.ItemLocation(s.world.Current(), item).HasValue() ? 1 : 0;
        }

        return count;
    };
    CHECK(record.items.Size() == 2 && placed() == 2);
    REQUIRE(s.world.Current().DestroyActor(near));
    REQUIRE(s.world.engine->RunFrame());
    CHECK(placed() == 1);
}

// 기록할 메모리가 모자라면 기록만 빠진다. 질의가 성공했으면 결과는 늘 같다.
TEST(EqsRecord_SurvivesMissingMemory) {
    RecordScene s;
    REQUIRE(s.ready);
    const ObjectHandle query = s.Query(510, "Cover", Points());
    REQUIRE(s.AddTest(query, EnvTestPurpose::Score, Ranks()) != nullptr);
    const auto built = s.Build(query);
    REQUIRE(built);
    test::NFailAllocator allocator(s.world.allocator);
    uint32 missed = 0;
    uint64 attempt = 0;
    bool reached = true;
    while (reached) {
        ++attempt;
        EnvQueryManager manager(allocator);
        REQUIRE(manager.Initialize(s.world.Current()));
        EnvQueryRequest request(s.world.allocator, built, s.owner);
        allocator.FailOnAttempt(attempt);
        const auto result = manager.RunInstantQuery(request, EnvQueryRunMode::AllMatching);
        reached = allocator.Attempts() >= attempt;
        allocator.DisableFailure();
        Array<SharedPtr<const EnvQueryRecord>> records(s.world.allocator);
        REQUIRE(manager.RecordsOf(s.owner, records));
        if (result && result->IsSuccessful()) {
            CHECK(result->items.Size() == 4 && ItemAt(s.world, *result, 0).x == 200.0);
            missed += records.IsEmpty() ? 1 : 0;
        } else {
            CHECK(records.IsEmpty());
        }

        manager.Deinitialize(s.world.Current());
    }

    CHECK(missed > 0);
    CHECK(s.logs.Count(LogLevel::Warning, NotRecorded) == missed);
}

} // namespace rocks::eqs_test::record_file

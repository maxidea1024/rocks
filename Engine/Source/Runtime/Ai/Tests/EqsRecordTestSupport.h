#pragma once

#include <Ai/Tests/EqsTestSupport.h>

#include <Ai/Eqs/EnvQueryRecord.h>
#include <Ai/Eqs/EnvQueryRuntimeTest.h>

// 질의의 기록과 EQS 디버거 항목의 시험이 함께 쓰는 장면이다(Docs/Design/AiRuntime 15.10절).
namespace rocks::eqs_test {

struct RecordScene {
    RecordScene() noexcept {
        ResetClock(0.0);
        ready = world.Start().IsOk();
        if (ready) {
            owner = world.ActorAt(Vec3d());
            world.Current().GetSubsystem<AiSystem>()->SetRandomSeed(AiSystem::DefaultAiRandomSeed);
        }
    }

    // 점 생성기와 option 하나를 가진 질의다. 만든 option이 option에 남는다.
    ObjectHandle Query(uint64 id, StringView name, Span<const Vec3d> points) noexcept {
        const ObjectHandle query = scene.Query(id, name);
        option = scene.AddOption(query, scene.Points(query, points));
        return query;
    }

    ai_fixture::TestEqsTest* AddTest(ObjectHandle query, EnvTestPurpose purpose,
                                     Span<const float> values) noexcept {
        return scene.TestData(scene.AddTest(query, option, purpose, values));
    }

    SharedPtr<const EnvQueryTemplate> Build(ObjectHandle query) noexcept {
        auto built = scene.BuildQuery(query);
        return built ? built.Value() : SharedPtr<const EnvQueryTemplate>();
    }

    SharedPtr<EnvQueryResult> Run(const SharedPtr<const EnvQueryTemplate>& query,
                                  EnvQueryRunMode mode) noexcept {
        return world.RunInstant(query, owner, mode);
    }

    // querier의 기록이다. 새것부터다.
    Array<SharedPtr<const EnvQueryRecord>> RecordsOf(ObjectHandle querier) noexcept {
        Array<SharedPtr<const EnvQueryRecord>> records(world.allocator);
        CHECK(world.Manager().RecordsOf(querier, records));
        return records;
    }

    // item의 x다. 자리가 없으면 0이다.
    double ItemX(const EnvQueryRecord& record, usize item) noexcept {
        const Optional<Vec3d> location = record.ItemLocation(world.Current(), item);
        return location.HasValue() ? location.Value().x : 0.0;
    }

    ai_bt_test::TreeLogs logs;
    LogInstallScope installed{logs.logs};
    EqsScene scene;
    EqsWorld world;
    ObjectHandle owner;
    ObjectHandle option;
    bool ready = false;
};

} // namespace rocks::eqs_test

#include "../../../../../../Source/Runtime/RenderBase/Tests/LogErrorCapture.h"
#include "RenderTraceTestWorld.h"

#include <TestSupport/Test.h>

// 광선으로 물리 재질을 묻는 게임 API의 시험이다(Docs/Design/MaterialSystem 21.8, 21.11절). 렌더
// 장면까지의 요청은 WorldIntegration의 시험(WorldIntegration_SurfaceTrace*)이 본다.
namespace rocks::test {

namespace render_trace_subsystem_tests_file {

using namespace rocks::test::render_trace_fixture;
using texture_cache_test::LogErrorCapture;

// 답은 요청한 함수 안이 아니라 Tick에서 한 번 온다. 표면 종류는 물리 재질의 것이다.
TEST(RenderTrace_AnswersInTheTick) {
    TraceWorld trace;
    REQUIRE(trace.ready);
    TraceLog log;
    auto request = trace.traces->TraceComponents(trace.Wanted(), log.Record());
    REQUIRE(request.IsOk());
    REQUIRE(trace.Frame() == 1);
    CHECK(log.calls == 0 && trace.traces->PendingCount() == 1);
    REQUIRE(trace.Answer(request.Value(), IceOutput));
    CHECK(log.calls == 0);
    REQUIRE(trace.Frame() == 0);
    REQUIRE(log.calls == 1);
    CHECK(log.last.request == request.Value() && log.last.error == ErrorCode::None);
    CHECK(log.last.hit && log.last.component == trace.component && log.last.section == 0);
    CHECK(log.last.physicalMaterial == asset_test::FixedId(IceNumber));
    CHECK(log.last.surfaceType == IceSurface);
    REQUIRE(trace.Frame() == 0);
    CHECK(log.calls == 1 && trace.traces->PendingCount() == 0);
}

// 재질이 없는 자리는 기본 표면이다. 재질을 읽지 못하면 Warning을 남기고, 재질의 id는 그대로 준다.
TEST(RenderTrace_ReportsUnknownSurfaces) {
    LogErrorCapture logs("RenderTrace");
    REQUIRE(logs.started);
    TraceWorld trace;
    REQUIRE(trace.ready);
    TraceLog log;
    auto request = trace.traces->TraceComponents(trace.Wanted(), log.Record());
    REQUIRE((request.IsOk() && trace.Frame() == 1));
    REQUIRE((trace.Answer(request.Value(), 0) && trace.Frame() == 0));
    CHECK(log.calls == 1 && log.last.hit && log.last.physicalMaterial.IsNull());
    CHECK(log.last.surfaceType == DefaultPhysicalSurface && logs.Warnings() == 0);

    request = trace.traces->TraceComponents(trace.Wanted(), log.Record());
    REQUIRE((request.IsOk() && trace.Frame() == 1));
    REQUIRE((trace.Answer(request.Value(), UnloadedOutput) && trace.Frame() == 0));
    CHECK(log.calls == 2 && log.last.error == ErrorCode::None);
    CHECK(log.last.physicalMaterial == UnloadedMaterial);
    CHECK(log.last.surfaceType == DefaultPhysicalSurface && logs.Warnings() == 1);
}

// 꺼져 있으면 받지 않고, World마다 한 번만 알린다. 끄기 전에 받은 요청에는 답한다.
TEST(RenderTrace_RefusesWhileDisabled) {
    LogErrorCapture logs("RenderTrace");
    REQUIRE(logs.started);
    CHECK(!RenderTraceSubsystem::IsEnabled());
    TraceWorld trace;
    REQUIRE(trace.ready);
    CHECK(RenderTraceSubsystem::IsEnabled());
    TraceLog log;
    auto request = trace.traces->TraceComponents(trace.Wanted(), log.Record());
    REQUIRE((request.IsOk() && trace.Frame() == 1));

    REQUIRE(trace.settings.Enable(false));
    CHECK(!RenderTraceSubsystem::IsEnabled());
    for (int attempt = 0; attempt < 2; ++attempt) {
        CHECK(trace.traces->TraceComponents(trace.Wanted(), log.Record()).Error() ==
              ErrorCode::Unsupported);
    }

    CHECK(logs.Warnings() == 1 && trace.traces->PendingCount() == 1);
    // 다른 World는 따로 알린다.
    auto other = trace.MakeBareWorld(WorldKind::Game);
    REQUIRE(other);
    auto* others = other->GetSubsystem<RenderTraceSubsystem>();
    REQUIRE(others != nullptr);
    for (int attempt = 0; attempt < 2; ++attempt) {
        CHECK(others->TraceComponents(trace.Wanted(), log.Record()).Error() ==
              ErrorCode::Unsupported);
    }

    CHECK(logs.Warnings() == 2);
    REQUIRE((trace.Answer(request.Value(), IceOutput) && trace.Frame() == 0));
    CHECK(log.calls == 1 && log.last.surfaceType == IceSurface);
}

// 멈춘 World에서는 답을 미루고 다시 움직일 때 준다.
TEST(RenderTrace_WaitsWhilePaused) {
    TraceWorld trace;
    REQUIRE(trace.ready);
    TraceLog log;
    auto request = trace.traces->TraceComponents(trace.Wanted(), log.Record());
    REQUIRE((request.IsOk() && trace.Frame() == 1));
    trace.world->SetPaused(true);
    REQUIRE((trace.Answer(request.Value(), IceOutput) && trace.Frame() == 0));
    REQUIRE(trace.Frame() == 0);
    CHECK(log.calls == 0 && trace.traces->PendingCount() == 1);
    trace.world->SetPaused(false);
    REQUIRE(trace.Frame() == 0);
    CHECK(log.calls == 1 && log.last.surfaceType == IceSurface);
}

// 답을 받는 함수 안에서 다시 청하고 취소한다.
TEST(RenderTrace_AsksAgainInsideTheAnswer) {
    TraceWorld trace;
    REQUIRE(trace.ready);
    struct Chain {
        TraceWorld* trace = nullptr;
        TraceLog log;
        TraceLog dropped;
        uint32 other = 0;
        uint32 next = 0;
    };

    Chain chain;
    chain.trace = &trace;
    auto first = trace.traces->TraceComponents(
        trace.Wanted(),
        RenderTraceDelegate::CreateLambda([&chain](const RenderTraceResult& result) noexcept {
            RenderTraceSubsystem& traces = *chain.trace->traces;
            // 이미 답한 자기 번호의 취소는 무동작이다.
            traces.Cancel(result.request);
            traces.Cancel(chain.other);
            auto next = traces.TraceComponents(chain.trace->Wanted(), chain.log.Record());
            chain.next = next ? next.Value() : 0;
        }));
    auto other = trace.traces->TraceComponents(trace.Wanted(), chain.dropped.Record());
    REQUIRE((first.IsOk() && other.IsOk()));
    chain.other = other.Value();
    REQUIRE(trace.Frame() == 2);
    REQUIRE((trace.Answer(first.Value(), IceOutput) && trace.Answer(chain.other, IceOutput)));
    // 답과 함께 다시 청한 것이 같은 프레임에 실린다. 취소한 것은 이미 와 있던 답도 버린다.
    REQUIRE(trace.Frame() == 1);
    REQUIRE((chain.next != 0 && chain.log.calls == 0));
    REQUIRE((trace.Answer(chain.next, IceOutput) && trace.Frame() == 0));
    CHECK(chain.log.calls == 1 && chain.log.last.request == chain.next);
    CHECK(chain.dropped.calls == 0 && trace.traces->PendingCount() == 0);
}

// 잘못된 요청과 렌더 연결이 없는 World는 번호를 주지 않고, 남은 요청은 연결을 잃으면 끝난다.
TEST(RenderTrace_EndsWithTheConnection) {
    TraceWorld trace;
    REQUIRE(trace.ready);
    TraceLog log;
    CHECK(trace.traces->TraceComponents(trace.Wanted(), RenderTraceDelegate()).Error() ==
          ErrorCode::InvalidArgument);
    SceneSurfaceMaterialTrace empty = trace.Wanted();
    empty.components = {};
    CHECK(trace.traces->TraceComponents(empty, log.Record()).Error() == ErrorCode::InvalidArgument);
    CHECK(trace.traces->PendingCount() == 0);

    auto request = trace.traces->TraceComponents(trace.Wanted(), log.Record());
    REQUIRE((request.IsOk() && trace.Frame() == 1));
    REQUIRE(trace.scene->AttachConnection(nullptr));
    CHECK(trace.traces->TraceComponents(trace.Wanted(), log.Record()).Error() ==
          ErrorCode::NotFound);
    REQUIRE(trace.world->Tick(1.0 / 60.0));
    CHECK(log.calls == 1 && log.last.request == request.Value());
    CHECK(log.last.error == ErrorCode::NotReady && !log.last.hit);
}

// 렌더 장면이 없는 World(전용 서버)는 요청을 받지 않는다.
TEST(RenderTrace_RefusesWithoutScene) {
    TraceWorld trace;
    REQUIRE(trace.ready);
    auto server = trace.MakeBareWorld(WorldKind::Game);
    REQUIRE((server && server->BeginPlay()));
    auto* traces = server->GetSubsystem<RenderTraceSubsystem>();
    REQUIRE(traces != nullptr);
    TraceLog log;
    CHECK(traces->TraceComponents(trace.Wanted(), log.Record()).Error() == ErrorCode::NotFound);
    REQUIRE(server->Tick(1.0 / 60.0));
    CHECK(log.calls == 0 && traces->PendingCount() == 0);
}

// 게임과 Tryout World에만 있다.
TEST(RenderTrace_LivesInGameWorlds) {
    TraceWorld trace;
    REQUIRE(trace.ready);
    struct Expected {
        WorldKind kind = WorldKind::Game;
        bool exists = false;
    };

    const Expected kinds[] = {{WorldKind::Game, true},
                              {WorldKind::Tryout, true},
                              {WorldKind::Editor, false},
                              {WorldKind::Preview, false}};
    for (const Expected& expected : kinds) {
        auto world = trace.MakeBareWorld(expected.kind);
        REQUIRE(world);
        CHECK((world->GetSubsystem<RenderTraceSubsystem>() != nullptr) == expected.exists);
    }
}

// World가 끝나면 답이 와 있는 것까지 남은 요청을 버리고, 새 요청을 받지 않는다.
TEST(RenderTrace_EndsWithTheWorld) {
    TraceLog log;
    {
        TraceWorld trace;
        REQUIRE(trace.ready);
        auto answered = trace.traces->TraceComponents(trace.Wanted(), log.Record());
        REQUIRE((answered.IsOk() && trace.Frame() == 1));
        REQUIRE(trace.traces->TraceComponents(trace.Wanted(), log.Record()).IsOk());
        REQUIRE(trace.Answer(answered.Value(), IceOutput));
        REQUIRE(trace.traces->PendingCount() == 2);
        REQUIRE(trace.world->EndPlay(EndPlayReason::Quit));
        CHECK(trace.traces->PendingCount() == 0);
        SceneSurfaceMaterialTraceResult left;
        CHECK(!trace.scene->TakeSurfaceMaterialTrace(left));
        CHECK(trace.traces->TraceComponents(trace.Wanted(), log.Record()).Error() ==
              ErrorCode::NotFound);
        REQUIRE(trace.world->Shutdown());
    }

    CHECK(log.calls == 0);
}

} // namespace render_trace_subsystem_tests_file

} // namespace rocks::test

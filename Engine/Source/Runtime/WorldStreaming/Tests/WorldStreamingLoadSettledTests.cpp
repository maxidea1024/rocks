#include "StreamingWorldTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Text/StringBuilder.h>

// 고른 셀을 다 읽었는지 World::IsLoadSettled에 답하는 시험이다(Docs/Design/GameNetworking 6.67절).
namespace rocks::world_streaming_load_settled_tests_file {

using namespace streaming_world_test;

namespace {

bool Settled(StreamingScene& scene) noexcept {
    StringBuilder<256> text(scene.allocator);
    CHECK(scene.world->DescribeUnsettledLoads(text));
    const bool settled = scene.world->IsLoadSettled();
    CHECK(text.IsEmpty() == settled);
    return settled;
}

// 끝나지 않았고, 이것을 기다린다고 하는지다.
bool WaitsFor(StreamingScene& scene, StringView expected) noexcept {
    StringBuilder<256> text(scene.allocator);
    CHECK(scene.world->DescribeUnsettledLoads(text));
    return !scene.world->IsLoadSettled() && text.View() == expected;
}

class WarningCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        count += event.level == LogLevel::Warning &&
                         event.message.Contains("Could not tell whether the cells",
                                                StringComparison::CaseSensitive)
                     ? 1u
                     : 0u;
        return Result<void>::Success();
    }

    uint32 count = 0;
};

struct Logs {
    Logs() noexcept : system(allocator, Config()), installed(system) {
        started = system.Start().IsOk() && system.AddSink(warnings).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        return config;
    }

    uint32 Warnings() noexcept {
        (void)system.Pump();
        return warnings.count;
    }

    WarningCounter warnings;
    SystemAllocator allocator;
    LogSystem system;
    LogInstallScope installed;
    bool started = false;
};

} // namespace

TEST(WorldStreamingLoadSettled_FollowsTheSources) {
    StreamingScene scene({.cells = 2});
    scene.control.instant = false;
    REQUIRE(scene.ready);
    CHECK(WaitsFor(scene, "the streaming settings of the map"));
    REQUIRE(scene.Frame());
    CHECK(WaitsFor(scene, "streaming cells c"));
    scene.control.cells[0].ready = true;
    REQUIRE(scene.Frame());
    CHECK(Settled(scene));

    // 움직인 소스는 다음 판정 전이라도 답에 든다. 읽지 못한 셀은 끝난 것이다.
    scene.MoveTo(1);
    CHECK(WaitsFor(scene, "streaming cells cc"));
    REQUIRE(scene.Frame());
    CHECK(WaitsFor(scene, "streaming cells cc"));
    scene.control.cells[1].error = ErrorCode::CorruptData;
    scene.control.cells[1].ready = true;
    REQUIRE(scene.Frame());
    REQUIRE(scene.StateOf(1) == StreamingCellState::Failed);
    CHECK(Settled(scene));

    scene.MoveTo(0);
    CHECK(!Settled(scene));
    scene.provider.count = 0; // 볼 자리가 없으면 읽을 것도 없다
    CHECK(Settled(scene));
}

// Loaded만 바라는 셀은 준비가 끝이다. 편입까지 바라면 편입해야 끝난다.
TEST(WorldStreamingLoadSettled_StopsAtTheWantedState) {
    StreamingScene scene;
    scene.provider.targetState = StreamingSourceTargetState::Loaded;
    REQUIRE((scene.ready && scene.Frame()));
    REQUIRE(scene.StateOf(0) == StreamingCellState::Loaded);
    CHECK(Settled(scene));
    scene.provider.targetState = StreamingSourceTargetState::Activated;
    CHECK(WaitsFor(scene, "streaming cells c"));
    REQUIRE(scene.Frame());
    CHECK((scene.StateOf(0) == StreamingCellState::Activated && Settled(scene)));
}

TEST(WorldStreamingLoadSettled_NamesAFewCells) {
    StreamingScene scene({.cells = 5, .stacked = true});
    scene.control.instant = false;
    REQUIRE((scene.ready && scene.Frame()));
    StringBuilder<256> text(scene.allocator);
    REQUIRE(scene.world->DescribeUnsettledLoads(text));
    const StringView view = text.View();
    uint32 separators = 0;
    for (usize at = 0; at < view.ByteCount(); ++at) {
        separators += view.Data()[at] == ',' ? 1u : 0u;
    }

    CHECK((view.StartsWith("streaming cells c") && view.EndsWith(" and 2 more")));
    CHECK(separators == 2);
    // 한 번에 읽는 셀의 수에 한도가 있어 남은 셀은 앞의 것이 끝난 뒤에 읽기 시작한다.
    scene.control.instant = true;
    for (CellControl::Cell& cell : scene.control.cells) {
        cell.ready = cell.pending;
    }

    REQUIRE(scene.Frames(5));
    CHECK(Settled(scene));
}

// 스트리밍하지 않는 맵과, 스트리밍을 시작하지 못한 맵은 기다릴 셀이 없다.
TEST(WorldStreamingLoadSettled_MapsWithoutCells) {
    StreamingScene plain({.cells = 1, .streaming = false});
    REQUIRE(plain.ready);
    CHECK(Settled(plain));
    REQUIRE(plain.Frame());
    CHECK(Settled(plain));

    StreamingScene failed({.cells = 1, .grid = 3});
    REQUIRE((failed.ready && failed.Frame()));
    REQUIRE(failed.streaming->State() == WorldStreamingState::Failed);
    CHECK(Settled(failed));
}

// 바뀐 방식으로 다시 고르기 전에는 모른다. 서버는 소스와 무관하게 모든 셀을 기다린다.
TEST(WorldStreamingLoadSettled_FollowsTheMode) {
    StreamingScene scene({.cells = 3});
    REQUIRE((scene.ready && scene.Frame()));
    CHECK(Settled(scene));
    scene.world->SetStreamingMode(WorldStreamingMode::AllCellsWithoutClientOnly);
    CHECK(WaitsFor(scene, "levels"));
    scene.control.instant = false;
    REQUIRE(scene.Frame());
    CHECK(!Settled(scene));
    scene.control.cells[1].ready = true;
    scene.control.cells[2].ready = true;
    REQUIRE(scene.Frames(2));
    CHECK(Settled(scene));
}

// 소스를 모으지 못하면 끝났다고 하지 않는다. 이어지는 동안 경고는 한 번이다.
TEST(WorldStreamingLoadSettled_FailuresAreNotSettled) {
    Logs logs;
    REQUIRE(logs.started);
    StreamingScene scene;
    REQUIRE((scene.ready && scene.Frame()));
    for (uint32 failure = 1; failure <= 2; ++failure) {
        CHECK(Settled(scene));
        scene.provider.error = ErrorCode::OutOfMemory;
        for (uint32 ask = 0; ask < 3; ++ask) {
            CHECK(!scene.world->IsLoadSettled());
        }

        CHECK(logs.Warnings() == failure);
        scene.provider.error = ErrorCode::None;
    }
}

} // namespace rocks::world_streaming_load_settled_tests_file

#include "../Private/StreamingDebugDraw.h"
#include "../Private/WorldStreamingTrace.h"
#include "StreamingWorldTestSupport.h"

#include <Base/Compiler.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <World/Debug/LineBatchSubsystem.h>

// 월드 스트리밍 진단 시험이다(Docs/Design/WorldStreaming 4.13절, 5.5절 WS6): 상태 설명, 콘솔 명령
// world_streaming.dump, 디버그 그리기.
namespace rocks::world_streaming_diagnostics_tests_file {

using namespace streaming_world_test;
using rocks::test::config::ConfigFixture;
using rocks::test::config::DevelopmentRules;

namespace {

// 콘솔 출력을 모은다.
class TextSink final : public config::ConsoleSink {
public:
    explicit TextSink(Allocator& allocator) noexcept : text(allocator) {
    }

    Result<void> Write(StringView written) noexcept override {
        return text.TryAppend(written);
    }

    String text;
};

// 설정 문맥에 콘솔 줄을 넣고 바로 처리한다.
struct ConsoleRunner {
    explicit ConsoleRunner(ConfigFixture& fixture) noexcept : settings(fixture) {
        auto made = SharedPtr<TextSink>::TryMake(allocator, allocator);
        if (made) {
            sink = Move(made.Value());
        }
    }

    bool Run(StringView line) noexcept {
        if (!sink) {
            return false;
        }

        sink->text.Clear();
        return settings.Context().ExecuteConsoleLine(line, SharedPtr<config::ConsoleSink>(sink)) &&
               settings.Context().Sync();
    }

    SystemAllocator allocator;
    ConfigFixture& settings;
    SharedPtr<TextSink> sink;
};

#if ROCKS_DEBUG_DRAWING
constexpr usize LinesPerBox = 12;
constexpr Color LayerColor{10, 20, 30, 255};

const LineBatcher& Lines(StreamingScene& scene) noexcept {
    return scene.world->GetSubsystem<LineBatchSubsystem>()->Batcher(LineBatcherType::World);
}

// 마지막 프레임에 그린 선 가운데 color인 것의 수다.
usize CountLines(StreamingScene& scene, Color color) noexcept {
    usize count = 0;
    for (const BatchedLine& line : Lines(scene).Lines()) {
        count += line.color == color ? 1u : 0u;
    }

    return count;
}

void ClearLines(StreamingScene& scene) noexcept {
    scene.world->GetSubsystem<LineBatchSubsystem>()->FlushTransient();
}
#endif

} // namespace

TEST(WorldStreamingDiagnostics_DescribesSourcesLayersAndCells) {
    StreamingScene scene(
        {.cells = 3, .stacked = true, .layered = true, .layerState = WorldLayerState::Loaded});
    scene.provider.blockOnSlowLoading = true;
    scene.control.cells[1].error = ErrorCode::CorruptData;
    REQUIRE(scene.ready && scene.Frame());
    StringBuilder<> text(scene.allocator);
    REQUIRE(scene.streaming->Describe(text));
    const StringView described = text.View();
    CHECK(described.Contains("World streaming of StreamingWorld: Running BySources "
                             "performance Good\n"));
    CHECK(described.Contains("  cells 3 loading 0 loaded 1 activated 1 failed 1 held 0\n"));
    CHECK(described.Contains("  source - at (0, 0, 0) wants Activated priority "));
    CHECK(described.Contains(" blocking\n"));
    CHECK(described.Contains(" Loaded effective Loaded\n"));
    CHECK(described.Contains("  cell 0 c Activated wants Activated grid 0 level 0 order 0.000 "
                             "distance 0.000\n"));
    CHECK(described.Contains("  cell 1 cc Failed wants Activated grid 0 level 0 order 0.000 "
                             "distance 0.000 error CorruptData\n"));
    CHECK(described.Contains("  cell 2 ccc Loaded wants Loaded "));
}

// 바라지도 읽지도 않은 셀은 적지 않는다.
TEST(WorldStreamingDiagnostics_LeavesOutFarCells) {
    StreamingScene scene({.cells = 2});
    REQUIRE(scene.ready && scene.Frame());
    StringBuilder<> text(scene.allocator);
    REQUIRE(scene.streaming->Describe(text));
    CHECK(text.View().Contains("  cells 2 "));
    CHECK(text.View().Contains("  cell 0 "));
    CHECK(!text.View().Contains("  cell 1 "));
}

TEST(WorldStreamingDiagnostics_DescribesEveryState) {
    StreamingScene waiting;
    REQUIRE(waiting.ready);
    StringBuilder<> starting(waiting.allocator);
    REQUIRE(waiting.streaming->Describe(starting));
    CHECK(starting.View().Contains(": Starting "));

    StreamingScene idle({.cells = 1, .streaming = false});
    REQUIRE(idle.ready);
    StringBuilder<> text(idle.allocator);
    REQUIRE(idle.streaming->Describe(text));
    CHECK(text.View().Contains(": Idle "));

    StreamingScene failed({.cells = 1, .grid = 7});
    REQUIRE(failed.ready && failed.Frame());
    StringBuilder<> failure(failed.allocator);
    REQUIRE(failed.streaming->Describe(failure));
    CHECK(failure.View().Contains(": Failed "));

    StreamingScene server({.cells = 1, .mode = WorldStreamingMode::AllCellsWithoutClientOnly});
    REQUIRE(server.ready && server.Frame());
    StringBuilder<> mode(server.allocator);
    REQUIRE(server.streaming->Describe(mode));
    CHECK(mode.View().Contains(" AllCellsWithoutClientOnly "));
    // 거리로 고르지 않은 셀이다.
    CHECK(!mode.View().Contains(" distance "));
}

// 명령은 가장 나중에 만든 World의 것을 쓰고, 그 World가 끝나면 앞의 것으로 돌아간다.
TEST(WorldStreamingDiagnostics_DumpCommandFollowsNewestWorld) {
    ConfigFixture settings(DevelopmentRules());
    ConsoleRunner console(settings);
    StreamingScene first({.cells = 1, .settings = &settings.Context()});
    REQUIRE(first.ready && first.Frame());
    {
        StreamingScene second({.cells = 5, .settings = &settings.Context()});
        REQUIRE(second.ready && second.Frame());
        REQUIRE(console.Run("world_streaming.dump"));
        CHECK(console.sink->text.View().Contains("  cells 5 "));
    }

    REQUIRE(console.Run("world_streaming.dump"));
    CHECK(console.sink->text.View().Contains("  cells 1 "));
}

// 계수는 World마다 바뀐 만큼만 더하므로, World가 끝나면 그 몫이 빠진다.
TEST(WorldStreamingDiagnostics_CountsCellsOfEveryWorld) {
    const int64 activated = detail::ActivatedCellsCounter.Value();
    const int64 loading = detail::LoadingCellsCounter.Value();
    const int64 failed = detail::FailedCellsCounter.Value();
    {
        StreamingScene first({.cells = 2, .stacked = true});
        first.control.cells[1].error = ErrorCode::CorruptData;
        REQUIRE(first.ready && first.Frames(2));
        CHECK(detail::ActivatedCellsCounter.Value() == activated + 1);
        CHECK(detail::FailedCellsCounter.Value() == failed + 1);

        StreamingScene second({.cells = 2});
        second.control.instant = false;
        REQUIRE(second.ready && second.Frame());
        CHECK(detail::LoadingCellsCounter.Value() == loading + 1);
        REQUIRE(second.world->BlockTillStreamed(StreamingBlockScope::AllCells));
        CHECK(detail::LoadingCellsCounter.Value() == loading);
        CHECK(detail::ActivatedCellsCounter.Value() == activated + 2);

        first.provider.count = 0;
        REQUIRE(first.Frame());
        CHECK(detail::ActivatedCellsCounter.Value() == activated + 1);
        CHECK(detail::FailedCellsCounter.Value() == failed);
    }

    CHECK(detail::ActivatedCellsCounter.Value() == activated);
}

#if ROCKS_DEBUG_DRAWING
TEST(WorldStreamingDiagnostics_DrawsCellsByState) {
    ConfigFixture settings(DevelopmentRules());
    ConsoleRunner console(settings);
    StreamingScene scene({.cells = 2, .debugLines = true, .settings = &settings.Context()});
    scene.control.instant = false;
    REQUIRE(scene.ready && scene.Frame());
    CHECK(Lines(scene).Lines().IsEmpty());

    REQUIRE(console.Run("world_streaming.draw 1"));
    REQUIRE(scene.Frame());
    CHECK(CountLines(scene, Color::Yellow()) == LinesPerBox);
    // 멀리 있는 셀은 그리지 않는다.
    CHECK(Lines(scene).Lines().Size() == LinesPerBox);

    ClearLines(scene);
    scene.control.cells[0].ready = true;
    REQUIRE(scene.Frame());
    CHECK(CountLines(scene, Color::Green()) == LinesPerBox);

    // 일시정지 중에도 그린다.
    ClearLines(scene);
    scene.world->SetPaused(true);
    REQUIRE(scene.Frame());
    CHECK(CountLines(scene, Color::Green()) == LinesPerBox);
    scene.world->SetPaused(false);

    ClearLines(scene);
    REQUIRE(console.Run("world_streaming.draw 2"));
    REQUIRE(scene.Frame());
    // 칸과 내용 상자, 그리고 소스 범위의 원이다.
    CHECK(CountLines(scene, Color::Green()) == LinesPerBox * 2);
    CHECK(CountLines(scene, Color::White()) > LinesPerBox);

    ClearLines(scene);
    REQUIRE(console.Run("world_streaming.draw 0"));
    REQUIRE(scene.Frame());
    CHECK(Lines(scene).Lines().IsEmpty());
}

TEST(WorldStreamingDiagnostics_DrawsFailuresAndLayers) {
    ConfigFixture settings(DevelopmentRules());
    ConsoleRunner console(settings);
    StreamingScene scene({.cells = 2,
                          .stacked = true,
                          .layered = true,
                          .layerState = WorldLayerState::Activated,
                          .debugLines = true,
                          .settings = &settings.Context()});
    scene.control.cells[0].error = ErrorCode::CorruptData;
    scene.control.layerColor.Emplace(LayerColor);
    REQUIRE(scene.ready);
    REQUIRE(console.Run("world_streaming.draw 1"));
    REQUIRE(scene.Frame());
    CHECK(CountLines(scene, Color::Red()) == LinesPerBox);
    CHECK(CountLines(scene, Color::Green()) == LinesPerBox);
    CHECK(CountLines(scene, LayerColor) == 0);

    // 층 색은 내용 상자에 쓴다.
    ClearLines(scene);
    REQUIRE(console.Run("world_streaming.draw 2"));
    REQUIRE(scene.Frame());
    CHECK(CountLines(scene, Color::Red()) == LinesPerBox * 2);
    CHECK(CountLines(scene, Color::Green()) == LinesPerBox);
    CHECK(CountLines(scene, LayerColor) == LinesPerBox);
}

// 부채꼴 소스는 두 변과 그 끝을 잇는 호로 그린다. 축이 위로 기운 3D 격자에서도 이어진다.
TEST(WorldStreamingDiagnostics_DrawsSectorEdgesAndArc) {
    StreamingScene scene({.cells = 1, .debugLines = true});
    REQUIRE(scene.ready);
    StreamingVolume volume;
    volume.radius = 1000.0;
    volume.angle = 90.0;
    volume.axis = Vec3d(0.6, 0.0, 0.8);
    ClearLines(scene);
    detail::DrawStreamingVolume(*scene.world, volume);
    const Span<const BatchedLine> lines = Lines(scene).Lines();
    REQUIRE(lines.Size() > 3);
    CHECK(lines[2].start == lines[0].end);
    CHECK(lines[lines.Size() - 1].end == lines[1].end);
    for (usize index = 3; index < lines.Size(); ++index) {
        CHECK(lines[index].start == lines[index - 1].end);
    }
}

// 2D 격자의 칸은 높이가 월드 전체라 내용 상자의 높이만큼만 그린다.
TEST(WorldStreamingDiagnostics_DrawsCellAtContentHeight) {
    ConfigFixture settings(DevelopmentRules());
    ConsoleRunner console(settings);
    StreamingScene scene(
        {.cells = 1, .tallCells = true, .debugLines = true, .settings = &settings.Context()});
    REQUIRE(scene.ready);
    REQUIRE(console.Run("world_streaming.draw 1"));
    REQUIRE(scene.Frame());
    REQUIRE(Lines(scene).Lines().Size() == LinesPerBox);
    for (const BatchedLine& line : Lines(scene).Lines()) {
        CHECK(line.start.z >= 0.0 && line.start.z <= CellExtent);
        CHECK(line.end.z >= 0.0 && line.end.z <= CellExtent);
    }
}
#endif

} // namespace rocks::world_streaming_diagnostics_tests_file

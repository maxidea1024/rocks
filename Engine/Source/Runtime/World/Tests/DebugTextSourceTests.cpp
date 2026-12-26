// 디버그 글자 공급자 시험이다(Docs/Design/EngineRuntime 45.4·45.8절 DT3): 부르는 차례, 목록 바꾸기,
// view마다 새로 채우기, 멈춘 World, 글자와 줄의 값, 상한, 할당 실패.
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/Color.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Debug/DebugDrawView.h>
#include <World/Debug/DebugTextBatch.h>
#include <World/Debug/DebugTextSource.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/World.h>
#include <World/WorldLog.h>

namespace rocks::test::debug_text_source_tests_file {

namespace {

constexpr usize MaxCalls = 8;
constexpr double FrameSeconds = 1.0 / 60.0;
const Vec3d Somewhere(10.0, 20.0, 30.0);

// line번째 줄의 run번째 조각이 그 글과 색이다.
bool IsRun(const DebugTextBatch& batch, usize line, usize run, StringView text,
           Color color) noexcept {
    if (line >= batch.Lines().Size() || run >= batch.RunsOf(batch.Lines()[line]).Size()) {
        return false;
    }

    const DebugTextRun& found = batch.RunsOf(batch.Lines()[line])[run];
    return batch.TextOf(found) == text && found.color == color;
}

class SourceWarningCount final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning && event.category == StringView(LogWorld.Name())) {
            ++warnings;
        }

        return Result<void>::Success();
    }

    uint32 warnings = 0;
};

// 시험 동안 Manual LogSystem을 설치하고 World 범주의 Warning을 센다.
struct SourceLogs {
    SourceLogs() noexcept
        : logs(allocator, MakeConfig()), started(logs.Start() && logs.AddSink(counter)),
          installed(logs) {
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Warnings() noexcept {
        (void)logs.Pump();
        return counter.warnings;
    }

    SystemAllocator allocator;
    SourceWarningCount counter;
    LogSystem logs;
    bool started;
    // 시작한 뒤에 설치하고 먼저 뗀다(마지막에 선언).
    LogInstallScope installed;
};

struct SourceWorld {
    SourceWorld() noexcept : types(allocator), modules(types, allocator) {
        const bool registered = RegisterWorldTypes(modules).IsOk();
        subsystemTypes[0] = DebugTextSubsystem::Type();
        WorldDesc desc;
        desc.name = "DebugTextSource";
        desc.context = {0x44545352ull, 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes);
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
            ready = registered && world->Initialize().IsOk() && world->BeginPlay().IsOk();
        }
    }

    ~SourceWorld() {
        if (world) {
            CHECK(world->Shutdown().IsOk());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    DebugTextSubsystem& Texts() noexcept {
        return *world->GetSubsystem<DebugTextSubsystem>();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    WorldSubsystemType subsystemTypes[1];
    UniquePtr<World> world;
    bool ready = false;
};

// 불린 차례를 적고, 글자와 줄을 하나씩 넣는 공급자다.
class LabelSource final : public DebugTextSource {
public:
    LabelSource(uint32 id, uint32 (&calls)[MaxCalls], usize& callCount) noexcept
        : id_(id), calls_(calls), callCount_(callCount) {
    }

    void DrawDebugText(const DebugDrawView& view, DebugTextBatch& out) noexcept override {
        if (callCount_ < MaxCalls) {
            calls_[callCount_++] = id_;
        }

        if (duringCall != nullptr) {
            addError = duringCall->AddSource(*this).Error();
            removeError = duringCall->RemoveSource(*this).Error();
        }

        for (usize index = 0; index < labelCount; ++index) {
            out.AddLabel(view.location, "label");
        }

        out.AddLine("line");
    }

    usize labelCount = 1;
    // 있으면 불린 동안 이 목록을 바꾸려 해 본다.
    DebugTextSubsystem* duringCall = nullptr;
    ErrorCode addError = ErrorCode::None;
    ErrorCode removeError = ErrorCode::None;

private:
    uint32 id_;
    uint32 (&calls_)[MaxCalls];
    usize& callCount_;
};

} // namespace

// 더한 차례로 불리고, 글자는 그 view에만 남는다.
TEST(DebugTextSource_CalledInOrderPerView) {
    SourceWorld fixture;
    REQUIRE(fixture.ready);
    DebugTextSubsystem& texts = fixture.Texts();
    uint32 calls[MaxCalls] = {};
    usize callCount = 0;
    LabelSource first(1, calls, callCount);
    LabelSource second(2, calls, callCount);
    LabelSource third(3, calls, callCount);
    REQUIRE(texts.AddSource(first) && texts.AddSource(second) && texts.AddSource(third));
    CHECK(texts.AddSource(second).Error() == ErrorCode::AlreadyExists);
    REQUIRE(texts.RemoveSource(second));
    CHECK(texts.RemoveSource(second).Error() == ErrorCode::NotFound);
    REQUIRE(texts.AddSource(second));

    const DebugDrawView view{Somewhere};
    texts.DrawSources(&view);
#if ROCKS_DEBUG_DRAWING
    REQUIRE(callCount == 3);
    CHECK(calls[0] == 1 && calls[1] == 3 && calls[2] == 2);
    REQUIRE(texts.SourceBatch().Labels().Size() == 3);
    CHECK(texts.SourceBatch().Lines().Size() == 3);
    CHECK(texts.SourceBatch().Labels()[0].location == Somewhere);
    // 목록(DrawDebugString)과 섞이지 않는다.
    CHECK(texts.Texts().IsEmpty());
    REQUIRE(texts.Add(Somewhere, "kept", DebugTextOptions()));

    // 앞 view의 글자는 남지 않는다. World가 멈춰 있어도 부른다.
    fixture.world->SetPaused(true);
    texts.DrawSources(&view);
    CHECK(texts.SourceBatch().Labels().Size() == 3 && callCount == 6);

    // view가 없으면 비우기만 한다.
    texts.DrawSources(nullptr);
    CHECK(texts.SourceBatch().IsEmpty() && callCount == 6);
    CHECK(texts.Texts().Size() == 1);

    // 부르는 동안에는 목록을 바꾸지 못한다.
    first.duringCall = &texts;
    texts.DrawSources(&view);
    CHECK(first.addError == ErrorCode::WrongContext);
    CHECK(first.removeError == ErrorCode::WrongContext);
    CHECK(texts.SourceBatch().Labels().Size() == 3);
#else
    CHECK(callCount == 0 && texts.SourceBatch().IsEmpty());
#endif
    CHECK(texts.RemoveSource(first) && texts.RemoveSource(second) && texts.RemoveSource(third));
}

#if ROCKS_DEBUG_DRAWING
// 끝내지 않은 줄과 단은 다음 공급자로 넘어가지 않는다.
TEST(DebugTextSource_UnfinishedLinesStayWithTheirSource) {
    class OpenSource final : public DebugTextSource {
    public:
        void DrawDebugText(const DebugDrawView&, DebugTextBatch& out) noexcept override {
            if (inColumn) {
                out.BeginColumns(600.0f);
            }

            out.BeginLine();
            out.AddRun("open");
        }

        bool inColumn = false;
    };

    SourceWorld fixture;
    REQUIRE(fixture.ready);
    DebugTextSubsystem& texts = fixture.Texts();
    OpenSource line;
    OpenSource column;
    column.inColumn = true;
    OpenSource last;
    REQUIRE(texts.AddSource(line) && texts.AddSource(column) && texts.AddSource(last));
    const DebugDrawView view{Somewhere};
    texts.DrawSources(&view);
    const Span<const DebugTextLine> lines = texts.SourceBatch().Lines();
    REQUIRE(lines.Size() == 3);
    CHECK(lines[0].runCount == 1 && lines[1].runCount == 1 && lines[2].runCount == 1);
    CHECK(lines[0].column == DebugTextNoColumn && lines[1].column == 0);
    CHECK(lines[2].column == DebugTextNoColumn);
    REQUIRE(texts.RemoveSource(line) && texts.RemoveSource(column) && texts.RemoveSource(last));
}

// 넘친 글자는 World마다 한 번만 알린다.
TEST(DebugTextSource_WarnsOncePerWorld) {
    SourceLogs logs;
    REQUIRE(logs.started);
    SourceWorld fixture;
    REQUIRE(fixture.ready);
    DebugTextSubsystem& texts = fixture.Texts();
    uint32 calls[MaxCalls] = {};
    usize callCount = 0;
    LabelSource source(1, calls, callCount);
    REQUIRE(texts.AddSource(source));
    const DebugDrawView view{Somewhere};
    const uint32 before = logs.Warnings();
    // 줄 하나까지 상한에 꼭 맞는다.
    source.labelCount = DebugTextBatchMaxItems - 1;
    texts.DrawSources(&view);
    CHECK(texts.SourceBatch().IsFull() && !texts.SourceBatch().IsIncomplete());
    CHECK(logs.Warnings() == before);

    source.labelCount = DebugTextBatchMaxItems;
    texts.DrawSources(&view);
    texts.DrawSources(&view);
    CHECK(texts.SourceBatch().IsIncomplete() && texts.SourceBatch().Lines().IsEmpty());
    CHECK(logs.Warnings() == before + 1);
    CHECK(texts.RemoveSource(source));
}
#endif

TEST(DebugTextBatch_KeepsTextsAndColors) {
    SystemAllocator allocator;
    DebugTextBatch batch(allocator);
    CHECK(batch.IsEmpty() && !batch.IsFull());
    batch.AddLabel(Somewhere, "white");
    batch.AddLine("title", Color::Red());
    batch.AddLabel(Vec3d(1.0, 2.0, 3.0), "green\ntwo lines", Color::Green());
    // 빈 줄은 한 줄을 띄운다.
    batch.AddLine("");
    batch.AddLine("last");
    REQUIRE(batch.Labels().Size() == 2 && batch.Lines().Size() == 3);
    CHECK(batch.TextOf(batch.Labels()[0]) == "white");
    CHECK(batch.Labels()[0].location == Somewhere && batch.Labels()[0].color == Color::White());
    CHECK(batch.TextOf(batch.Labels()[1]) == "green\ntwo lines");
    CHECK(batch.Labels()[1].color == Color::Green());
    CHECK(IsRun(batch, 0, 0, "title", Color::Red()) && IsRun(batch, 2, 0, "last", Color::White()));
    CHECK(batch.Lines()[0].runCount == 1 && batch.Lines()[1].runCount == 0);

    // 빈 글자와 유한하지 않은 자리는 넣지 않는다. 빠뜨린 것으로 세지도 않는다.
    batch.AddLabel(Somewhere, "");
    batch.AddLabel(Vec3d(platform::PlatformMath::QuietNaN<double>(), 0.0, 0.0), "nan");
    batch.AddLabel(Vec3d(0.0, 0.0, platform::PlatformMath::Infinity<double>()), "infinite");
    // 잘못된 UTF-8은 그리는 쪽이 받지 못한다(셰이퍼가 받으면 Fatal이다).
    batch.AddLabel(Somewhere, "cut \xEA\xB0");
    batch.AddLine("bad \xFF");
    CHECK(batch.Labels().Size() == 2 && batch.Lines().Size() == 3 && !batch.IsIncomplete());

    batch.Clear();
    CHECK(batch.IsEmpty());
    batch.AddLabel(Somewhere, "again");
    REQUIRE(batch.Labels().Size() == 1);
    CHECK(batch.TextOf(batch.Labels()[0]) == "again");
}

// 한 줄에 색이 다른 조각을 잇고, 줄바꿈에서 줄을 나눈다.
TEST(DebugTextBatch_KeepsRunsOfALine) {
    SystemAllocator allocator;
    DebugTextBatch batch(allocator);
    batch.BeginLine();
    batch.AddRun("State: ");
    batch.AddRun("Running", Color::Yellow());
    batch.AddRunAt(300.0f, "0.82", Color::Green());
    // 빈 글, 잘못된 UTF-8, 쓸 수 없는 자리는 넣지 않는다.
    batch.AddRun("");
    batch.AddRun("bad \xFF");
    batch.AddRunAt(-1.0f, "left");
    batch.AddRunAt(platform::PlatformMath::QuietNaN<float>(), "nan");
    REQUIRE(batch.Lines().Size() == 1 && batch.Lines()[0].runCount == 3);
    CHECK(IsRun(batch, 0, 0, "State: ", Color::White()));
    CHECK(IsRun(batch, 0, 1, "Running", Color::Yellow()));
    CHECK(IsRun(batch, 0, 2, "0.82", Color::Green()));
    const Span<const DebugTextRun> runs = batch.RunsOf(batch.Lines()[0]);
    CHECK(runs[0].x == DebugTextRunFollows && runs[1].x == DebugTextRunFollows);
    CHECK(runs[2].x == 300.0f);

    // 줄을 시작하지 않은 조각과 AddLine 뒤의 조각은 새 줄이다.
    batch.AddLine("whole");
    batch.AddRun("one\n\ntwo", Color::Red());
    batch.AddRun(" tail");
    REQUIRE(batch.Lines().Size() == 5);
    CHECK(IsRun(batch, 1, 0, "whole", Color::White()) && batch.Lines()[1].runCount == 1);
    CHECK(IsRun(batch, 2, 0, "one", Color::Red()) && batch.Lines()[3].runCount == 0);
    CHECK(IsRun(batch, 4, 0, "two", Color::Red()) && IsRun(batch, 4, 1, " tail", Color::White()));

    // AddLine도 줄을 나눈다.
    batch.Clear();
    batch.AddLine("a\nb");
    REQUIRE(batch.Lines().Size() == 2);
    CHECK(IsRun(batch, 0, 0, "a", Color::White()) && IsRun(batch, 1, 0, "b", Color::White()));
    CHECK(!batch.IsIncomplete());

    // \r\n도 줄바꿈 하나이고, 홀로 있는 \r는 글이다.
    batch.Clear();
    batch.AddLine("a\r\n\r\nb\r");
    REQUIRE(batch.Lines().Size() == 3);
    CHECK(IsRun(batch, 0, 0, "a", Color::White()) && batch.Lines()[1].runCount == 0);
    CHECK(IsRun(batch, 2, 0, "b\r", Color::White()));
}

// 바탕은 줄바꿈으로 나뉜 줄이 이어받고 다음 줄은 이어받지 않는다. 막대의 몫은 자른다.
TEST(DebugTextBatch_KeepsBackgroundsAndBars) {
    constexpr Color Shade(0, 0, 0, 100);
    SystemAllocator allocator;
    DebugTextBatch batch(allocator);
    batch.BeginLine();
    batch.SetLineBackground(Shade);
    batch.AddRun("a\nb");
    batch.AddLineBar(10.0f, 50.0f, 2.0f, Color::Yellow());
    batch.AddLineBar(0.0f, 0.0f, 0.5f, Color::Yellow());
    batch.AddLineBar(0.0f, 5.0f, platform::PlatformMath::QuietNaN<float>(), Color::Yellow());
    batch.BeginLine();
    batch.AddLineBar(0.0f, 5.0f, -1.0f, Color::Red());
    REQUIRE(batch.Lines().Size() == 3);
    CHECK(batch.Lines()[0].background == Shade && batch.Lines()[1].background == Shade);
    CHECK(batch.Lines()[2].background.a == 0);
    CHECK(batch.Lines()[0].barCount == 0);
    REQUIRE(batch.BarsOf(batch.Lines()[1]).Size() == 1);
    REQUIRE(batch.BarsOf(batch.Lines()[2]).Size() == 1);
    const DebugTextBar& full = batch.BarsOf(batch.Lines()[1])[0];
    CHECK(full.x == 10.0f && full.width == 50.0f && full.fraction == 1.0f);
    CHECK(batch.BarsOf(batch.Lines()[2])[0].fraction == 0.0f);

    // 글 뒤에 정한 바탕도 나뉜 줄 모두에 든다. 앞의 다른 줄에는 들지 않는다.
    batch.Clear();
    batch.AddLine("other");
    batch.AddRun("a\nb");
    batch.SetLineBackground(Shade);
    batch.AddRun("\nc");
    REQUIRE(batch.Lines().Size() == 4);
    CHECK(batch.Lines()[0].background.a == 0);
    CHECK(batch.Lines()[1].background == Shade && batch.Lines()[2].background == Shade);
    CHECK(batch.Lines()[3].background == Shade);
}

// 자리와 폭은 상한에서 자른다.
TEST(DebugTextBatch_CutsHugeOffsets) {
    constexpr float Huge = 3.0e38f;
    SystemAllocator allocator;
    DebugTextBatch batch(allocator);
    batch.BeginColumns(Huge);
    batch.AddRunAt(Huge, "a");
    batch.AddLineBar(Huge, Huge, 1.0f, Color::Red());
    REQUIRE(batch.Lines().Size() == 1);
    CHECK(batch.Columns()[0].x == DebugTextMaxPixels);
    CHECK(batch.RunsOf(batch.Lines()[0])[0].x == DebugTextMaxPixels);
    const DebugTextBar& bar = batch.BarsOf(batch.Lines()[0])[0];
    CHECK(bar.x == DebugTextMaxPixels && bar.width == DebugTextMaxPixels);
}

// 줄은 지금 단에 든다. 다시 시작한 단은 다른 묶음이다.
TEST(DebugTextBatch_KeepsColumns) {
    SystemAllocator allocator;
    DebugTextBatch batch(allocator);
    batch.AddLine("before");
    batch.BeginColumns(0.0f);
    batch.AddLine("left");
    batch.BeginLine();
    batch.BeginColumn(600.0f);
    // 단을 옮기면 앞줄에 이어지지 않는다.
    batch.AddRun("right");
    batch.EndColumns();
    batch.AddRun("after");
    batch.BeginColumn(-5.0f);
    batch.AddLine("again");
    batch.BeginColumns(20.0f);
    batch.AddLine("other");
    REQUIRE(batch.Lines().Size() == 7 && batch.Columns().Size() == 4);
    const Span<const DebugTextLine> lines = batch.Lines();
    CHECK(lines[0].column == DebugTextNoColumn && lines[4].column == DebugTextNoColumn);
    CHECK(lines[1].column == 0 && lines[2].column == 0 && lines[3].column == 1);
    CHECK(lines[5].column == 2 && lines[6].column == 3);
    const Span<const DebugTextColumn> columns = batch.Columns();
    CHECK(columns[0].x == 0.0f && columns[1].x == 600.0f && columns[2].x == 0.0f);
    CHECK(columns[0].group == columns[1].group && columns[1].group != columns[2].group);
    CHECK(columns[2].group != columns[3].group);
}

// 줄 중간에서 상한을 넘으면 뒤의 조각이 빠지고, 버린 줄의 조각이 앞줄에 붙지 않는다.
TEST(DebugTextBatch_LimitCountsRuns) {
    SystemAllocator allocator;
    DebugTextBatch batch(allocator);
    batch.BeginLine();
    for (usize index = 0; index < DebugTextBatchMaxItems; ++index) {
        batch.AddRun("r");
    }

    CHECK(batch.IsFull() && !batch.IsIncomplete());
    batch.AddRun("dropped");
    CHECK(batch.IsIncomplete() && batch.Lines()[0].runCount == DebugTextBatchMaxItems);
    batch.BeginLine();
    batch.AddRun("dropped");
    batch.SetLineBackground(Color::Red());
    CHECK(batch.Lines().Size() == 1 && batch.Lines()[0].background.a == 0);
    CHECK(batch.Lines()[0].runCount == DebugTextBatchMaxItems);
}

// 글자와 줄을 합친 상한이다.
TEST(DebugTextBatch_LimitCountsLabelsAndLines) {
    SystemAllocator allocator;
    DebugTextBatch batch(allocator);
    batch.AddLine("line");
    while (!batch.IsFull()) {
        batch.AddLabel(Somewhere, "label");
    }

    CHECK(batch.Labels().Size() == DebugTextBatchMaxItems - 1 && !batch.IsIncomplete());
    batch.AddLine("dropped");
    CHECK(batch.IsIncomplete() && batch.Lines().Size() == 1);
    batch.AddLabel(Somewhere, "dropped");
    CHECK(batch.Labels().Size() == DebugTextBatchMaxItems - 1);
    batch.Clear();
    CHECK(batch.IsEmpty() && !batch.IsFull() && !batch.IsIncomplete());
}

// 어느 할당이 실패해도 앞에 넣은 것은 그대로이고, 빠진 것을 안다.
TEST(DebugTextBatch_AllocationFailureKeepsEarlierItems) {
    SystemAllocator system;
    constexpr uint64 MaxAttempts = 16;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        NFailAllocator failing(system);
        DebugTextBatch batch(failing);
        failing.FailOnAttempt(attempt);
        batch.AddLabel(Somewhere, "label");
        batch.AddLine("line");
        failing.DisableFailure();
        // 조각을 넣지 못한 줄은 빈 줄로 남는다.
        const bool hasRun = !batch.Lines().IsEmpty() && batch.Lines()[0].runCount == 1;
        const usize kept = batch.Labels().Size() + (hasRun ? 1 : 0);
        CHECK(batch.IsIncomplete() == (kept < 2));
        failures += batch.IsIncomplete() ? 1u : 0u;
        batch.AddLine("after");
        REQUIRE(!batch.Lines().IsEmpty());
        CHECK(IsRun(batch, batch.Lines().Size() - 1, 0, "after", Color::White()));
        if (!batch.Labels().IsEmpty()) {
            CHECK(batch.TextOf(batch.Labels()[0]) == "label");
        }

        if (kept == 2) {
            break;
        }
    }

    CHECK(failures > 0 && failures < MaxAttempts);
}

} // namespace rocks::test::debug_text_source_tests_file

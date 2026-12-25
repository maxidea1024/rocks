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
    CHECK(batch.TextOf(batch.Lines()[0]) == "title" && batch.Lines()[0].color == Color::Red());
    CHECK(batch.TextOf(batch.Lines()[1]).IsEmpty());
    CHECK(batch.TextOf(batch.Lines()[2]) == "last" && batch.Lines()[2].color == Color::White());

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
        const usize kept = batch.Labels().Size() + batch.Lines().Size();
        CHECK(batch.IsIncomplete() == (kept < 2));
        failures += batch.IsIncomplete() ? 1u : 0u;
        batch.AddLine("after");
        REQUIRE(!batch.Lines().IsEmpty());
        CHECK(batch.TextOf(batch.Lines()[batch.Lines().Size() - 1]) == "after");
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

#include "../Private/HlodTransition.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 셀이 오르내릴 때의 대신 전환 시험이다(Docs/Design/Hlod 6.1–6.6절). 월드 스트리밍과 렌더 장면은
// 시험이 흉내 낸다.
namespace rocks::hlod_transition_tests_file {

using detail::HlodStandInState;
using detail::HlodTransition;
using detail::HlodTransitionSettings;
using detail::IHlodTransitionHost;

namespace {

constexpr uint32 MaxCells = 8;
constexpr uint32 MaxStandIns = 8;
constexpr uint64 Millisecond = 1'000'000;
constexpr uint64 MaxWait = 100 * Millisecond;
// 거의 모든 시험이 쓰는 표다: 보통 셀 둘(0, 1), 둘을 대신하는 단계 0 셀(2), 그것을 대신하는 단계 1
// 셀(3).
constexpr uint32 Near = 0;
constexpr uint32 Other = 1;
constexpr uint32 Stage0 = 2;
constexpr uint32 Stage1 = 3;
constexpr uint32 NearStandIn = 0;
constexpr uint32 OtherStandIn = 1;
constexpr uint32 FarStandIn = 2;

struct FakeHost final : IHlodTransitionHost {
    bool IsCellAllowed(uint32 cell) const noexcept override {
        return allowed[cell];
    }

    bool IsCellWanted(uint32 cell) const noexcept override {
        return wanted[cell];
    }

    bool HasCellFailed(uint32 cell) const noexcept override {
        return failed[cell];
    }

    bool IsStandInReady(uint32 standIn) const noexcept override {
        return ready[standIn];
    }

    bool IsComponentReady(ObjectHandle component) const noexcept override {
        ++queries;
        return component.slot < readyComponents;
    }

    void ApplyStandIn(uint32 standIn, HlodStandInState state) noexcept override {
        ++applies;
        applied[standIn] = state;
    }

    bool allowed[MaxCells];
    bool wanted[MaxCells];
    bool failed[MaxCells]{};
    bool ready[MaxStandIns]{};
    // 번호가 이보다 작은 Component가 준비됐다.
    uint32 readyComponents = 0;
    mutable uint32 queries = 0;
    uint32 applies = 0;
    HlodStandInState applied[MaxStandIns]{};
};

struct Scene {
    // 보통 셀 둘과 두 단계의 HLOD 셀이다.
    Scene() noexcept : cells(allocator), transition(allocator, host) {
        for (uint32 cell = 0; cell < MaxCells; ++cell) {
            host.allowed[cell] = true;
            host.wanted[cell] = true;
        }

        ready = AddCell(0, 0) && AddCell(0, 0) && AddCell(Near, 2) && AddCell(Stage0, 1) &&
                transition.Start(cells.View()).IsOk();
        settings.maxWaitNanoseconds = MaxWait;
        transition.SetSettings(settings, now);
    }

    // first부터 count개의 셀을 대신하는 셀을 더한다. 0개면 보통 셀이다.
    bool AddCell(uint32 first, uint32 count) noexcept {
        StreamingCellInfo cell(allocator);
        cell.hlod = count != 0;
        for (uint32 index = 0; index < count; ++index) {
            if (!cell.hlodSources.TryPushBack(
                    HlodCellSource{Guid{1, index + uint64{1}}, first + index})) {
                return false;
            }
        }

        return cells.TryPushBack(Move(cell)).IsOk();
    }

    // 셀을 편입한다. 대신은 모두 붙인다. components는 기다릴 Component 수다.
    void Adopt(uint32 cell, uint32 components = 0) noexcept {
        for (uint32 number = 0; number < transition.StandInCount(); ++number) {
            const Guid actor{1, number == OtherStandIn ? 2u : 1u};
            if (transition.FindStandIn(cell, actor) == number) {
                transition.AttachStandIn(number, now);
            }
        }

        Array<ObjectHandle> waiting(allocator);
        for (uint32 number = 0; number < components; ++number) {
            ObjectHandle handle;
            handle.slot = number;
            CHECK(waiting.TryPushBack(handle));
        }

        transition.FinishAdoption(cell, Move(waiting), now);
    }

    void Remove(uint32 cell) noexcept {
        transition.RemoveCell(cell, now);
    }

    void Step(uint64 milliseconds = 10, bool paused = false) noexcept {
        now += milliseconds * Millisecond;
        transition.Advance(now, paused);
    }

    bool Shows(uint32 standIn) const noexcept {
        return transition.State(standIn) == HlodStandInState::Shown;
    }

    SystemAllocator allocator;
    FakeHost host;
    Array<StreamingCellInfo> cells;
    HlodTransition transition;
    HlodTransitionSettings settings;
    uint64 now = 1000 * Millisecond;
    bool ready = false;
};

} // namespace

// 대신은 셀 순, 그 안에서 Actor 순으로 번호를 받는다.
TEST(HlodTransition_FindsStandIns) {
    Scene f;
    REQUIRE(f.ready);
    CHECK(f.transition.StandInCount() == 3);
    CHECK(f.transition.FindStandIn(Stage0, Guid{1, 1}) == NearStandIn);
    CHECK(f.transition.FindStandIn(Stage0, Guid{1, 2}) == OtherStandIn);
    CHECK(f.transition.FindStandIn(Stage1, Guid{1, 1}) == FarStandIn);
    CHECK(f.transition.FindStandIn(Stage1, Guid{1, 2}) == HlodTransition::NoStandIn);
    CHECK(f.transition.FindStandIn(Near, Guid{1, 1}) == HlodTransition::NoStandIn);
    CHECK(f.transition.FindStandIn(99, Guid{1, 1}) == HlodTransition::NoStandIn);
    CHECK(f.transition.HasStandIns(Near) && f.transition.HasStandIns(Stage0));
    CHECK(!f.transition.HasStandIns(Stage1) && !f.transition.HasStandIns(99));

    // 자기나 뒤의 셀을 가리키면 거절하고 비운다.
    CHECK(f.cells[Stage0].hlodSources.TryPushBack(HlodCellSource{Guid{1, 3}, Stage0}));
    CHECK(f.transition.Start(f.cells.View()).Error() == ErrorCode::CorruptData);
    CHECK(f.transition.StandInCount() == 0);
}

// 소스 셀이 없으면 대신이 보이고, 더 가까운 단계가 올라오면 먼 단계가 숨는다.
TEST(HlodTransition_ShowsTheNearestStage) {
    Scene f;
    REQUIRE(f.ready);
    f.Adopt(Stage1);
    CHECK(f.Shows(FarStandIn) && f.host.applied[FarStandIn] == HlodStandInState::Shown);

    f.Adopt(Stage0);
    CHECK(f.Shows(NearStandIn) && f.Shows(OtherStandIn) && !f.Shows(FarStandIn));

    f.Adopt(Near);
    CHECK(!f.Shows(NearStandIn) && f.Shows(OtherStandIn) && !f.Shows(FarStandIn));

    f.Remove(Near);
    CHECK(f.Shows(NearStandIn));
    f.Remove(Stage0);
    CHECK(f.Shows(FarStandIn));
    // 내려간 셀의 대신은 숨은 것이고 따로 알리지 않는다.
    CHECK(!f.Shows(NearStandIn) && f.host.applied[NearStandIn] == HlodStandInState::Shown);
}

// 소스가 이미 올라와 있는 자리에 온 HLOD 셀은 한 번도 보이지 않는다.
TEST(HlodTransition_LateStandInStaysHidden) {
    Scene f;
    REQUIRE(f.ready);
    f.Adopt(Near);
    f.Adopt(Stage0);
    CHECK(!f.Shows(NearStandIn) && f.Shows(OtherStandIn));
    CHECK(f.host.applies == 1);
}

// 중간 단계가 없어도 그 아래 셀이 모두 와 있으면 먼 단계는 숨는다. 일부만 와 있으면 보인다.
TEST(HlodTransition_CoversThroughAMissingStage) {
    Scene f;
    REQUIRE(f.ready);
    f.Adopt(Stage1);
    f.Adopt(Near);
    CHECK(f.Shows(FarStandIn) && !f.transition.IsCovered(Stage0));
    f.Adopt(Other);
    CHECK(!f.Shows(FarStandIn) && f.transition.IsCovered(Stage0));
    f.Remove(Near);
    CHECK(f.Shows(FarStandIn) && !f.transition.IsCovered(Stage0));
}

// 올라온 셀이 그릴 준비를 마칠 때까지 대신이 남는다. 준비된 Component는 다시 묻지 않는다.
TEST(HlodTransition_WaitsForTheArrivingCell) {
    Scene f;
    REQUIRE(f.ready);
    f.Adopt(Stage0);
    f.Adopt(Near, 3);
    CHECK(f.Shows(NearStandIn));
    f.host.readyComponents = 2;
    f.Step();
    CHECK(f.Shows(NearStandIn) && f.host.queries == 3);
    f.Step();
    CHECK(f.host.queries == 4);
    f.host.readyComponents = 3;
    f.Step();
    CHECK(!f.Shows(NearStandIn) && f.host.queries == 5);
    CHECK(f.transition.Stats().longestArrivalNanoseconds == 30 * Millisecond);
    // 뒤에 준비가 풀려도(머티리얼 바꾸기 등) 대신은 돌아오지 않는다.
    f.host.readyComponents = 0;
    f.Step();
    CHECK(!f.Shows(NearStandIn) && f.host.queries == 5);
}

// 상한은 일시정지와 상관없이 흐른다. 넘으면 그대로 바꾸고 센다.
TEST(HlodTransition_ArrivalGivesUpAfterTheLimit) {
    Scene f;
    REQUIRE(f.ready);
    f.Adopt(Stage0);
    f.Adopt(Near, 1);
    f.Step(99, true);
    CHECK(f.Shows(NearStandIn));
    f.Step(1, true);
    CHECK(!f.Shows(NearStandIn));
    CHECK(f.transition.Stats().arrivalTimeouts == 1);
    CHECK(f.transition.Stats().longestArrivalNanoseconds == 0);
}

// 한 프레임에 묻는 수의 상한은 셀을 넘어 이어진다.
TEST(HlodTransition_LimitsQueriesPerFrame) {
    Scene f;
    REQUIRE(f.ready);
    f.settings.maxQueries = 4;
    f.transition.SetSettings(f.settings, f.now);
    f.Adopt(Stage0);
    f.Adopt(Near, 3);
    f.Adopt(Other, 3);
    f.host.readyComponents = 3;
    f.Step();
    CHECK(f.host.queries == 4);
    CHECK(!f.Shows(NearStandIn) && f.Shows(OtherStandIn));
    f.Step();
    CHECK(f.host.queries == 6 && !f.Shows(OtherStandIn));
}

// 기다리는 셀이 다시 내려가면 대신은 그대로다.
TEST(HlodTransition_ArrivalRemovedEarly) {
    Scene f;
    REQUIRE(f.ready);
    f.Adopt(Stage0);
    const uint32 applies = f.host.applies;
    f.Adopt(Near, 1);
    f.Remove(Near);
    f.Step(1000);
    CHECK(f.Shows(NearStandIn) && f.host.applies == applies && f.host.queries == 0);
    CHECK(f.transition.Stats().arrivalTimeouts == 0);
}

// 내려갈 셀은 대신이 준비될 때까지 남는다.
TEST(HlodTransition_HoldsUntilTheStandInIsReady) {
    Scene f;
    REQUIRE(f.ready);
    f.Adopt(Stage0);
    f.Adopt(Near);
    f.host.wanted[Near] = false;
    CHECK(f.transition.ShouldHold(Near));
    CHECK(f.transition.State(NearStandIn) == HlodStandInState::Preparing);
    f.Step();
    CHECK(f.transition.State(NearStandIn) == HlodStandInState::Preparing);
    f.host.ready[NearStandIn] = true;
    CHECK(!f.transition.ShouldHold(Near));
    f.Remove(Near);
    CHECK(f.Shows(NearStandIn));
    f.Step();
    f.Step();
    CHECK(f.Shows(NearStandIn));
    // 대신하는 것이 없는 셀은 바로 내린다.
    CHECK(!f.transition.ShouldHold(Stage1));
}

// 셀을 다시 바라면 준비를 그만두고, 기다린 시간도 지운다.
TEST(HlodTransition_StopsPreparingWhenNobodyAsks) {
    Scene f;
    REQUIRE(f.ready);
    f.Adopt(Stage0);
    f.Adopt(Near);
    CHECK(f.transition.ShouldHold(Near));
    f.Step(90);
    CHECK(f.transition.ShouldHold(Near));
    f.Step(90);
    f.Step();
    CHECK(f.transition.State(NearStandIn) == HlodStandInState::Hidden);
    CHECK(f.host.applied[NearStandIn] == HlodStandInState::Hidden);
    // 다시 물으면 처음부터 잰다.
    CHECK(f.transition.ShouldHold(Near));
    f.Step(90);
    CHECK(f.transition.ShouldHold(Near));
    f.Step(90);
    CHECK(f.transition.ShouldHold(Near));
    f.Step(10);
    CHECK(!f.transition.ShouldHold(Near));
    CHECK(f.transition.Stats().holdTimeouts == 1);
}

// 처음 물은 프레임 앞의 시간과 일시정지한 시간은 기다린 시간이 아니다. 멈춘 동안 준비도 그대로다.
TEST(HlodTransition_PauseDoesNotSpendTheHoldLimit) {
    Scene f;
    REQUIRE(f.ready);
    f.Adopt(Stage0);
    f.Adopt(Near);
    f.Step();
    CHECK(f.transition.ShouldHold(Near));
    f.Step(5000);
    f.Step(5000, true);
    f.Step(5000, true);
    CHECK(f.transition.State(NearStandIn) == HlodStandInState::Preparing);
    CHECK(f.transition.ShouldHold(Near));
    f.Step(50);
    CHECK(f.transition.ShouldHold(Near));
}

// 여러 단계가 함께 내려가면 더 먼 단계를 기다린다. 준비는 모두 함께 시작한다.
TEST(HlodTransition_HandsOverToAFartherStage) {
    for (const bool failed : {false, true}) {
        Scene f;
        REQUIRE(f.ready);
        f.Adopt(Stage1);
        if (!failed) {
            f.Adopt(Stage0);
        }

        f.Adopt(Near);
        f.Adopt(Other);
        f.host.wanted[Near] = false;
        // 단계 0을 더 바라지 않거나, 바라지만 읽지 못했다.
        f.host.wanted[Stage0] = failed;
        f.host.failed[Stage0] = failed;
        CHECK(f.transition.ShouldHold(Near));
        CHECK(f.transition.State(FarStandIn) == HlodStandInState::Preparing);
        CHECK(f.transition.State(NearStandIn) == HlodStandInState::Hidden);
        f.Step();
        f.host.ready[FarStandIn] = true;
        CHECK(!f.transition.ShouldHold(Near));
        f.Remove(Near);
        if (!failed) {
            f.Remove(Stage0);
        }

        CHECK(f.Shows(FarStandIn));
    }
}

// 아직 읽히는 대신은 기다리고, 층이 꺼졌거나 더 먼 단계가 없거나 게임이 없앤 대신은 기다리지
// 않는다.
TEST(HlodTransition_WaitsOnlyForStandInsThatCome) {
    Scene f;
    REQUIRE(f.ready);
    f.Adopt(Near);
    f.Adopt(Other);
    CHECK(f.transition.ShouldHold(Near));
    f.host.allowed[Stage0] = false;
    CHECK(!f.transition.ShouldHold(Near));
    f.host.allowed[Stage0] = true;
    f.host.wanted[Stage0] = false;
    // 단계 1을 바라지만 아직 오지 않았다.
    CHECK(f.transition.ShouldHold(Near));
    f.host.wanted[Stage1] = false;
    CHECK(!f.transition.ShouldHold(Near));

    f.host.wanted[Stage0] = true;
    f.Adopt(Stage0);
    f.transition.DetachStandIn(NearStandIn);
    CHECK(!f.transition.ShouldHold(Near));
}

// 아래 셀이 모두 와 있는 HLOD 셀은 내려가도 화면이 그대로라 기다리지 않는다.
TEST(HlodTransition_CoveredHlodCellLeavesAtOnce) {
    Scene f;
    REQUIRE(f.ready);
    f.Adopt(Stage1);
    f.Adopt(Stage0);
    CHECK(f.transition.ShouldHold(Stage0));
    f.Adopt(Near);
    f.Adopt(Other);
    CHECK(!f.transition.ShouldHold(Stage0));
    f.Remove(Stage0);
    f.Step();
    f.Step();
    CHECK(f.transition.State(FarStandIn) == HlodStandInState::Hidden);
}

// 준비를 기다리지 않는 설정이면 바로 바꾼다.
TEST(HlodTransition_CanSwitchWithoutWaiting) {
    Scene f;
    REQUIRE(f.ready);
    f.Adopt(Stage0);
    f.Adopt(Near, 1);
    f.settings.waits = false;
    f.transition.SetSettings(f.settings, f.now);
    CHECK(f.transition.IsSettled(f.now));
    CHECK(!f.transition.ShouldHold(Near));
    f.Step();
    CHECK(!f.Shows(NearStandIn) && f.host.queries == 0);
    f.Adopt(Other, 1);
    CHECK(!f.Shows(OtherStandIn));
}

// 끄면 모든 대신이 바로 숨고, 켜면 덮이지 않은 것만 돌아온다.
TEST(HlodTransition_CanBeTurnedOff) {
    Scene f;
    REQUIRE(f.ready);
    f.Adopt(Stage0);
    f.Adopt(Near);
    CHECK(f.transition.ShouldHold(Near));
    f.settings.enabled = false;
    f.transition.SetSettings(f.settings, f.now);
    CHECK(f.transition.State(NearStandIn) == HlodStandInState::Hidden);
    CHECK(f.transition.State(OtherStandIn) == HlodStandInState::Hidden);
    CHECK(!f.transition.ShouldHold(Near));
    f.settings.enabled = true;
    f.transition.SetSettings(f.settings, f.now);
    CHECK(f.transition.State(NearStandIn) == HlodStandInState::Hidden);
    CHECK(f.Shows(OtherStandIn));
}

// 로딩이 끝났는지는 보이는 대신의 준비로 답한다. 대신마다 상한까지만 기다린다.
TEST(HlodTransition_LoadSettlesWithVisibleStandIns) {
    Scene f;
    REQUIRE(f.ready);
    CHECK(f.transition.IsSettled(f.now));
    f.Adopt(Near);
    f.Adopt(Stage0);
    // 숨은 NearStandIn은 준비되지 않았어도 세지 않는다.
    CHECK(!f.transition.IsSettled(f.now));
    f.host.ready[OtherStandIn] = true;
    CHECK(f.transition.IsSettled(f.now));
    f.host.ready[OtherStandIn] = false;
    CHECK(!f.transition.IsSettled(f.now + MaxWait - 1));
    CHECK(f.transition.IsSettled(f.now + MaxWait));
}

// 셀이 아무 차례로 오르내려도 보이는 대신은 6.1절의 정의를 처음부터 계산한 것과 같다.
TEST(HlodTransition_MatchesTheDefinition) {
    Scene f;
    REQUIRE(f.ready);
    bool adopted[4]{};
    uint64 random = 0x9e3779b97f4a7c15ull;
    for (uint32 step = 0; step < 2000; ++step) {
        random ^= random << 13;
        random ^= random >> 7;
        random ^= random << 17;
        const uint32 cell = static_cast<uint32>(random >> 32) % 4;
        if (adopted[cell]) {
            f.Remove(cell);
        } else {
            f.Adopt(cell);
        }

        adopted[cell] = !adopted[cell];
        const bool nearBoth = adopted[Near] && adopted[Other];
        const bool stage0 = adopted[Stage0] || nearBoth;
        REQUIRE(f.transition.IsCovered(Near) == adopted[Near]);
        REQUIRE(f.transition.IsCovered(Stage0) == stage0);
        REQUIRE(f.transition.IsCovered(Stage1) == (adopted[Stage1] || stage0));
        REQUIRE(f.Shows(NearStandIn) == (adopted[Stage0] && !adopted[Near]));
        REQUIRE(f.Shows(OtherStandIn) == (adopted[Stage0] && !adopted[Other]));
        REQUIRE(f.Shows(FarStandIn) == (adopted[Stage1] && !stage0));
        // 셀은 편입하는 때와 상관없이 프레임을 지난다.
        if (step % 3 == 0) {
            f.Step();
        }
    }
}

// 보통 셀을 무시하면 올라온 가장 가까운 단계의 대신이 보이고, 되돌리면 모두 숨는다.
TEST(HlodTransition_IgnoringSourcesShowsTheNearestStage) {
    Scene f;
    REQUIRE(f.ready);
    for (const uint32 cell : {Near, Other, Stage0, Stage1}) {
        f.Adopt(cell);
    }

    CHECK((!f.Shows(NearStandIn) && !f.Shows(OtherStandIn) && !f.Shows(FarStandIn)));
    f.settings.ignoresSources = true;
    f.transition.SetSettings(f.settings, f.now);
    CHECK((f.Shows(NearStandIn) && f.Shows(OtherStandIn) && !f.Shows(FarStandIn)));
    f.Remove(Stage0);
    CHECK(f.Shows(FarStandIn));
    f.settings.ignoresSources = false;
    f.transition.SetSettings(f.settings, f.now);
    CHECK(!f.Shows(FarStandIn));
}

} // namespace rocks::hlod_transition_tests_file

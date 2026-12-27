#include "../../GameplayDebugger/Tests/DebuggerPanel.h"
#include "../../WorldIntegration/Tests/AnimationGraphNodeRig.h"
#include "../../WorldIntegration/Tests/AnimationPostProcessRig.h"
#include "../Private/AnimationDebuggerCategories.h"

#include <Core/Text/String.h>
#include <GameplayDebugger/GameplayDebuggerCatalog.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <TestSupport/NFailAllocator.h>
#include <World/ObjectName.h>

// 게임플레이 디버거의 Animation 항목이다(Docs/Design/AnimationGraph 20.5절). 글의 내용은
// SkeletalMeshAnimationText 시험이 본다.
namespace rocks::test {
namespace animation_debugger_category_tests_file {

using namespace graph_component_fixture;
using gameplay_debugger_test::DebuggerPanel;

// 부분을 켜고 끄는 키의 차례다.
constexpr usize NodesKey = 0;
constexpr usize PlaybacksKey = 1;
constexpr usize CompositionsKey = 2;
constexpr usize StatesKey = 3;
constexpr usize CurvesKey = 4;

constexpr Color OffColor(128, 128, 128);
constexpr double Quarter = 0.25;

struct AnimationPanel : DebuggerPanel {
    AnimationPanel() noexcept
        : DebuggerPanel(animation_debug::AnimationDebuggerCategories(), "Animation") {
    }

    bool Has(StringView prefix) const noexcept {
        return FindLine(prefix) < LineCount();
    }

    // prefix로 시작하는 줄의 색이다. 줄은 한 조각이다. 없으면 투명한 검정이다.
    Color LineColor(StringView prefix) const noexcept {
        const usize line = FindLine(prefix);
        if (line == LineCount()) {
            return Color(0, 0, 0, 0);
        }

        const auto runs = report.Texts().RunsOf(report.Texts().Lines()[line]);
        return runs.Size() == 1 ? runs[0].color : Color(0, 0, 0, 0);
    }
};

template <typename Rig>
ObjectHandle OwnerOf(Rig& rig) noexcept {
    ObjectHandle owner;
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        owner = c.GetOwner();
        return true;
    }));
    return owner;
}

// 엔진 모듈을 시작해 둔다.
struct EngineModules {
    EngineModules() noexcept : held(ProcessModules().StartEngineGroup().IsOk()) {
    }

    ~EngineModules() {
        if (held) {
            ProcessModules().ShutdownEngineGroup();
        }
    }

    EngineModules(const EngineModules&) = delete;
    EngineModules& operator=(const EngineModules&) = delete;

    const bool held;
};

TEST(AnimationDebugger_IsOfferedByTheModule) {
    const EngineModules modules;
    REQUIRE(modules.held);
    auto* const catalog = ProcessModules().Services().Find<GameplayDebuggerCatalog>();
    REQUIRE(catalog != nullptr);
    SystemAllocator allocator;
    Array<GameplayDebuggerCategoryType> types(allocator);
    REQUIRE(catalog->Collect(types));
    usize found = 0;
    for (const GameplayDebuggerCategoryType& type : types) {
        if (type.name == StringView("Animation")) {
            ++found;
            CHECK(type.slot == GameplayDebuggerAnySlot && !type.enabledByDefault &&
                  type.needsTarget && type.keys.Size() == CurvesKey + 1);
        }
    }

    CHECK(found == 1);
}

// 부분마다 제목이 있고, 끄면 그 부분만 사라진다.
TEST(AnimationDebugger_PartsAreShownAndHidden) {
    PostRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.Apply(Attack, rig.Make()) &&
            !rig.Play(Attack).IsNull() && rig.Tick(Quarter));
    World& world = *rig.fixture.world;
    const ObjectHandle actor = OwnerOf(rig);
    AnimationPanel panel;
    panel.Collect(world, actor);
    CHECK(panel.Says(0, "[Alt+1] Nodes  [Alt+2] Playbacks  [Alt+3] Compositions  [Alt+4] States  "
                        "[Alt+5] Curves"));
    CHECK(panel.RunColor(0, "Nodes") == Color::Green() && panel.RunColor(0, "Curves") == OffColor);
    CHECK(panel.LineColor("Animation graph: ") == Color::White());
    CHECK(panel.LineColor("  Speed: ") == Color::Yellow());
    struct Section {
        usize key;
        StringView title;
    };
    constexpr Section Sections[] = {{NodesKey, "Nodes:"},
                                    {PlaybacksKey, "Playbacks:"},
                                    {CompositionsKey, "Compositions:"},
                                    {StatesKey, "Parameters:"}};
    for (const Section& section : Sections) {
        CHECK(panel.LineColor(section.title) == Color::White());
        panel.Press(world, actor, section.key);
        panel.Collect(world, actor);
        for (const Section& other : Sections) {
            CHECK(panel.Has(other.title) == (other.key != section.key));
        }

        panel.Press(world, actor, section.key);
        panel.Collect(world, actor);
    }

    // 모두 꺼도 무엇을 재생하는지는 보인다.
    for (const Section& section : Sections) {
        panel.Press(world, actor, section.key);
    }

    panel.Collect(world, actor);
    CHECK(panel.LineCount() == 2 && panel.FindLine("Animation graph: ") == 1);
}

TEST(AnimationDebugger_PlaybackColors) {
    NodeRig rig;
    REQUIRE(rig.ready && rig.UseGraph(rig.NewSyncGraph(false)) && rig.Tick(Quarter));
    AnimationPanel panel;
    panel.Collect(*rig.fixture.world, OwnerOf(rig));
    const usize title = panel.FindLine("Playbacks:");
    REQUIRE(title + 2 < panel.LineCount());
    const auto colorAt = [&](usize line) noexcept {
        return panel.report.Texts().RunsOf(panel.report.Texts().Lines()[line])[0].color;
    };
    CHECK(colorAt(title + 1) == Color::Green() && colorAt(title + 2) == Color::Yellow());
}

// 가중이 0%인 노드와 재생은 흐리다.
TEST(AnimationDebugger_IdleNodesAreGray) {
    PostRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.Set("Speed", 0.001f) && rig.Tick(Quarter));
    AnimationPanel panel;
    panel.Collect(*rig.fixture.world, OwnerOf(rig));
    CHECK(panel.LineColor("        Play Clip 0%") == OffColor);
    CHECK(panel.LineColor("        Play Clip 100%") == Color::Yellow());
}

TEST(AnimationDebugger_CurvesStartHidden) {
    PostRig rig;
    REQUIRE(rig.ready && rig.HoldClip() && rig.Tick(0.0));
    World& world = *rig.fixture.world;
    const ObjectHandle actor = OwnerOf(rig);
    AnimationPanel panel;
    panel.Collect(world, actor);
    CHECK(panel.RunColor(0, "Curves") == OffColor && !panel.Has("Curves:"));
    CHECK(panel.LineColor("Single animation: ") == Color::White());
    panel.Press(world, actor, CurvesKey);
    panel.Collect(world, actor);
    CHECK(panel.RunColor(0, "Curves") == Color::Green());
    CHECK(panel.LineColor("Curves:") == Color::White());
    CHECK(panel.LineColor("  m0: ") == Color::Yellow());
}

// 컴포넌트가 둘이면 이름을 앞에 쓴다. 따르는 것은 따르는 대상만 쓴다.
TEST(AnimationDebugger_SeveralMeshes) {
    PostRig rig;
    REQUIRE(rig.ready && rig.UseGraph());
    World& world = *rig.fixture.world;
    const ObjectHandle actor = OwnerOf(rig);
    const auto second = world.AddComponent<SkeletalMeshComponent>(actor);
    REQUIRE(second && world.With<SkeletalMeshComponent>(
                          second.Value(), [&](SkeletalMeshComponent& c) noexcept {
                              return c.SetLeaderPoseComponent(rig.component);
                          }));
    AnimationPanel panel;
    panel.Collect(world, actor);
    const auto isNamed = [&](ObjectHandle mesh, usize line) noexcept {
        char buffer[128];
        FixedStringBuilder name(buffer);
        AppendObjectName(world, mesh, name);
        return panel.Says(line, "Skeletal mesh: {}", name.View());
    };
    CHECK(isNamed(rig.component, 1) && panel.FindLine("Animation graph: ") == 2);
    const usize follower = panel.FindLine("Follows: ");
    REQUIRE(follower + 1 == panel.LineCount());
    CHECK(isNamed(second.Value(), follower - 1));

    // 파괴를 기다리는 것은 세지 않는다.
    REQUIRE(world.DestroyComponent(second.Value()));
    panel.Collect(world, actor);
    CHECK(panel.FindLine("Animation graph: ") == 1 && !panel.Has("Skeletal mesh: "));
}

TEST(AnimationDebugger_TargetWithoutAMesh) {
    PostRig rig;
    REQUIRE(rig.ready);
    World& world = *rig.fixture.world;
    const auto actor = world.SpawnActor<mesh_fixture::EmptyActor>();
    REQUIRE(actor);
    AnimationPanel panel;
    panel.Collect(world, actor.Value());
    CHECK(panel.LineCount() == 1 && panel.Says(0, "Skeletal mesh: none"));
    // 사라진 대상도 같다.
    REQUIRE(world.DestroyActor(actor.Value()) && world.Settle());
    panel.Collect(world, actor.Value());
    CHECK(panel.LineCount() == 1 && panel.Says(0, "Skeletal mesh: none"));
}

// 메모리가 모자라면 쓴 데까지 보이고, 다 보이지 못했다고 알린다.
TEST(AnimationDebugger_AllocationFailures) {
    PostRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.Tick(Quarter));
    World& world = *rig.fixture.world;
    const ObjectHandle actor = OwnerOf(rig);
    AnimationPanel whole;
    whole.Collect(world, actor);
    constexpr uint64 MaxAttempts = 1024;
    uint64 failures = 0;
    bool finished = false;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !finished; ++attempt) {
        NFailAllocator failing(rig.fixture.allocator);
        auto made = animation_debug::AnimationDebuggerCategories()[0].create(failing);
        REQUIRE(made);
        GameplayDebuggerReport report(rig.fixture.allocator);
        failing.FailOnAttempt(attempt);
        made.Value()->Collect(whole.ContextOf(world, actor, {}), report);
        finished = failing.Attempts() < attempt;
        failing.DisableFailure();
        CHECK(report.IsIncomplete() == !finished);
        // 남은 줄은 전체의 앞부분이다. 끊긴 마지막 줄만 짧을 수 있다.
        const usize count = report.Texts().Lines().Size();
        REQUIRE(count <= whole.LineCount());
        for (usize line = 0; line < count; ++line) {
            StringBuilder<> found(rig.fixture.allocator);
            StringBuilder<> expected(rig.fixture.allocator);
            gameplay_debugger_test::ReadLine(report.Texts(), line, found);
            gameplay_debugger_test::ReadLine(whole.report.Texts(), line, expected);
            CHECK(!found.IsEmpty() && expected.View().StartsWith(found.View()));
            CHECK(line + 1 == count || found.View() == expected.View());
        }

        CHECK(!finished || report.Texts().Lines().Size() == whole.LineCount());
        failures += finished ? 0 : 1;
    }

    CHECK(finished && failures > 0);
}

} // namespace animation_debugger_category_tests_file
} // namespace rocks::test

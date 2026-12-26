#include "ScriptStreamingTestSupport.h"

#include <Base/InitializerList.h>

// 월드 층 함수와 `World.Prefetch` 시험이다(Docs/Design/ScriptRuntime/52-EI4e.ko.md 52.4·52.5절).
using namespace rocks;
using namespace rocks::test::script_streaming;
namespace script_layer_tests_file {

namespace {

constexpr StringView Functions = R"(fn CodeOf(error: Error?): int {
    if (error == null) { return 0; }
    if (error == Error.InvalidArgument) { return 1; }
    if (error == Error.LoadFailed) { return 2; }
    if (error == Error.NotAuthority) { return 3; }
    if (error == Error.Failed) { return 4; }
    if (error == Error.NotFound) { return 5; }
    if (error == Error.Unsupported) { return 6; }
    return 9;
}

fn NumberOf(state: WorldLayerState): int {
    if (state == WorldLayerState.Activated) { return 2; }
    if (state == WorldLayerState.Loaded) { return 1; }
    return 0;
}
)";
constexpr StringView ProgramHead = R"(
event Actor.Wake();

class Keeper : Actor {
    @edit var Target: Actor? = null;
    var Outcome: int = -1;
    var Other: int = -1;
    var Seen: int = -1;
    var Before: int = -1;
    var Ahead: StreamingHold? = null;
)";
// 층은 `on Start`에서 다룬다.
constexpr StringView StartEntry = R"(
    on Start() {
)";
// 필드에 둔 handle은 `on Start` 밖에서 기다린다.
constexpr StringView WakeEntry = R"(
    on Start() { emit this.Wake(); }

    @skipWhileBusy
    on this.Wake() {
)";
constexpr StringView ProgramTail = R"(
    }
}
)";
constexpr TypeId KeeperType{0, 0xE01};
constexpr Guid OutcomeId{0, 0xE12};
constexpr Guid OtherId{0, 0xE13};
constexpr Guid SeenId{0, 0xE14};
constexpr Guid BeforeId{0, 0xE15};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Keeper", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Target", "id": "00000000000000000000000000000d11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Outcome", "id": "00000000000000000000000000000e12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Other", "id": "00000000000000000000000000000e13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Seen", "id": "00000000000000000000000000000e14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Before", "id": "00000000000000000000000000000e15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Ahead", "id": "00000000000000000000000000000e16", "aliases": [], "retired": false }
] })json";

const StreamingProgram StartProgram{ProgramHead, StartEntry, ProgramTail,
                                    Manifest,    KeeperType, Compiled::DefaultPackage,
                                    Functions};
const StreamingProgram WakeProgram{
    ProgramHead, WakeEntry, ProgramTail, Manifest, KeeperType, Compiled::DefaultPackage, Functions};

// 같은 필드를 WorldService에 둔다.
constexpr StringView ServiceHead = R"(
class Keeper : WorldService {
    var Outcome: int = -1;
    var Other: int = -1;
    var Seen: int = -1;
    var Before: int = -1;
)";
constexpr StringView ServiceManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Keeper", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Outcome", "id": "00000000000000000000000000000e12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Other", "id": "00000000000000000000000000000e13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Seen", "id": "00000000000000000000000000000e14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Before", "id": "00000000000000000000000000000e15", "aliases": [], "retired": false }
] })json";
constexpr StringView ServicePackage =
    R"({ name: "Game", sparks: 1, profile: "full", services: ["Main.Keeper"] })";
const StreamingProgram ServiceProgram{ServiceHead, StartEntry,     ProgramTail, ServiceManifest,
                                      KeeperType,  ServicePackage, Functions};

// 층을 켜고 그 셀이 들어올 때까지 기다린다.
constexpr StringView LightNight = R"(
        let night: WorldLayerAsset = Asset("/Game/Layers/Night");
        Before = NumberOf(World.LayerState(night));
        let changed = World.SetLayer(night, WorldLayerState.Activated);
        Other = CodeOf(changed.Error);
        Seen = NumberOf(World.LayerState(night));
        let ready = await World.LayerReady(night);
        Outcome = CodeOf(ready.Error);
)";

constexpr int64 StateUnloaded = 0;
constexpr int64 StateActivated = 2;

struct LayerScene : public ScriptStreamingScene {
    explicit LayerScene(StringView body,
                        SceneOptions options = {.cells = 2, .stacked = true, .layered = true},
                        bool spawnFirst = false) noexcept
        : ScriptStreamingScene(StartProgram, body, options, spawnFirst) {
    }
};

struct PrefetchScene : public ScriptStreamingScene {
    explicit PrefetchScene(StringView body, SceneOptions options = {.cells = 2}) noexcept
        : ScriptStreamingScene(WakeProgram, body, options) {
    }
};

} // namespace

// `on Start`에서 바로 층을 켤 수 있고, 준비는 층의 셀이 World에 들어온 뒤 끝난다.
TEST(ScriptLayer_StartTurnsLayerOnAndWaits) {
    Logs logs;
    LayerScene test(LightNight);
    REQUIRE(test.ready && test.Spawn());
    StreamingScene& scene = *test.scene;
    scene.control.instant = false;
    scene.control.cells[0].ready = true;
    REQUIRE(scene.Frames(SettleFrames));
    CHECK(test.Int(BeforeId) == StateUnloaded);
    CHECK(test.Int(OtherId) == CodeNone);
    CHECK(test.Int(SeenId) == StateActivated);
    CHECK(test.Int(OutcomeId) == CodePending);
    CHECK(scene.StateOf(1) == StreamingCellState::Loading);

    scene.control.cells[1].ready = true;
    REQUIRE(scene.Frames(SettleFrames));
    CHECK(scene.StateOf(1) == StreamingCellState::Activated);
    CHECK(test.Int(OutcomeId) == CodeNone);
    CHECK(test.bridge.RequestCount() == 0);
    CHECK(test.Faults() == 0 && logs.Warnings() == 0);
}

// World보다 먼저 있던 Actor의 `on Start`도 같다.
TEST(ScriptLayer_StartOfPlacedActor) {
    Logs logs;
    LayerScene test(LightNight, {.cells = 2, .stacked = true, .layered = true}, true);
    REQUIRE(test.ready);
    REQUIRE(test.scene->Frames(SettleFrames));
    CHECK(test.Int(OtherId) == CodeNone);
    CHECK(test.Int(SeenId) == StateActivated);
    CHECK(test.Int(OutcomeId) == CodeNone);
    CHECK(test.scene->StateOf(1) == StreamingCellState::Activated);
    CHECK(test.Faults() == 0 && logs.Warnings() == 0);
}

// WorldService는 World가 시작할 때 `on Start`를 받는다. 스트리밍 Subsystem보다 먼저 시작해도 층을
// 켤 수 있다.
TEST(ScriptLayer_ServiceStartsBeforeStreaming) {
    for (const bool scriptsFirst : {false, true}) {
        Logs logs;
        ScriptStreamingScene test(
            ServiceProgram, LightNight,
            {.cells = 2, .stacked = true, .layered = true, .extraFirst = scriptsFirst});
        REQUIRE(test.ready);
        auto* const scripts = test.World().GetSubsystem<ScriptWorldSubsystem>();
        REQUIRE(scripts != nullptr && scripts->ServiceCount() == 1);
        test.actor = scripts->Service(0);
        CHECK(test.Int(OtherId) == CodeNone);
        CHECK(test.Int(SeenId) == StateActivated);
        REQUIRE(test.scene->Frames(SettleFrames));
        CHECK(test.Int(OutcomeId) == CodeNone);
        CHECK(test.scene->StateOf(1) == StreamingCellState::Activated);
        CHECK(test.Faults() == 0 && logs.Warnings() == 0);
        test.actor = {};
    }
}

// 끄는 층은 셀이 다 내려가야 준비된 것이다.
TEST(ScriptLayer_ReadyAfterTurningOff) {
    LayerScene test(R"(
        let night: WorldLayerAsset = Asset("/Game/Layers/Night");
        _ = World.SetLayer(night, WorldLayerState.Activated);
        let shown = await World.LayerReady(night);
        Other = CodeOf(shown.Error);
        _ = World.SetLayer(night, WorldLayerState.Unloaded);
        let hidden = await World.LayerReady(night);
        Outcome = CodeOf(hidden.Error);
)");
    REQUIRE(test.ready && test.Spawn());
    uint32 frames = 0;
    while (test.Int(OutcomeId) == CodePending && frames < SettleFrames * 2) {
        REQUIRE(test.scene->Frame());
        ++frames;
        if (test.Int(OutcomeId) != CodePending) {
            CHECK(test.scene->StateOf(1) == StreamingCellState::Unloaded);
        }
    }

    CHECK(test.Int(OtherId) == CodeNone && test.Int(OutcomeId) == CodeNone);
    CHECK(test.scene->StateOf(0) == StreamingCellState::Activated);
    CHECK(test.Faults() == 0);
}

// 권한이 없는 World는 층을 바꾸지 못하지만 상태를 읽고 기다릴 수는 있다.
TEST(ScriptLayer_ClientReadsOnly) {
    LayerScene test(LightNight);
    REQUIRE(test.ready && test.Spawn());
    test.World().SetHasAuthority(false);
    REQUIRE(test.scene->Frames(SettleFrames));
    CHECK(test.Int(OtherId) == CodeNotAuthority);
    CHECK(test.Int(SeenId) == StateUnloaded);
    CHECK(test.Int(OutcomeId) == CodeNone);
    CHECK(test.scene->StateOf(1) == StreamingCellState::Unloaded);
}

// 맵에 없는 층과 스트리밍하지 않는 맵이다.
TEST(ScriptLayer_ReportsMissingLayer) {
    {
        LayerScene test(R"(
        let absent: WorldLayerAsset = Asset("/Game/Layers/Other");
        let changed = World.SetLayer(absent, WorldLayerState.Activated);
        Other = CodeOf(changed.Error);
        Seen = NumberOf(World.LayerState(absent));
        let ready = await World.LayerReady(absent);
        Outcome = CodeOf(ready.Error);
)");
        REQUIRE(test.ready && test.Spawn());
        REQUIRE(test.scene->Frames(SettleFrames));
        CHECK(test.Int(OtherId) == CodeNotFound);
        CHECK(test.Int(SeenId) == StateUnloaded);
        CHECK(test.Int(OutcomeId) == CodeNotFound);
        CHECK(test.Faults() == 0);
    }
    {
        LayerScene test(LightNight, {.cells = 1, .streaming = false});
        REQUIRE(test.ready && test.Spawn());
        REQUIRE(test.scene->Frames(SettleFrames));
        CHECK(test.Int(OtherId) == CodeUnsupported);
        CHECK(test.Int(OutcomeId) == CodeUnsupported);
        CHECK(test.Faults() == 0);
    }
}

// 층의 셀을 읽지 못하면 기다림이 `LoadFailed`로 끝난다.
TEST(ScriptLayer_FailedCellEndsWait) {
    Logs logs;
    LayerScene test(LightNight);
    REQUIRE(test.ready && test.Spawn());
    test.scene->control.cells[1].error = ErrorCode::CorruptData;
    REQUIRE(test.scene->Frames(SettleFrames));
    CHECK(test.Int(OutcomeId) == CodeLoadFailed);
    CHECK(logs.Contains("streaming cell(s) could not be loaded"));
    CHECK(test.Faults() == 0);
}

// 미리 읽기는 셀을 읽어만 두고, handle을 놓으면 내린다.
TEST(ScriptPrefetch_LoadsUntilReleased) {
    Logs logs;
    PrefetchScene test(R"(
        Ahead = World.Prefetch(vec3(10000.0, 0.0, 0.0), 500.0);
        if (let request = Ahead?.Ready()) {
            let read = await request;
            Outcome = CodeOf(read.Error);
        }
)");
    REQUIRE(test.ready && test.Spawn());
    StreamingScene& scene = *test.scene;
    scene.control.instant = false;
    scene.control.cells[0].ready = true;
    REQUIRE(scene.Frames(SettleFrames));
    CHECK(scene.StateOf(1) == StreamingCellState::Loading);
    CHECK(test.Int(OutcomeId) == CodePending);
    CHECK(test.bridge.HoldCount() == 1);

    scene.control.cells[1].ready = true;
    REQUIRE(scene.Frames(SettleFrames));
    // World에는 들이지 않는다.
    CHECK(scene.StateOf(1) == StreamingCellState::Loaded);
    CHECK(test.Int(OutcomeId) == CodeNone);
    CHECK(test.bridge.HoldCount() == 1);

    REQUIRE(test.World().DestroyActor(test.actor));
    REQUIRE(scene.Frames(SettleFrames));
    CHECK(test.bridge.HoldCount() == 0);
    CHECK(scene.StateOf(1) == StreamingCellState::Unloaded);
    CHECK(test.Faults() == 0 && logs.Warnings() == 0);
}

// 잘못된 반지름은 읽지 않고 기다림이 알린다. 스트리밍하지 않는 맵에서는 늘 준비돼 있다.
TEST(ScriptPrefetch_InvalidAndNonStreaming) {
    constexpr StringView Body = R"(
        let bad = World.Prefetch(vec3(0.0, 0.0, 0.0), -1.0);
        let refused = await bad.Ready();
        Other = CodeOf(refused.Error);
        let near = World.Prefetch(vec3(0.0, 0.0, 0.0), 500.0);
        let read = await near.Ready();
        Outcome = CodeOf(read.Error);
)";
    Logs logs;
    PrefetchScene test(Body, {.cells = 1, .streaming = false});
    REQUIRE(test.ready && test.Spawn());
    REQUIRE(test.scene->Frames(SettleFrames));
    CHECK(test.Int(OtherId) == CodeInvalidArgument);
    CHECK(test.Int(OutcomeId) == CodeNone);
    CHECK(logs.Contains("radius is not a distance"));
    CHECK(test.bridge.HoldCount() == 0);
    CHECK(test.Faults() == 0);
}

// 기다리는 동안 World가 끝나도 남는 것이 없다(소멸자가 본다).
TEST(ScriptPrefetch_WorldEndsWhileWaiting) {
    PrefetchScene test(R"(
        Ahead = World.Prefetch(vec3(10000.0, 0.0, 0.0), 500.0);
        if (let request = Ahead?.Ready()) {
            let read = await request;
            Outcome = CodeOf(read.Error);
        }
)");
    REQUIRE(test.ready && test.Spawn());
    test.scene->control.instant = false;
    REQUIRE(test.scene->Frames(3));
    CHECK(test.bridge.HoldCount() == 1 && test.bridge.RequestCount() == 1);
}

} // namespace script_layer_tests_file

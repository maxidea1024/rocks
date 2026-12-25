#include "SlotClipRig.h"

#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <World/Actor.generated.h>

// 컴포지션 이벤트를 실제 스크립트 세션에서 받는 시험이다(Docs/Design/AnimationComposition 6.11,
// 11.2절). Sparks 처리기는 이벤트를 내는 순간이 아니라 다음 스크립트 단계에 돈다.
namespace rocks::test {
namespace skeletal_mesh_composition_session_tests_file {

using namespace composition_component_fixture;
using namespace script_runtime;
using namespace script_world;

constexpr usize SchemaBytes = 8192;
// 이진수로 딱 떨어지는 프레임 길이다.
constexpr double Step = 0.0625;
constexpr float StepSeconds = 0.0625f;
constexpr float PositionTolerance = 1.0e-4f;
// 섹션 A의 즉시 이벤트 시간이다. 다섯 번째 프레임이 지난다.
constexpr float WindowTime = 0.3f;
constexpr int WindowFrames = 5;
// 섹션 A와 B의 길이다.
constexpr int SectionFrames = 16;
// 이벤트를 낸 뒤 처리기가 돌 때까지의 최대 프레임 수다.
constexpr int DeliveryFrames = 1;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "AnimationCompositionHandle", "id": @{AnimationCompositionHandle}, "kind": "struct", "fields": [
  { "name": "Id", "id": @{AnimationCompositionHandle.id}, "type": "uint64", "access": "read" } ] },
{ "name": "AnimationCompositionChangeKind", "id": @{AnimationCompositionChangeKind}, "kind": "enum", "cases": ["Started", "BlendingOut", "BlendedIn", "SectionChanged", "Ended", "NotStarted"] },
{ "name": "AnimationCompositionChange", "id": @{AnimationCompositionChange}, "kind": "struct", "fields": [
  { "name": "Kind", "id": @{AnimationCompositionChange.kind}, "type": "AnimationCompositionChangeKind", "access": "read" },
  { "name": "Handle", "id": @{AnimationCompositionChange.handle}, "type": "AnimationCompositionHandle", "access": "read" } ] },
{ "name": "SkeletalMeshClipEvent", "id": @{SkeletalMeshClipEvent}, "kind": "struct", "fields": [
  { "name": "Immediate", "id": @{SkeletalMeshClipEvent.immediate}, "type": "bool", "access": "read" },
  { "name": "Composition", "id": @{SkeletalMeshClipEvent.composition}, "type": "AnimationCompositionHandle", "access": "read" } ] },
{ "name": "SkeletalMeshComponent", "id": @{SkeletalMeshComponent}, "kind": "object", "functions": [
  { "name": "JumpToAnimationCompositionSection", "id": @{SkeletalMeshComponent:ScriptJumpToAnimationCompositionSection}, "parameters": [ { "name": "handle", "type": "AnimationCompositionHandle" }, { "name": "section", "type": "string" } ], "returns": "Result<void>" },
  { "name": "SetNextAnimationCompositionSection", "id": @{SkeletalMeshComponent:ScriptSetNextAnimationCompositionSection}, "parameters": [ { "name": "handle", "type": "AnimationCompositionHandle" }, { "name": "section", "type": "string" }, { "name": "next", "type": "string" } ], "returns": "Result<void>" } ],
  "events": [
  { "name": "ClipEvent", "id": @{SkeletalMeshComponent.scriptClipEvent}, "parameters": [ { "name": "name", "type": "string" }, { "name": "type", "type": "string" }, { "name": "clipEvent", "type": "SkeletalMeshClipEvent" } ] },
  { "name": "AnimationCompositionChanged", "id": @{SkeletalMeshComponent.scriptAnimationCompositionChanged}, "parameters": [ { "name": "change", "type": "AnimationCompositionChange" }, { "name": "section", "type": "string" } ] } ] }
] })";

// 첫 창에서는 A를 되풀이하게 하고, 두 번째 창에서는 바로 B로 옮긴다.
constexpr StringView Program = R"(class Fighter : Actor {
    var Body: SkeletalMeshComponent?;
    var Started: int32 = 0;
    var Ended: int32 = 0;
    var EnteredB: int32 = 0;
    var Windows: int32 = 0;

    on Body.AnimationCompositionChanged(change: AnimationCompositionChange, section: string) {
        if (change.Kind == AnimationCompositionChangeKind.Started) { Started = Started + 1; }
        if (change.Kind == AnimationCompositionChangeKind.Ended) { Ended = Ended + 1; }
        if (section == "B") { EnteredB = EnteredB + 1; }
    }

    on Body.ClipEvent(name: string, _: string, clipEvent: SkeletalMeshClipEvent) {
        if (name == "window" && clipEvent.Immediate) {
            Windows = Windows + 1;
            if (let mesh = Body) {
                if (Windows == 1) {
                    _ = mesh.SetNextAnimationCompositionSection(clipEvent.Composition, "A", "A");
                } else {
                    _ = mesh.JumpToAnimationCompositionSection(clipEvent.Composition, "B");
                }
            }
        }
    }
}
)";

constexpr TypeId FighterType{0, 0x901};
constexpr Guid BodyId{0, 0x911};
constexpr Guid StartedId{0, 0x912};
constexpr Guid EndedId{0, 0x913};
constexpr Guid EnteredBId{0, 0x914};
constexpr Guid WindowsId{0, 0x915};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Fighter", "id": "00000000000000000000000000000901", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Fighter.Body", "id": "00000000000000000000000000000911", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Fighter.Started", "id": "00000000000000000000000000000912", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Fighter.Ended", "id": "00000000000000000000000000000913", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Fighter.EnteredB", "id": "00000000000000000000000000000914", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Fighter.Windows", "id": "00000000000000000000000000000915", "aliases": [], "retired": false }
] })json";

const WorldSubsystemType ScriptSubsystems[] = {ScriptWorldSubsystem::Type()};

// 스크립트 세션이 있는 World의 메시 하나와, 그 이벤트를 받는 Fighter다.
struct SessionRig : ClipRig {
    SessionRig() noexcept
        : schema(fixture.allocator), compiled(fixture.allocator), session(fixture.allocator),
          reason(fixture.allocator) {
        ready = ready && Prepare();
    }

    ~SessionRig() noexcept {
        if (fixture.world) {
            CHECK(fixture.world->Shutdown().IsOk());
            if (session.BoundWorld() == fixture.world.Get()) {
                CHECK(session.EndWorld(*fixture.world).IsOk());
            }

            // 이름 pool과 세션이 World보다 먼저 사라지지 않게 한다.
            fixture.world.Reset();
        }
    }

    bool Prepare() noexcept {
        if (!RegisterScriptWorldTypes(fixture.modules)) {
            return FailWith("register", "types");
        }

        const NamedTypeId named[] = {{"AnimationCompositionChangeKind",
                                      GeneratedType<AnimationCompositionChangeKind>::Id()}};
        if (!ExpandSchema(fixture.types, Span<const NamedTypeId>(named, 1), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        if (!session.AddModule(*module, reason)) {
            return FailWith("module", reason.View());
        }

        fixture.world.Reset();
        WorldDesc desc;
        desc.name = "CompositionSession";
        desc.context = {0x53455353ull, 1};
        desc.timeStep = {Step, 0.25, 8};
        desc.objects.names = &assets.names;
        desc.subsystems = ScriptSubsystems;
        desc.outerSubsystems = {&FindSession, &session};
        auto made = UniquePtr<World>::TryMake(fixture.allocator, fixture.worldAllocator,
                                              fixture.types, desc);
        if (!made || !made.Value()->Initialize() || !made.Value()->BeginPlay()) {
            return FailWith("world", "start");
        }

        fixture.world = Move(made.Value());
        component = fixture.AddMesh();
        return !component.IsNull() && SetMesh(HeroAsset) && ApplyMesh(HeroAsset) &&
               SpawnFighter() && Frames(1);
    }

    bool SpawnFighter() noexcept {
        World& world = *fixture.world;
        auto spawned = world.SpawnActorDeferred(FighterType);
        if (!spawned) {
            return FailWith("spawn", ErrorCodeName(spawned.Error()));
        }

        fighter = spawned.Value();
        FieldValue value(fixture.allocator);
        value.kind = ValueKind::WeakObjectReference;
        value.reference = component;
        const PathStep step{BodyId};
        return PathWrite(world.Objects(), world.Access(), fighter,
                         PropertyPath{Span<const PathStep>(&step, 1)}, value)
                   .IsOk() &&
               world.FinishSpawning(fighter).IsOk();
    }

    bool Frames(int count) noexcept {
        for (int frame = 0; frame < count; ++frame) {
            if (!fixture.world->Tick(Step)) {
                return false;
            }
        }

        return true;
    }

    int64 Count(Guid field) noexcept {
        World& world = *fixture.world;
        FieldValue value(fixture.allocator);
        const PathStep step{field};
        const auto read = PathRead(world.Objects(), world.Access(), fighter,
                                   PropertyPath{Span<const PathStep>(&step, 1)}, value);
        CHECK(read);
        return read ? value.signedInteger : -1;
    }

    bool IsNear(Handle handle, StringView section, float position) noexcept {
        const auto status = Status(handle);
        return status && status->section == N(section) &&
               Near(status->position, position, PositionTolerance);
    }

    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    ScriptSession session;
    StringBuilder<256> reason;
    ObjectHandle fighter{};
};

TEST(SkeletalMeshCompositionSession_HandlersRunNextStage) {
    SessionRig rig;
    REQUIRE(rig.ready);
    const MutableComposition data = rig.Make();
    REQUIRE(data && rig.AddEvent(data, "window", WindowTime, 0.0f, true) &&
            rig.Apply(Attack, data));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    // 스크립트 단계 밖에서 낸 이벤트라 아직 처리기가 돌지 않았다.
    CHECK(rig.Count(StartedId) == 0);
    REQUIRE(rig.Frames(WindowFrames + DeliveryFrames));
    CHECK(rig.Count(StartedId) == 1);
    CHECK(rig.Count(WindowsId) == 1);
    CHECK(rig.IsNear(handle, "A", StepSeconds * (WindowFrames + DeliveryFrames)));

    // 처리기가 A 다음을 A로 정했다. 섹션의 끝에서 정확히 이어진다.
    REQUIRE(rig.Frames(SectionFrames - DeliveryFrames - 1));
    CHECK(rig.IsNear(handle, "A", StepSeconds * (WindowFrames - 1)));
    CHECK(rig.Count(EnteredBId) == 0);

    // 두 번째 창에서는 바로 옮긴다. C++ 처리기라면 이 프레임의 남은 시간이 B에서 흐른다.
    REQUIRE(rig.Frames(1));
    const float synchronous = 1.0f + (StepSeconds * WindowFrames - WindowTime);
    CHECK(!rig.IsNear(handle, "B", synchronous));
    REQUIRE(rig.Frames(DeliveryFrames));
    CHECK(rig.Count(WindowsId) == 2);
    const auto status = rig.Status(handle);
    REQUIRE(status);
    CHECK(status->section == rig.N("B"));
    CHECK(status->position <= 1.0f + StepSeconds * DeliveryFrames + PositionTolerance);
    REQUIRE(rig.Frames(DeliveryFrames));
    CHECK(rig.Count(EnteredBId) == 1);
}

TEST(SkeletalMeshCompositionSession_EndedAfterDestroy) {
    SessionRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.Apply(Attack, rig.Make()) && !rig.Play(Attack).IsNull() && rig.Frames(2));
    CHECK(rig.Count(StartedId) == 1);
    CHECK(rig.Count(EndedId) == 0);
    REQUIRE(rig.fixture.world->DestroyComponent(rig.component));
    REQUIRE(rig.Frames(2));
    CHECK(rig.Count(EndedId) == 1);
}

} // namespace skeletal_mesh_composition_session_tests_file
} // namespace rocks::test

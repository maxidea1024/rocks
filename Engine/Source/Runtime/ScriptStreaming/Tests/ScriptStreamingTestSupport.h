#pragma once

#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssets/WorldLayerAsset.generated.h>
#include <Object/PropertyPath.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <ScriptAssets/ScriptAssetBridge.h>
#include <ScriptAssets/ScriptAssetLookup.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptStreaming/ScriptStreamingBridge.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/Streaming/WorldLayerState.generated.h>
#include <World/World.h>
#include <WorldStreaming/Tests/StreamingWorldTestSupport.h>

// `ScriptStreamingBridge` 시험의 장면이다(Docs/Design/ScriptRuntime/52-EI4e.ko.md): 실제 컴파일러로
// 만든 프로그램을 셀을 스트리밍하는 게임 World에서 돌린다. 셀 준비가 끝나는 때는 시험이 정한다.
namespace rocks::test::script_streaming {

using namespace rocks::streaming_world_test;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;

// 셀이 들어온 뒤 결과가 나오기까지 넉넉한 프레임 수다.
inline constexpr uint32 SettleFrames = 6;

inline constexpr StringView StreamingSchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Teleport", "id": "000000005353545200000054454c4501", "parameters": [ { "name": "location", "type": "vec3" }, { "name": "rotation", "type": "Rotator" } ], "returns": "LoadRequest<void>", "effects": [ "acquire" ] } ] },
{ "name": "WorldService", "id": @{WorldService}, "kind": "object", "scriptExtensible": true },
{ "name": "World", "id": @{World}, "kind": "object", "functions": [
  { "name": "SetLayer", "id": "000000005353545200000053544c5901", "parameters": [ { "name": "layer", "type": "WorldLayerAsset" }, { "name": "state", "type": "WorldLayerState" } ], "returns": "Result<void>" },
  { "name": "LayerState", "id": "00000000535354520000004c53544101", "pure": true, "parameters": [ { "name": "layer", "type": "WorldLayerAsset" } ], "returns": "WorldLayerState" },
  { "name": "LayerReady", "id": "00000000535354520000004c52445901", "effects": [ "acquire", "readiness" ], "parameters": [ { "name": "layer", "type": "WorldLayerAsset" } ], "returns": "LoadRequest<void>" },
  { "name": "Prefetch", "id": "00000000535354520000005046434801", "effects": [ "acquire" ], "parameters": [ { "name": "location", "type": "vec3" }, { "name": "radius", "type": "float" } ], "returns": "StreamingHold" } ] },
{ "name": "StreamingHold", "id": "0000000053535452000000484f4c4401", "kind": "object", "held": true, "functions": [
  { "name": "Ready", "id": "00000000535354520000004852445901", "effects": [ "acquire", "readiness" ], "returns": "LoadRequest<void>" } ] },
{ "name": "WorldLayerAsset", "id": @{WorldLayerAsset}, "kind": "asset" },
{ "name": "WorldLayerState", "id": @{WorldLayerState}, "kind": "enum", "cases": [ "Unloaded", "Loaded", "Activated" ] },
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] }
] })";

// CodeOf가 주는 결과 번호다.
inline constexpr int64 CodePending = -1;
inline constexpr int64 CodeNone = 0;
inline constexpr int64 CodeInvalidArgument = 1;
inline constexpr int64 CodeLoadFailed = 2;
inline constexpr int64 CodeNotAuthority = 3;
inline constexpr int64 CodeFailed = 4;
inline constexpr int64 CodeNotFound = 5;
inline constexpr int64 CodeUnsupported = 6;

// 시험 class의 `Target: Actor?` 필드 ID다.
inline constexpr Guid ScriptTargetFieldId{0, 0xD11};

inline constexpr NamedTypeId EnumIds[] = {
    {"WorldLayerState", GeneratedType<WorldLayerState>::Id()}};

// 프로그램 한 벌이다. 시험이 준 본문이 entry와 tail 사이에 들어간다.
struct StreamingProgram {
    StringView head;
    // 본문을 담는 hook이나 handler의 머리다.
    StringView entry;
    StringView tail;
    StringView manifest;
    // 만들 Actor class다.
    TypeId type{};
    StringView package = Compiled::DefaultPackage;
    // head 앞에 붙는 공용 함수다.
    StringView functions{};
};

// 층 에셋 둘을 아는 저작 색인이다. `Other`는 맵에 없는 층이다.
struct LayerLookup final : public ScriptAssetLookup {
    static constexpr AssetId OtherLayer{Guid{0x57534c41ull, 98}};

    Result<AssetId> FindByPath(StringView path) const noexcept override {
        return path == "/Game/Layers/Night"   ? Result<AssetId>::Success(LayerAsset)
               : path == "/Game/Layers/Other" ? Result<AssetId>::Success(OtherLayer)
                                              : Result<AssetId>::Failure(ErrorCode::NotFound);
    }

    Result<TypeId> AssetType(AssetId asset) const noexcept override {
        return asset == LayerAsset || asset == OtherLayer
                   ? Result<TypeId>::Success(GeneratedType<WorldLayerAsset>::Id())
                   : Result<TypeId>::Failure(ErrorCode::NotFound);
    }
};

inline const WorldSubsystemType ScriptSubsystem = ScriptWorldSubsystem::Type();

// 스트리밍 World와 그 World에 묶인 script session 한 벌이다.
struct ScriptStreamingScene {
    static constexpr usize MaxSceneSubsystems = 8;

    ScriptStreamingScene(const StreamingProgram& source, StringView body, SceneOptions options,
                         bool spawnFirst = false, bool withPhysics = false) noexcept
        : schema(allocator), compiled(allocator), assets(nullptr, &layers), bridge(assets),
          session(allocator), reason(allocator), program(allocator), type(source.type),
          manifest(source.manifest), package(source.package), physics(withPhysics) {
        program.Append(source.functions)
            .Append(source.head)
            .Append(source.entry)
            .Append(body)
            .Append(source.tail);
        options.extraSubsystem = &ScriptSubsystem;
        options.prepareWorld = &Prepare;
        options.prepareUser = this;
        auto made = UniquePtr<StreamingScene>::TryMake(allocator, options);
        if (made) {
            scene = Move(made.Value());
            ready = scene->ready && (!spawnFirst || Spawn()) && scene->world->BeginPlay().IsOk();
        }
    }

    ~ScriptStreamingScene() {
        if (scene && scene->world) {
            CHECK(scene->world->Shutdown().IsOk());
            if (session.BoundWorld() == scene->world.Get()) {
                CHECK(session.EndWorld(*scene->world).IsOk());
            }

            CHECK(bridge.SourceCount() == 0);
            scene->world.Reset();
        }

        CHECK(session.Close().IsOk());
        CHECK(bridge.RequestCount() == 0);
        scene.Reset();
    }

    static bool Prepare(StreamingScene& target, WorldDesc& desc, void* user) noexcept {
        ScriptStreamingScene& self = *static_cast<ScriptStreamingScene*>(user);
        if (!RegisterScriptWorldTypes(target.modules) ||
            !RegisterLevelAssetsTypes(target.modules) ||
            !ExpandSchema(target.types, Span<const NamedTypeId>(EnumIds, 1), StreamingSchemaText,
                          self.schema)) {
            return FailWith("schema", self.schema.View());
        }

        const sparks::BytecodeModule* const module = self.compiled.Build(
            self.schema.View(), self.program.View(), "Main.spark", self.manifest, self.package);
        if (module == nullptr) {
            return FailWith("compile", self.compiled.FirstDiagnostic());
        }

        if (self.physics) {
            const usize count = desc.subsystems.Size();
            if (count >= MaxSceneSubsystems) {
                return FailWith("physics", "too many subsystems");
            }

            for (usize at = 0; at < count; ++at) {
                self.subsystems[at] = desc.subsystems[at];
            }

            self.subsystems[count] = PhysicsWorldSubsystem::Type();
            desc.subsystems = Span<const WorldSubsystemType>(self.subsystems, count + 1);
        }

        desc.outerSubsystems = {&FindSession, &self.session};
        return self.session.AddExtension(self.assets.Extension()) &&
                       self.session.AddExtension(self.bridge.Extension()) &&
                       self.session.AddModule(*module, self.reason)
                   ? true
                   : FailWith("module", self.reason.View());
    }

    // 뿌리가 있는 스크립트 Actor를 만든다. 다음 프레임부터 돈다. target은 `Target` 필드 값이다.
    bool Spawn(ObjectHandle target = {},
               ComponentMobility mobility = ComponentMobility::Movable) noexcept {
        actor = SpawnRooted(type, mobility);
        if (actor.IsNull()) {
            return FailWith("spawn", "the script actor");
        }

        if (target.IsNull()) {
            return true;
        }

        FieldValue value(allocator);
        value.kind = ValueKind::WeakObjectReference;
        value.reference = target;
        const PathStep step{ScriptTargetFieldId};
        return PathWrite(World().Objects(), World().Access(), actor,
                         PropertyPath{Span<const PathStep>(&step, 1)}, value)
            .IsOk();
    }

    ObjectHandle SpawnRooted(TypeId type, ComponentMobility mobility) noexcept {
        auto actor = World().SpawnActor(type);
        if (!actor) {
            return {};
        }

        auto root = World().AddComponent<SceneComponent>(actor.Value());
        if (!root ||
            !World().With<SceneComponent>(
                root.Value(),
                [&](SceneComponent& scene) noexcept { scene.SetMobility(mobility); }) ||
            !World().With<Actor>(actor.Value(), [&](Actor& value) noexcept {
                return value.SetRootComponent(root.Value());
            })) {
            return {};
        }

        return actor.Value();
    }

    Vec3d LocationOf(ObjectHandle actor) noexcept {
        auto location = World().With<Actor>(
            actor, [](const Actor& value) noexcept { return value.ActorLocation(); });
        return location ? location.Value() : Vec3d(-1.0, -1.0, -1.0);
    }

    bool Read(Guid field, FieldValue& value) noexcept {
        const PathStep step{field};
        auto read = PathRead(World().Objects(), World().Access(), actor,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? true : FailWith("read", ErrorCodeName(read.Error()));
    }

    int64 Int(Guid field) noexcept {
        FieldValue value(allocator);
        return Read(field, value) ? value.signedInteger : -999;
    }

    double Number(Guid field) noexcept {
        FieldValue value(allocator);
        return Read(field, value) ? value.float64 : -999.0;
    }

    rocks::World& World() noexcept {
        return *scene->world;
    }

    usize Faults() noexcept {
        return session.Runtime()->Session().Faults().Size();
    }

    SystemAllocator allocator;
    StringBuilder<2048> schema;
    Compiled compiled;
    LayerLookup layers;
    // bridge는 session보다 오래 산다.
    ScriptAssetBridge assets;
    ScriptStreamingBridge bridge;
    ScriptSession session;
    StringBuilder<256> reason;
    StringBuilder<2048> program;
    UniquePtr<StreamingScene> scene;
    TypeId type;
    StringView manifest;
    StringView package;
    ObjectHandle actor;
    // 참이면 World에 물리 장면이 있다.
    bool physics = false;
    WorldSubsystemType subsystems[MaxSceneSubsystems];
    bool ready = false;
};

} // namespace rocks::test::script_streaming

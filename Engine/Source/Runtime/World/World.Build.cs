using Rocks.Build;
using Rocks.Build.Rules;

// World, Actor, Component, SceneComponent, TickScheduler and WorldSubsystem. Does not reference Engine, Graphics or window
// modules (higher modules handle engine execution and render wiring). Level, Actor, Component and SceneComponent are WorldOnly
// reflection classes (Docs/Design/ReflectionFoundations.ko.md section 9.1); generated headers are <World/<Type>.generated.h>,
// module registration is rocks::generated::World::RegisterModuleTypes, declared in <World/World.module.generated.h> and defined in
// the module generated source that the build compiles into this module (called by RegisterWorldTypes), and the identity spec is
// World.rocksids.json.
public sealed class World : EngineModuleRules
{
    protected override string ModuleName => "World";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // CoreTypeBindings: SceneComponent's Transform field imports that module's Binds mirror.
    // Config: a World owns a CVar scope in the host config context (Docs/Design/CVarSystem/README.ko.md section 14.2).
    // StaticLightingTypes: the bake settings type of WorldSettings lightBakeSettings (Docs/Design/Ignis section 14.8.1, IGD31).
    // WorldAudioTypes: the audio defaults of WorldSettings (Docs/Design/AudioSystem section 3.63.11, AU11e).
    protected override string[] PublicDependencies => ["ObjectRuntime", "CoreTypeBindings", "Config", "Collision", "StaticLightingTypes", "WorldAudioTypes"];

    // ContentHashing: DeriveGuid for level instance entity ids (Docs/Design/WorldEditing.ko.md section 2.3).
    // ObjectSerialization: level save checks walk references with the graph encoder's external reference hook
    // (Docs/Design/LevelPackage/06-World.ko.md section 6.4); the bytes are discarded.
    // ModuleLoader: the module object offers the World subsystem catalog as a host service (Docs/Design/EngineRuntime chapter 40
    // ERD135).
    // ReflectionText: cheat command arguments are read with the reflection text scalar and assignment readers
    // (Docs/Design/CVarSystem/24-CheatSetDesign.ko.md section 24.4).
    // TraceCapture: names the tick phases in CPU traces (Docs/Design/TraceSystem section 6.1).
    protected override string[] PrivateDependencies => ["ContentHashing", "ObjectSerialization", "ModuleLoader", "ReflectionText", "TraceCapture"];
}

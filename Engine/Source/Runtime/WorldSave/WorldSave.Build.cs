using Rocks.Build;
using Rocks.Build.Rules;

// Saved world state (Docs/Design/SaveGame.ko.md section 7): keeps the changed SaveGame fields, the root transform and the destruction of
// the actors that a level provides, so that a level that leaves the world and comes back looks the same (UE LevelStreamingPersistence).
// World only knows the narrow WorldSaveSource interface; LevelAssets and Prefab call it through World and do not depend on this module.
public sealed class WorldSave : EngineModuleRules
{
    protected override string ModuleName => "WorldSave";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core", "World"];

    // ObjectSerialization: one object's record and the partial record that writes it back. ModuleLoader: the module offers its World
    // subsystem in the World subsystem catalog.
    protected override string[] PrivateDependencies => ["ModuleLoader", "ObjectSerialization"];
}

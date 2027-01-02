using Rocks.Build;
using Rocks.Build.Rules;

// Sparks game program owner (Docs/Design/ScriptRuntime/34-EI6e.ko.md section 32.92): ScriptProgram reads the program list that
// `sparks build --program` writes and its module files (hash check against mixed reads, load groups of cyclic modules). EI6e3 adds the
// ScriptGameSubsystem engine subsystem that owns the script session. Engine layer module.
public sealed class ScriptGame : EngineModuleRules
{
    protected override string ModuleName => "ScriptGame";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // SparksVm: the bytecode modules the program owns and hands out. Engine and ScriptWorld: ScriptGameSubsystem is an engine subsystem
    // that owns the script session (section 32.92 e-D1).
    protected override string[] PublicDependencies => ["Core", "SparksVm", "Engine", "ScriptWorld"];

    // ContentHashing: the BLAKE3 file hash of each module file (the list's fileHash). Config: the script.program_file boot variable
    // (e-D5). ModuleLoader: the host service table that carries the plugin bridge catalog (Docs/Design/ScriptRuntime/59-PluginBridges.ko.md). AssetRuntime: the cooked manifest row and file check of the cooked program (Docs/Design/SparksRelease.ko.md section 5). ScriptRuntime: the revision comparison that shares unchanged modules between program generations (EI6e3b review M1). The bridges and their engine subsystems (EngineAssets, EngineAudio, SaveGame, WorldSave): the session extensions (e-D6).
    protected override string[] PrivateDependencies =>
        ["AssetRuntime", "ContentHashing", "Config", "ModuleLoader", "ScriptRuntime", "ScriptAssets", "ScriptInput", "ScriptAudio", "ScriptPrefab", "ScriptRendering", "ScriptSave", "ScriptStreaming", "ScriptTerrain", "EngineAssets", "EngineAudio", "SaveGame", "WorldSave"];
}

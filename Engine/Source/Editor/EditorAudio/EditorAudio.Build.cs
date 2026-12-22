using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Audio asset kinds and sound preview (Docs/Design/AudioSystem section 3.60.5): registers the sound asset kinds and plays the selected sound
// from the open editor packages through an engine of its own. Loaded at run time by the RocksStrata host (StrataFeatureModules,
// DynamicModules) after the other editor feature modules.
public sealed class EditorAudio : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorAudio";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4): the startup
    // registers with the shell extensions and fails without the shell.
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    protected override string[] PublicDependencies => ["Core"];

    // ModuleLoader: the module entry and the preview engine. EditorShellApi: finding the shell. EditorFramework, EditorBackend: the shell
    // extensions, asset kinds, notifications and the shell asset session. AssetDatabase, AssetRuntime, AssetCooker: the open editor packages,
    // their bulk data and the patch dependency opener. AudioAssets, SoundGraph, SoundGraphTools, NodeGraph: the sound assets and the graph
    // compiler. Engine, EngineAudio, Audio: the preview engine. Config, Tags: the shell context the preview engine borrows.
    protected override string[] PrivateDependencies =>
    [
        "ObjectRuntime", "ModuleLoader", "EditorShellApi", "EditorFramework", "EditorBackend", "AssetDatabase", "AssetRuntime",
        "AssetCooker", "AudioAssets", "SoundGraph", "SoundGraphTools", "NodeGraph", "Engine", "EngineAudio", "Audio", "Config", "Tags",
        "ToolElements", "UiFramework", "UiCore", "Localization"
    ];
}

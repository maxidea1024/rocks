using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Audio asset kinds, sound preview, the sound graph editor and the Audio Inspector (Docs/Design/AudioSystem sections 3.60.5, 3.60a and 3.61.5): registers the sound asset
// kinds, plays the selected sound from the open editor packages through an engine of its own, and edits sound graphs and patches. Loaded at
// run time by the RocksStrata host (StrataFeatureModules, DynamicModules) after the other editor feature modules.
public sealed class EditorAudio : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorAudio";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4): the startup
    // registers with the shell extensions and fails without the shell.
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    // ObjectRuntime, MetaSchema: the generated reflection of the editor user settings (EditorAudio/SoundGraphEditorUserSettings.h, EditorAudio/AudioInspectorUserSettings.h).
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "MetaSchema"];

    // ModuleLoader: the module entry and the preview engine. EditorShellApi: finding the shell. EditorFramework, EditorBackend: the shell
    // extensions, asset kinds, notifications and the shell asset session. AssetDatabase, AssetRuntime, AssetCooker: the open editor packages,
    // their bulk data and the patch dependency opener. AudioAssets, SoundGraph, SoundGraphTools, NodeGraph: the sound assets and the graph
    // compiler. CurveAssets: the external curve of a patch input. Engine, EngineAudio, Audio: the preview engine. Config, Tags: the shell context the preview engine borrows and the editor user settings.
    // GraphView, NodeGraphTools: the graph canvas, its session model and clipboard text. Inspector: the asset field of clip and bank pins. ToolElements: the dock area of the editor window, the generator output chart and the patch curve view. PlatformWindow: the clipboard of the
    // member name boxes. World, PlatformBase: the actor names and the clock of the Audio Inspector.
    protected override string[] PrivateDependencies =>
    [
        "ModuleLoader", "EditorShellApi", "EditorFramework", "EditorBackend", "AssetDatabase", "AssetRuntime",
        "AssetCooker", "AudioAssets", "CurveAssets", "SoundGraph", "SoundGraphTools", "NodeGraph", "NodeGraphTools", "GraphView", "Inspector", "Engine", "EngineAudio", "Audio", "Config", "Tags",
        "ToolElements", "PlatformWindow", "UiFramework", "UiCore", "Localization", "World", "PlatformBase"
    ];
}

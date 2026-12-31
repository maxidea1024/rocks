using Rocks.Build;
using Rocks.Build.Rules;

// Foliage editor (Docs/Design/Foliage chapter 11): the editor side of the Foliage plugin. The undo steps of foliage edits, the change sink
// that records strokes into the editor transaction, the selection of plants per edited World, and the foliage mode of the level editor.
// Foliage.rocksplugin loads it in the phase PostEngineInit, after the shell module: the startup registers with the shell and the level
// editor and fails without them.
public sealed class FoliageEditor : PluginModuleRules
{
    protected override string ModuleName => "FoliageEditor";

    protected override UnityMode Unity => UnityMode.On;

    // MetaSchema: the reflected user settings.
    protected override string[] PublicDependencies => ["Core", "MetaSchema", "ObjectRuntime"];

    // Foliage, FoliageTools: the cells, the strokes and the edits. EditorBackend: the transaction history, the structural steps, the recorded
    // spawn and destroy entry points, and the world services. EditorShellApi: finding the shell. ModuleLoader: the module entry. World: the
    // edited World. AssetDatabase: the edited packages that hold the painting rules of the foliage types. AssetRuntime and EngineAssets: the
    // cooked meshes of the types, whose sizes the brush uses. Config: the user settings. EditorViewport, EditorFramework and RenderData: the
    // mode, its viewport input and the brush it draws. LevelEditor: the edit modes the foliage mode registers with. UiCore, UiFramework,
    // Localization and Input: the commands, their default keys and the notices. ToolElements and PlatformWindow: the question asked before an
    // actor is filled with many plants, and its clipboard. Mesh: static meshes dropped on
    // the palette. Inspector: the details of the selected types. ScriptRuntime and
    // ScriptWorld: noticing reloaded scripts of actor foliage. PlatformBase: the file system the user settings are saved to. Task:
    // the lane that hears about loaded meshes. Terrain: the notices of changed ground, which plants follow. WorldIntegration: the static mesh actor of the thumbnails.
    protected override string[] PrivateDependencies => ["AssetDatabase", "AssetRuntime", "Config", "EditorBackend", "EditorFramework",
        "EditorShellApi", "EditorViewport", "EngineAssets", "Foliage", "FoliageTools", "Input", "Inspector", "LevelEditor", "Localization", "Mesh", "ModuleLoader",
        "PlatformBase", "PlatformWindow", "RenderData", "ScriptRuntime", "ScriptWorld", "Task", "Terrain", "ToolElements", "UiCore", "UiFramework", "World",
        "WorldIntegration"];
}

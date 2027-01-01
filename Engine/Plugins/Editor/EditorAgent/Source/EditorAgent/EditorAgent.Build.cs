using Rocks.Build;
using Rocks.Build.Rules;

// Lets AI agents see and edit the open level (Docs/Design/EditorAgent/README.ko.md): an MCP server on a local channel, the tools, the change
// log and the chat panel. The RocksStrata host loads it after the shell when the open project enables the plugin (loading phase PostEngineInit).
public sealed class EditorAgent : PluginModuleRules
{
    protected override string ModuleName => "EditorAgent";

    // ObjectRuntime, MetaSchema: the generated reflection of the user settings (EditorAgent/AgentChatUserSettings.h).
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "MetaSchema"];

    // ModuleLoader: the module entry. EditorShellApi, EditorFramework: finding the shell and its services. EditorBackend: the level and asset
    // sessions and the edit commands. AssetDatabase: the asset index. ObjectSerialization, ReflectionText: reading and writing
    // values. World: actors and components. PlatformWindow: waking the shell loop when a message arrives and the clipboard. Projects: whether the open
    // project turns the plugin off, and the engine directory. PlatformBase: the agent program and the chat files. ContentHashing: the folder name of a project. Config: the user settings. Localization,
    // UiCore, UiFramework, ToolElements, TextLayout, Input: the Assistant window. DesktopDialogs:
    // picking files to attach. LevelEditor: the menu name of the Outliner. EditorViewport: drawing the level for an agent. ImageCodec, RasterCodec: the pictures a message holds. SettingsEditor: opening the settings page.
    protected override string[] PrivateDependencies =>
    [
        "ModuleLoader", "EditorShellApi", "EditorFramework", "EditorBackend", "EditorViewport", "AssetDatabase", "ObjectSerialization",
        "ReflectionText", "World", "PlatformWindow", "PlatformBase", "Projects", "ContentHashing", "Config", "Localization", "UiCore", "UiFramework",
        "DesktopDialogs", "LevelEditor", "ImageCodec", "RasterCodec", "SettingsEditor", "ToolElements", "TextLayout", "Input", "ConsoleUi"
    ];
}

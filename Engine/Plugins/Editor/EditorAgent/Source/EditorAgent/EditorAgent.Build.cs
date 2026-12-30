using Rocks.Build;
using Rocks.Build.Rules;

// Lets AI agents see and edit the open level (Docs/Design/EditorAgent/README.ko.md): an MCP server on a local channel, the tools and the change
// log. The RocksStrata host loads it after the shell when the plugin is enabled (StrataPluginModules).
public sealed class EditorAgent : PluginModuleRules
{
    protected override string ModuleName => "EditorAgent";

    protected override string[] PublicDependencies => ["Core"];

    // ModuleLoader: the module entry. EditorShellApi, EditorFramework: finding the shell and its services. EditorBackend: the level and asset
    // sessions and the edit commands. AssetDatabase: the asset index. ObjectRuntime, ObjectSerialization, ReflectionText: reading and writing
    // values. World: actors and components. PlatformWindow: waking the shell loop when a message arrives. Projects: whether the open
    // project turns the plugin off.
    protected override string[] PrivateDependencies =>
    [
        "ModuleLoader", "EditorShellApi", "EditorFramework", "EditorBackend", "AssetDatabase", "ObjectRuntime", "ObjectSerialization",
        "ReflectionText", "World", "PlatformWindow", "Projects"
    ];
}

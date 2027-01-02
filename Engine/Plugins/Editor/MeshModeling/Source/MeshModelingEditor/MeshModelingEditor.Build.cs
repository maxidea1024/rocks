using Rocks.Build;
using Rocks.Build.Rules;

// The screen of the mesh tools (Docs/Design/MeshModeling chapter 4): it adds the Toolbox tab, the accept buttons of the viewport and the preview
// of the edited mesh to the skeletal mesh editor. MeshModeling.rocksplugin loads it in the phase PostEngineInit, after the shell and the mesh
// editor: the startup registers with both and fails without them.
public sealed class MeshModelingEditor : PluginModuleRules
{
    protected override string ModuleName => "MeshModelingEditor";

    protected override UnityMode Unity => UnityMode.On;

    // MetaSchema: the reflected user settings.
    protected override string[] PublicDependencies => ["Core", "MetaSchema", "ObjectRuntime"];

    // EditorMesh: the window the tools are added to. MeshModelingTools and MeshOperations: the tools, the session that runs them and the posed mesh.
    // DynamicMesh, MeshSource, MeshTools and Mesh: the edited copy, the source it comes from and how it goes back. ContentHashing: noticing a source
    // that changed elsewhere. Animation and SkeletonView: the bones of the mesh and the one that is picked. AnimationRuntime, DynamicMeshFramework, World and WorldIntegration: the pose and the components of the preview. EditorBackend: the history of the document. EditorFramework and EditorShellApi: the tool bar and the shell.
    // EditorViewport and RenderData: the preview that draws the copy. Inspector: the settings of the tool. Config and PlatformBase: the user
    // settings and their file. ModuleLoader: the module entry. Task: the workers of the tools. ToolElements, UiCore, UiFramework, Localization and
    // PlatformWindow: the tab, its buttons and the clipboard of its fields.
    protected override string[] PrivateDependencies => ["Animation", "AnimationRuntime", "Config", "ContentHashing", "DynamicMesh", "DynamicMeshFramework", "EditorBackend", "EditorFramework",
        "EditorMesh", "EditorShellApi", "EditorViewport", "Inspector", "Localization", "Mesh", "MeshModelingTools", "MeshOperations", "MeshSource", "MeshTools",
        "ModuleLoader", "PlatformBase", "PlatformWindow", "RenderData", "SkeletonView", "Task", "ToolElements", "UiCore", "UiFramework", "World", "WorldIntegration"];
}

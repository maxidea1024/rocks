using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Mesh editors (Docs/Design/MeshEditor section 6, MX1): registers the StaticMesh and SkeletalMesh asset kinds and the static and skeletal
// mesh asset editors (windows with a dock area of a preview viewport and a Details tab on the shell asset editor host). Loaded at run
// time by the RocksStrata host (StrataFeatureModules, DynamicModules) after EditorMaterial.
public sealed class EditorMesh : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorMesh";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4): the startup
    // registers with the shell extensions and fails without the shell.
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    // MetaSchema, ObjectRuntime: the generated reflection of the user settings (sections 14.6 MX6b and 17.2 MXD40).
    protected override string[] PublicDependencies => ["Core", "MetaSchema", "ObjectRuntime"];

    // ModuleLoader: the module entry. EditorShellApi: finding the shell. EditorFramework: the shell extensions (asset kind, asset editor)
    // and the command sets. ObjectRuntime, Mesh: the mesh types. ToolElements, UiFramework, UiCore: the dock area, the tab labels and
    // the delete warning dialog. Localization: the tab and kind names.
    // EditorViewport, World, WorldIntegration: the mesh preview (section 13.4, Docs/Design/RocksStrata section 48). PlatformBase: the self-test
    // wait limit.
    // Details (section 8 MX2b1): Inspector (instanced layout, custom rows, asset entry box), EditorBackend (document listener, EditFields),
    // MeshTools and MeshSource (section slot rules and the source polygon group slot names), AssetRuntime (the package bulk),
    // AssetDatabase (asset names and the reference text resolver of the copy text), Material (the MaterialBase type), Config (the overlay
    // material CVars). Texture menu of a slot (section 8.7.1 MX2b4): MaterialCook (the used texture collection and the node catalog, with
    // MaterialSchema and NodeGraph for its types), AssetCooker (the dependency opener), Texture (the kind icon type). LOD import (section 10.14 MX2d4): MeshTools (the mesh file readers
    // and the LOD import), AssetDatabase (reading the source files), EditorFramework (the file dialog, progress and notifications).
    // Content import (section 11.4 MX2d5): Animation (the skeleton that gets the new bones).
    // Clothing tab (section 12.5 MX4c): PlatformWindow (the clipboard of the name boxes).
    // Cloth paint and skeleton view settings (sections 14.6 MX6b and 17.2 MXD40): SettingsEditor (edits the user settings through the settings screen session).
    // Cloth paint drawing (section 14.7 MX6c): RenderData (the simple elements and the view of the preview viewport).
    // Clothing creation panel (section 13.6 MX5c): PhysicsAssets (the type of the physics asset box).
    // Add Clothing (section 15.4 MX7c): EditorBackend (the asset session that opens the source mesh), EditorFramework (the asset picker).
    // Collision menu (section 16.4 MX8c): Task (the convex decomposition worker), Collision (the body defaults copied from another mesh),
    // PlatformBase (showing the source file), PhysicsAssets (the simple collision shapes).
    // Static mesh viewport drawing (section 16.6 MX8e): EngineAssets (the loaded mesh of the preview component), GraphicsTypes (the
    // vertex formats of the render streams).
    // Find/Replace (section 17.12 MX9h2): AnimationTools (name matching and the name tags of curves, notifies and sync markers).
    // Find/Replace changes (section 17.12 MX9h3): EditorMaterial (renaming and removing material parameters through the graph session of the
    // material editor).
    // LOD Group row (Docs/Design/MeshAnimationAssets section 5.8.4 MA10b): TargetProfiles (the LOD group table of the host profile).
    // Skeleton drawing (Docs/Design/AnimationGraph section 23.8): SkeletonView (the bone and socket lines, the names and the view settings).
    // The later stages add their own dependencies (section 6.2 item 2).
    protected override string[] PrivateDependencies =>
    [
        "ModuleLoader", "EditorShellApi", "EditorFramework", "Mesh", "ToolElements", "UiFramework", "UiCore",
        "Localization", "Inspector", "EditorBackend", "MeshTools", "MeshSource", "AssetRuntime", "AssetDatabase",
        "Material", "Config", "ReflectionText", "AssetCooker", "MaterialCook", "MaterialSchema", "NodeGraph", "Texture",
        "EditorViewport", "EditorMaterial", "World", "WorldIntegration", "PlatformBase", "PlatformWindow", "Animation",
        "AnimationTools", "SettingsEditor", "RenderData", "PhysicsAssets", "Collision", "Task", "EngineAssets", "GraphicsTypes",
        "TargetProfiles", "SkeletonView"
    ];
}

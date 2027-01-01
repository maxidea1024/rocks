using Rocks.Build;
using Rocks.Build.Rules;

// Editor backend (Docs/Design/RocksStrata sections 4, 15 and 17): the headless editing core of Rocks Strata - transactions (undo/redo over the
// object edit entry points), recorded world structure changes, and later selection, typed commands and edit documents. It has no UI and no
// device, so EditorTests runs it without a window.
// Editor module: built only into Editor targets and CompileWithEditor programs.
public sealed class EditorBackend : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorBackend";

    // World: structural edit entry points record actor spawn and delete (Docs/Design/RocksStrata section 17.9). ObjectSerialization takes the
    // in-memory snapshots that bring deleted actors back (section 17.5).
    // AssetDatabase: asset editing opens documents over the editor package set, tracks package dirty state and saves (section 19.4).
    // LevelAssetsEditor: the World document saves its level packages and returns the level save result (section 19.5).
    // Engine, Gameplay: the Tryout session owns an Engine and a GameInstanceClient (Docs/Design/RocksStrata section 35.4).
    // NodeGraph: graph edit sessions run a GraphMutator over an asset object's graph fields and record its patches (Docs/Design/NodeGraph section 8.7).
    // LevelMeshBatching, WorldIntegration: rebuilding a placed mesh batch reads the source level and makes instanced components
    // (Docs/Design/Prefab section 16.43.9).
    // StaticLightingTypes: the lighting build user settings name the bake quality (Docs/Design/Ignis section 14.16.7, IG7f).
    protected override string[] PublicDependencies => ["ObjectRuntime", "World", "AssetDatabase", "LevelAssetsEditor", "Engine", "Gameplay", "NodeGraph", "StaticLightingTypes", "LevelMeshBatching", "WorldIntegration"];

    // LevelAssets: asset documents refuse level packages, which only the World document edits (section 19.4).
    // HostConfig: the asset session finds the engine folder when the host gives none (section 22.3).
    // EngineAssets: a Tryout session warns only when its engine does not read the editor asset source (section 39.3 item 4, ES4b).
    // ReflectionText: SetText walks the values of a package's objects for Text ids already in use (Docs/Design/Localization section
    // 6.4 "LZ5c1 implementation rules").
    // ScriptLevelHooks: a Tryout session binds the Sparks classes of its level through the engine's Sparks program host (Docs/Design/
    // ScriptRuntime/38-EI6f3b.ko.md section 32.129 b2-D8).
    // Localization: the preview game language options start with the source culture tag (Docs/Design/Localization section 8.4 "LZ5e
    // implementation rules").
    // WorldStreaming: a Tryout of a streaming level feeds its cells from memory (Docs/Design/WorldStreaming section 4.12).
    // StaticLightingWorld: a Tryout tells the lighting registry which level instances it merged into the level (Docs/Design/Ignis section
    // 14.17.7).
    // Prefab, PrefabEditor: the edit World of a level expands its prefab placements from the editor packages (Docs/Design/Prefab section
    // 16.45.16).
    // Projects: the check of a new project's path uses the descriptor extension (Docs/Design/RocksStrata section 43.4.3).
    protected override string[] PrivateDependencies => ["Projects", "ObjectSerialization", "LevelAssets", "HostConfig", "EngineAssets", "ContentHashing", "ReflectionText", "ScriptGame", "Localization", "WorldStreaming", "StaticLightingWorld", "Prefab", "PrefabEditor"];
}

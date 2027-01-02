using Rocks.Build;
using Rocks.Build.Rules;

// Product asset type hooks (Docs/Design/RocksStrata section 22 STD42, Docs/Design/MeshAnimationAssets 13.1): one registration for the
// texture, animation, animation graph, control rig, mesh, font, color curve atlas, material, sound graph, level, prefab, baked lighting data, ability cue and blackboard type hooks, shared by the command-line tool and
// the editor shell so that both open, edit and duplicate packages with the same hooks. Developer module: the hook modules depend on the
// cooker.
public sealed class ProductAssetHooks : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "ProductAssetHooks";

    // AssetRuntime: the type hook table in the public signature.
    protected override string[] PublicDependencies => ["Core", "AssetRuntime"];

    // The modules that define the hooks. TerrainTools defines the terrain hooks (level tags and the paint layer name
    // tag of layer info assets — Docs/Design/Terrain 8.10.4), MeshComponentCook the spline mesh tags (Docs/Design/Renderer 56.8) and PlumeSchema the Plume call Build dependencies (Plume 8.22.12 PU5h3b2). Terrain
    // defines no hook itself: Terrain and PlumeSchema are linked so that every host of the asset type
    // module list (AssetTypeSession AssetTypeModules — the command-line tool, the editor shell and the Sandbox editor asset source) links
    // the terrain asset types and the Plume graph record and asset types (Docs/Design/Plume/06-ScriptGraphAndCompile/
    // 06.12.13-BasicModules.ko.md PU4f1a). InputActions, UiScreens and UiWorld are asset type modules too (input action and context
    // assets, input icon sets, screen and game screen widgets — Docs/Design/UiToolkit/51-Ut5Completion/51.07-Ug3Design.ko.md UG3c4a): linked
    // here for the same reason. TerrainMaterial is one too (the terrain material nodes and their property types — Docs/Design/Terrain 14.6.3).
    // SubtitleUi: the subtitle widget class that subtitle WidgetAssets name as their controller
    // (Docs/Design/AudioSystem section 3.59.4). Abilities, GameFeatures and GameplayInteractions: the ability effect, game feature data, state tree,
    // behavior tree, blackboard, environment query and smart object definition assets (Docs/Design/Abilities section 3.6), linked for the same reason.
    // Ai: the hook that gives a new blackboard its self key (Docs/Design/RocksStrata section 33.12).
    // AbilityCues: the ability cue asset (section 8.4); AbilitiesCook defines its hook. AbilityFeatures: the ability actions that game feature data
    // holds (section 11.2.2). PoseRetarget: the pose retarget asset and, with its dependency, the IK rig (Docs/Design/PoseRetarget section 6.5).
    // IkRigAnimation: the IK rig node of animation graphs (Docs/Design/IkRig section 5.2).
    // PoseRetargetAnimation: the pose retarget node of animation graphs (Docs/Design/PoseRetarget section 5.3).
    // ControlRigAnimation: the control rig node of animation graphs and, with its dependency, the control rig asset (Docs/Design/ControlRig section 11.7).
    // ControlRigTools: the build dependencies of control rigs on the rigs whose functions they call (section 16.7).
    // MotionWarping: the window settings that animation events hold and their cook rules (Docs/Design/MotionWarping section 2.1).
    // MotionWarpingWorld: the component of prefabs and levels that warps root motion (section 4.3).
    // AnimationBudget: the budgeted skeletal mesh component of prefabs and levels (Docs/Design/AnimationBudget.ko.md section 3.2).
    // VirtualTextureTypes: the runtime virtual texture asset (Docs/Design/VirtualTexture section 5.1).
    // Font: the font face and font assets (Docs/Design/Font chapter 4) and the build dependencies of fonts on their page textures. FontTools
    // adds the hook that sizes world text from fonts that are not loaded (section 18.5).
    // CurveAssetTools: the hook that sizes material billboards from curves that are not loaded (Docs/Design/EngineRuntime section 48.4).
    // Hlod: the HLOD layer asset (Docs/Design/Hlod section 2.1).
    // UiWebBrowser: the web browser widget of widget assets (Docs/Design/UiToolkit/54-WebBrowser.ko.md).
    // TextureGraph: the texture graph asset (Docs/Design/TextureGraph.ko.md chapter 3).
    protected override string[] PrivateDependencies =>
        ["AbilitiesCook", "AnimationGraph", "AnimationGraphTools", "AnimationTools", "AudioAssets", "CurveAssetTools", "CurveAtlasTools", "FontTools", "LevelAssetsEditor", "Material", "MeshComponentCook", "MeshTools", "PrefabEditor", "SoundGraph", "StaticLightingCook", "Terrain", "TerrainMaterial", "TerrainTools", "PlumeSchema", "TextureTools",
            "InputActions", "UiScreens", "UiWebBrowser", "UiWorld", "SubtitleUi", "Abilities", "AbilityCues", "AbilityFeatures", "Ai", "GameFeatures", "GameplayInteractions", "IkRigAnimation", "PoseRetarget", "PoseRetargetAnimation", "VirtualTextureTypes", "Font", "Hlod", "ControlRigTools", "AnimationBudget", "ControlRigAnimation", "MotionWarping", "MotionWarpingWorld", "TextureGraph"];
}

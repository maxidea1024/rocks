using Rocks.Build;
using Rocks.Build.Rules;

// MeshComponentCook module: the level component data cookers of the mesh components. SplineMeshCollisionCooker (Docs/Design/EngineRuntime
// section 46.6, stage CM6b2) bends the collision of a static mesh along the curve of each spline mesh component of a level and cooks
// the convex hulls and the triangle mesh, which shipping builds cannot create at run time. ProductCookProcessors adds the cooker to the
// level cook processor. SplineMeshAssetTags registers the package tags that tell the material cooker which meshes are drawn along a
// curve (Docs/Design/Renderer section 56.8). SkeletalMeshSlotTags registers the tag that names the animation slots stored in the
// slot layers of a level or prefab (Docs/Design/AnimationComposition section 13.17.5). Developer module: the cooker and the editor link it, shipping runtime targets do not.
public sealed class MeshComponentCook : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "MeshComponentCook";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // LevelAssetsEditor: the component data cooker interface. Physics: the settings the cooked shapes are built with. World: the
    // collision elements of the last mesh the cooker keeps. AssetRuntime: the hook table the tags are registered in.
    protected override string[] PublicDependencies => ["Core", "AssetRuntime", "LevelAssetsEditor", "MeshTools", "Physics", "World"];

    // AnimationTools: the key of the slot layer tag. AssetDatabase and AssetNugget: the fingerprints and the writer of the row keys. AssetCooker: the cook context and its warnings.
    // Collision: the custom profile name. ObjectRuntime: Registry access. WorldIntegration: the component, its curve and the row format.
    // MaterialSchema: the tag keys. PrefabEditor: the tag of prefabs that contain the component.
    protected override string[] PrivateDependencies => ["Animation", "AnimationTools", "AssetCooker", "AssetDatabase", "AssetNugget", "Collision", "MaterialSchema", "Mesh", "ObjectRuntime", "PrefabEditor", "WorldIntegration"];
}

using Rocks.Build;
using Rocks.Build.Rules;

// MeshComponentCook module: the level component data cookers of the mesh components. SplineMeshCollisionCooker (Docs/Design/EngineRuntime
// section 46.6, stage CM6b2) bends the collision of a static mesh along the curve of each spline mesh component of a level and cooks
// the convex hulls and the triangle mesh, which shipping builds cannot create at run time. ProductCookProcessors adds the cooker to the
// level cook processor. Developer module: the cooker and the editor link it, shipping runtime targets do not.
public sealed class MeshComponentCook : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "MeshComponentCook";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // LevelAssetsEditor: the component data cooker interface. Physics: the settings the cooked shapes are built with. World: the
    // collision elements of the last mesh the cooker keeps.
    protected override string[] PublicDependencies => ["Core", "LevelAssetsEditor", "MeshTools", "Physics", "World"];

    // AssetDatabase and AssetNugget: the fingerprints and the writer of the row keys. AssetCooker: the cook context and its warnings.
    // Collision: the custom profile name. ObjectRuntime: Registry access. WorldIntegration: the component, its curve and the row format.
    protected override string[] PrivateDependencies => ["AssetCooker", "AssetDatabase", "AssetNugget", "Collision", "Mesh", "ObjectRuntime", "WorldIntegration"];
}

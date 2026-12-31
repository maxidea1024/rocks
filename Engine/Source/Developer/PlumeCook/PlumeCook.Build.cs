using Rocks.Build;
using Rocks.Build.Rules;

// Plume cooking and authoring sources (Docs/Design/Plume/03-TermsAndModules.ko.md section 3.3, stage PU4f): the Plume script text
// source importer (.rplumescript — Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.13-BasicModules.ko.md PU4f1a) and the PlumeSystem cook
// processor (system compile results in the cooked package, call targets opened as cook dependencies, compile results in the asset nugget
// cache — Docs/Design/Plume/08-Simulation/08.22-Pu5hWorldAndComponent.ko.md PU5h3b2), the PlumeEmitter cook processor and the sprite
// cutout bake shared by both processors (Docs/Design/Plume/10-Renderers/10.13-Pu6bCutoutBake.ko.md PU6b). Later stages add shaders, live constant baking,
// platform filtering and the commandlets. Developer module:
// the cooker and the editor link it, shipping runtime targets do not.
public sealed class PlumeCook : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "PlumeCook";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // AssetDatabase for the importer interface, AssetCooker for the cook processor interface, AssetNugget for the settings key writer, Plume
    // for the cutout vertex count and opacity source enums and the compiled system data, PlumeSchema for the port default issue in the port object
    // result (Docs/Design/Plume/09-DataPorts/09.9-Pu8cPortCook.ko.md 9.9.6) and Texture for the texture source format in the public headers.
    protected override string[] PublicDependencies => ["Core", "AssetDatabase", "AssetCooker", "AssetNugget", "Plume", "PlumeSchema", "Texture"];

    // NodeGraph and NodeGraphTools for reading the graph text,
    // ReflectionText for the property assignments, Localization for the Text fields, ContentHashing for the derived text ids,
    // ObjectRuntime for Registry access, PlumeCompiler and PlumeVm for the system compile and its version set, AssetRuntime for the cook diagnostics and
    // the package of a referenced object, RenderBase for the UE random stream the eight vertex cutout search samples, PlumeTools for the mesh
    // LOD values the cooked package stores (Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md PU7d1), MaterialCook for
    // the material vertex input check the renderer usage feedback uses (Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md PU6d1).
    protected override string[] PrivateDependencies =>
        ["NodeGraph", "NodeGraphTools", "ReflectionText", "Localization", "ContentHashing", "ObjectRuntime", "PlumeCompiler",
            "PlumeVm", "AssetRuntime", "RenderBase", "PlumeTools", "MaterialCook"];
}

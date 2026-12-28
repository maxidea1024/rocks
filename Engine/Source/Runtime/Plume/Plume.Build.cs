using Rocks.Build;
using Rocks.Build.Rules;

// Plume runtime (Docs/Design/Plume/03-TermsAndModules.ko.md section 3.3, 05-ParametersAndData.ko.md section 5.8): the type registry,
// parameter stores and their bindings, the particle data sets (SoA double buffers, allocation policy, persistent ID tables) and the
// asset classes with their stored parameter and compiled result formats (04-AssetModel.ko.md section 4.11). Later stages add the
// simulation. Engine layer module.
public sealed class Plume : EngineModuleRules
{
    protected override string ModuleName => "Plume";

    protected override UnityMode Unity => UnityMode.On;

    // Core for containers and results, ObjectRuntime for the object handles the parameter store slots hold and the reflected classes,
    // PlumeVm for the execution binding types the particle sets build, AssetRuntime for the Asset base and bulk data, NodeGraph for the
    // editor-only graph document fields of the scripts and emitters (the same as SoundGraph), Localization for the display Text fields
    // (category, description, keywords and change notes), Material for the renderer material references (MaterialBase) and
    // Texture for the cutout and material texture parameters (10-Renderers/10.12-Pu6SpriteRenderer.ko.md, decision PUD199) and Mesh for the
    // mesh renderer static mesh references (10-Renderers/10.14-Pu7RibbonMeshLight.ko.md, decision PUD216) and Curves for the curve
    // port keys (09-DataPorts/09.11-Pu8eCurvePorts.ko.md, TangentCurve).
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "PlumeVm", "AssetRuntime", "NodeGraph", "Localization", "Material", "Texture", "Mesh", "Curves"];
}

using Rocks.Build;
using Rocks.Build.Rules;

// Material runtime (Docs/Design/MaterialSystem section 9.4, stage MS4a): the pure render lane calculations over the cooked
// material artifact — render state from the shader traits, constant program evaluation into the constant block floats (UE
// preshader semantics) and texture slot resolution. Device objects, constant block allocation and upload belong to the
// renderer (Renderer RS0b); RenderBase, ShaderCore and GraphicsTypes dependencies are added with the shader set opening.
public sealed class MaterialRuntime : EngineModuleRules
{
    protected override string ModuleName => "MaterialRuntime";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["MaterialSchema", "Core"];
}

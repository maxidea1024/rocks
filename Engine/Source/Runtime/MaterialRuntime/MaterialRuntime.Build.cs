using Rocks.Build;
using Rocks.Build.Rules;

// Material runtime (Docs/Design/MaterialSystem section 9.4, stage MS4a): the pure render lane calculations over the cooked
// material artifact — render state from the shader traits, constant program evaluation into the constant block floats (UE
// preshader semantics) and texture slot resolution. Device objects, constant block allocation and upload belong to the
// renderer (Renderer RS0b). ShaderCore carries the shader format facts for the format capability tier that material pass type
// filters compare (MaterialCapabilityTierOf — moved here from RendererShaders so UiRender can filter UI material passes without
// registering the renderer shader types, Docs/Design/UiToolkit section 41.4).
public sealed class MaterialRuntime : EngineModuleRules
{
    protected override string ModuleName => "MaterialRuntime";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["MaterialSchema", "ShaderCore", "Core"];

    // The constant program computes transcendental functions with DeterministicMath, so light baking (Docs/Design/Ignis decision
    // IGD56) gets the same constant block bytes on every machine.
    protected override string[] PrivateDependencies => ["DeterministicMath"];
}

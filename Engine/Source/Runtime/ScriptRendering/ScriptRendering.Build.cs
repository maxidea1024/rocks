using Rocks.Build;
using Rocks.Build.Rules;

// Sparks rendering bridge (Docs/Design/RenderTargetTexture chapter 13): a script session extension that defines the
// `World.Rendering` host functions (`CreateRenderTarget`, `OpenRenderTarget`, `CreateMaterial`) and the held host value kinds
// `RenderTarget` and `DynamicMaterial` in the script runtime of one ScriptSession. Render targets belong to the RenderTargetScene and
// runtime materials to the RenderMaterialScene of the bound World. Engine layer module.
public sealed class ScriptRendering : EngineModuleRules
{
    protected override string ModuleName => "ScriptRendering";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ScriptWorld for the session extension, SparksVm for the host function types, World for the runtime material ids and render target
    // references.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "SparksVm", "ScriptWorld", "World"];

    // ScriptRuntime for the host value kinds, ScriptAssets and AssetRuntime for the asset values, Texture for the render target asset and
    // its formats, WorldIntegration for the render scene of the World.
    protected override string[] PrivateDependencies => ["ScriptRuntime", "ScriptAssets", "AssetRuntime", "Texture", "WorldIntegration"];
}

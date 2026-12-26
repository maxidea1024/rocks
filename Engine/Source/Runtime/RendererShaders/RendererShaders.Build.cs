using Rocks.Build;
using Rocks.Build.Rules;

// Renderer shader declarations without a device (Docs/Design/Renderer sections 3.2 and 21): material pass shader types, engine mesh
// pass types, the support filter that reads MaterialShaderTraits, the static mesh vertex input type and the shared constant slot and
// resource structs. The cooker starts this module with the engine group and sees its types in the shader type registry (section 3.2,
// revision 14). RenderBase and RenderGraph provide the parameter struct resource member types (revision 19); the module never creates a
// device or records commands. MaterialSchema reads the material traits bytes; RenderData holds the numbering tables.
public sealed class RendererShaders : EngineModuleRules
{
    protected override string ModuleName => "RendererShaders";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["ShaderCore", "RenderData", "MaterialSchema", "MaterialRuntime", "RenderBase", "RenderGraph", "Core"];

    // The module lifetime object registers the shader types with the host shader type registry (ModuleLoader start context).
    protected override string[] PrivateDependencies => ["ModuleLoader"];

    // C++ and HLSL shared definitions (Engine/Shaders/Shared): the static lighting policy numbers, included as
    // <Shared/StaticLightingPolicy.h>.
    protected override IReadOnlyList<string> PrivateIncludeDirectories(BuildContext context) => [context.PathInRoot("Engine/Shaders")];
}

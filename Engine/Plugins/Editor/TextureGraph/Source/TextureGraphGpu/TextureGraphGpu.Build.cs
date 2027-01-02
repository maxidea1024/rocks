using Rocks.Build;
using Rocks.Build.Rules;

// Runs a recorded texture graph program on a graphics device (Docs/Design/TextureGraph.ko.md section 6.4). The shaders are engine shader types
// under Engine/Shaders/Private/TextureGraph; the module lifetime object registers them in the host shader type registry. Developer module:
// only the editor and the Sandbox self test link it, so a game neither compiles nor cooks these shaders.
public sealed class TextureGraphGpu : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "TextureGraphGpu";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // TextureGraphTools: the program and the image. RenderBase: the shader set and the pipeline cache.
    protected override string[] PublicDependencies => ["TextureGraphTools", "Graphics", "RenderBase", "ShaderCore"];

    // The module lifetime object reads the host services (ModuleLoader start context).
    protected override string[] PrivateDependencies => ["ModuleLoader"];
}

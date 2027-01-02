using Rocks.Build;
using Rocks.Build.Rules;

// Runs a recorded texture graph program on a graphics device (Docs/Design/TextureGraph.ko.md section 6.4). The shaders are in the
// Shaders folder of this plugin; the module lifetime object registers them in the host shader type registry. Editor module: a commandlet with
// shader types that the game lacks would cook a shader library that the game cannot open (Docs/Design/ShaderSystem section 16.7 SSD111).
public sealed class TextureGraphGpu : PluginModuleRules
{
    protected override string ModuleName => "TextureGraphGpu";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // TextureGraphTools: the program and the image. RenderBase: the shader set and the pipeline cache.
    protected override string[] PublicDependencies => ["TextureGraphTools", "Graphics", "RenderBase", "ShaderCore"];

    // The module lifetime object reads the host services (ModuleLoader start context).
    protected override string[] PrivateDependencies => ["ModuleLoader"];
}

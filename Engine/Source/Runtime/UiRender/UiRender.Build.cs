using Rocks.Build;
using Rocks.Build.Rules;

// Turns UI draw data into Graphics commands on the Render lane (Docs/Design/UiToolkit/02-LayersAndModules.ko.md, UiRender row). The UI shaders are engine shader
// types under Engine/Shaders/Private/Ui (UiToolkit section 9.1 UW1a); the module lifetime object registers them in the host shader type
// registry, the same way RenderBase registers its engine shader types.
public sealed class UiRender : EngineModuleRules
{
    protected override string ModuleName => "UiRender";

    // The Render lane side records UI frames as RenderGraph passes (UiToolkit 18.4); UiLaneRenderer exposes graph types publicly.
    protected override string[] PublicDependencies => ["UiCore", "Graphics", "TextLayout", "RenderBase", "RenderGraph", "ShaderCore"];

    // The module lifetime object reads the host services (ModuleLoader start context).
    // nanosvg rasterizes SVG vector images and icons (UiToolkit 17.2); no nanosvg type appears in the public headers.
    // MaterialRuntime reads the material shader traits and the format capability tier for the UI material pass filter (UiToolkit
    // section 41.4); UiRender does not depend on RendererShaders so UI-only programs do not register the renderer shader types.
    protected override string[] PrivateDependencies => ["ModuleLoader", "NanoSvg", "MaterialRuntime"];
}

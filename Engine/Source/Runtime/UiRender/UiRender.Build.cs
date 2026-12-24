using Rocks.Build;
using Rocks.Build.Rules;

// Turns UI draw data into Graphics commands on the Render lane (Docs/Design/UiToolkit/02-LayersAndModules.ko.md, UiRender row). The UI shaders are engine shader
// types under Engine/Shaders/Private/Ui (UiToolkit section 9.1 UW1a); the module lifetime object registers them in the host shader type
// registry, the same way RenderBase registers its engine shader types.
public sealed class UiRender : EngineModuleRules
{
    protected override string ModuleName => "UiRender";

    // The Render lane side records UI frames as RenderGraph passes (UiToolkit 18.4); UiLaneRenderer exposes graph types publicly.
    // UiMaterialTable owns copied cooked material data and exposes its rows (MaterialSchema, MaterialRuntime — UiToolkit 41.11).
    protected override string[] PublicDependencies => ["UiCore", "Graphics", "TextLayout", "RenderBase", "RenderGraph", "ShaderCore", "MaterialSchema", "MaterialRuntime"];

    // The module lifetime object reads the host services (ModuleLoader start context).
    // nanosvg rasterizes SVG vector images and icons (UiToolkit 17.2); no nanosvg type appears in the public headers.
    // DeterministicMath encodes clear colors and glass tints for gamma space targets (UiToolkit 53.8).
    // UiRender does not depend on RendererShaders so UI-only programs do not register the renderer shader types.
    // TraceCapture publishes the glyph and vector atlas page counts as trace counters (UiToolkit 53.10.4).
    // Config: the render.hdr.ui.* settings (Docs/Design/Renderer section 51.8.17).
    // RasterCodec builds the signed distance fields of vector images for arbitrary glass shapes (UiToolkit 43.8).
    protected override string[] PrivateDependencies => ["Config", "DeterministicMath", "ModuleLoader", "NanoSvg", "RasterCodec", "TraceCapture"];
}

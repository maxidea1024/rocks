using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Render scene side of Plume (Docs/Design/Plume/10-Renderers/10.18-Pu6cRenderData.ko.md section 10.18.4, module table 03-TermsAndModules):
// the PlumeSceneSubsystem keeps one particle row of the World render scene per registered effect component (UE FNiagaraSceneProxy), updates
// the row bounds after each instance tick and builds the particle frame of the World. EnginePlume does not know this module: the subsystem
// implements the PlumeSceneBridge interface and hooks itself into the Plume World subsystem. ClientOnly: dedicated servers have no render
// scene, so Server targets leave it out (their effect components have no Plume World subsystem either — PUD159).
public sealed class PlumeRender : EngineModuleRules
{
    protected override string ModuleName => "PlumeRender";

    protected override ModuleType ModuleType => ModuleType.ClientOnly;

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // World: the WorldSubsystem base. EnginePlume: the PlumeSceneBridge interface, the Plume World subsystem and the effect component.
    // WorldIntegration: the RenderSceneSubsystem particle rows and the RenderParticleSource interface. RenderData: the particle frame and the
    // local bounds of a row. Plume: the renderer state keeps read binding values and the pixel coverage mode (public header types); the
    // scene side also reads the instance tick serial, emitter particle buffers and sprite layouts.
    protected override string[] PublicDependencies => ["World", "EnginePlume", "WorldIntegration", "RenderData", "Plume"];

    // ModuleLoader: the module start context that finds the World subsystem catalog. Sprite materials (section 10.18.6): AssetRuntime,
    // ObjectRuntime, EngineAssets, Material and Texture map a renderer material or texture object to its asset id through the World asset
    // manager registry; MaterialSchema reads the material parameter table and shader traits (effective blend, texture slot kinds);
    // GraphicsTypes compares the override texture dimension. Mesh: the particle mesh slots map a static mesh object to its asset id
    // (section 10.21.5).
    protected override string[] PrivateDependencies =>
        ["ModuleLoader", "AssetRuntime", "ObjectRuntime", "EngineAssets", "Material", "Mesh", "Texture", "MaterialSchema", "GraphicsTypes"];
}

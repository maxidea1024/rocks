using Rocks.Build.Rules;

// Immediate drawing on the game screen (Docs/Design/ScreenCanvas.ko.md), the counterpart of the UE UCanvas and AHUD::DrawHUD: game code registers a
// ScreenCanvasSource with the World subsystem and draws through a ScreenCanvas every frame. The drawing is recorded in the UI paint list, so the
// plugin has no renderer of its own. ClientOnly: dedicated servers link no UI.
public sealed class ScreenCanvas : PluginModuleRules
{
    protected override string ModuleName => "ScreenCanvas";

    // InputActions: the key of a hit area event. ScreenCanvasBase: the values the C++ API shares with Sparks. UiCore: brushes, font styles and transforms in the public header. World: the subsystem base. UiWorld: the player screen the subsystem draws on.
    protected override string[] PublicDependencies => ["Core", "InputActions", "ObjectRuntime", "ScreenCanvasBase", "UiCore", "UiWorld", "World"];

    // AssetRuntime, EngineAssets and Font: the prebaked fonts text is drawn with. Config: the console variable. Engine: the game viewport of the World. Gameplay: the player scene view and the pointer dispatch that asks the hit areas. WorldIntegration: the draw requests of render targets. UiFramework: text labels and the asset resolver. ModuleLoader: the module object offers
    // ScreenCanvasSubsystem in the World subsystem catalog.
    protected override string[] PrivateDependencies => ["AssetRuntime", "Config", "Engine", "EngineAssets", "Font", "Gameplay", "ModuleLoader", "UiFramework", "WorldIntegration"];
}

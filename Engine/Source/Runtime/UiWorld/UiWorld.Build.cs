using Rocks.Build;
using Rocks.Build.Rules;

// UI in the world (Docs/Design/UiToolkit section 2): world-space widget components, their virtual pointer interaction
// and the presenter that draws them into the game viewport (UE UWidgetComponent and the UMG game layer). Kept apart from
// WorldIntegration (asset components above World) so server builds do not link the UI and its render path.
public sealed class UiWorld : EngineModuleRules
{
    protected override string ModuleName => "UiWorld";

    // WorldIntegration: the texture and material render caches UiAssetBrushes resolves asset brushes through
    // (Docs/Design/UiToolkit section 41.16, AB3).
    // Gameplay (with Engine): the game viewport UI connects LocalPlayer subsystems and the engine subsystem that owns
    // the viewport widget table (Docs/Design/UiToolkit section 51.5, UG1).
    // UiScreens: the screen input router each player's screens route through and the capture and lock modes the
    // viewport input state shares with screen input configs (Docs/Design/UiToolkit section 51.6, UG2a).
    // Font: UiAssetFonts loads font assets for UI text (Docs/Design/UiToolkit section 53.21.6, FT3e4).
    protected override string[] PublicDependencies => ["World", "UiWidget", "UiRender", "WorldIntegration", "Gameplay", "Engine", "UiScreens", "Font"];

    // EngineAssets: the engine AssetManager the players' screen input contexts are leased from when the host sets none
    // (Docs/Design/UiToolkit section 51.6, UG2c2), and the world ComponentAssetLoader whose AssetManager prepares widget assets of
    // world widgets (section 53.11.3).
    protected override string[] PrivateDependencies => ["EngineAssets"];
}

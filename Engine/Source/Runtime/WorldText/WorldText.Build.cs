using Rocks.Build;
using Rocks.Build.Rules;

// Text drawn in the world (Docs/Design/Font chapter 18, stage TX2): TextRenderComponent draws a prebaked font as a mesh, and TextRenderActor
// places one. Server targets link it because levels hold the component; it depends on neither the font library (TextLayoutBackend) nor the UI
// modules. Generated headers are <WorldText/*.generated.h>, module registration is RegisterWorldTextTypes and the identity spec is
// WorldText.rocksids.json.
public sealed class WorldText : EngineModuleRules
{
    protected override string ModuleName => "WorldText";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // Font: the font asset and the layout of prebaked text. Localization: the text and its language context. WorldIntegration: MeshComponent,
    // the scene mesh and the component asset loader.
    protected override string[] PublicDependencies => ["Font", "Localization", "WorldIntegration"];
}

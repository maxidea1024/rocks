using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

public sealed class CommandletTarget : TargetRules
{
    public override string Name => "Commandlet";

    // Development tool and test executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    // Reads and writes editor data: test fixtures and asset tools keep EditorOnly fields (Docs/Design/BuildTargets section 3.4 BS2c — the
    // ROCKS_WITH_EDITOR_DATA=1 test combination).
    public override bool WithEditorData => true;

    public override IReadOnlyList<string> Modules => ["RocksCommandlet"];

    // Engine plugins linked into the commandlet (Docs/Design/BuildTargets section 3.9): UnrealExchange (the asset-import-unreal command,
    // Docs/Design/UnrealExchange section 10.5), UiInventorySample and UiConversationSample (asset commands start the Runtime modules of the plugins a project
    // enables — Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md section 53.7.5 item 6 b), RenderTrace (its material node —
    // Docs/Design/MaterialSystem section 21.4), and Foliage (levels with foliage and the foliage types can only be cooked with its types and
    // cook processors — Docs/Design/Foliage section 1.4), PlantGraph (asset commands read the plant graphs of a project —
    // Docs/Design/Foliage chapter 15), and ScreenCanvas (levels with a Sparks component that draws on the screen — Docs/Design/ScreenCanvas.ko.md
    // chapter 12).
    public override IReadOnlyList<PluginReference> Plugins => [new("UnrealExchange", true), new("GltfImporter", true), new("UsdImporter", true), new("UiInventorySample", true), new("UiConversationSample", true), new("RenderTrace", true), new("Foliage", true), new("PlantGraph", true), new("ScreenCanvas", true), new("TextureGraph", true)];

    public override bool CheckPublicHeaders => true;

    // shader-compile starts ShaderCompileWorker next to the commandlet (Docs/Design/ShaderSystem section 11.1 SC13 and SC14). Commandlet is a
    // Monolithic Program, so the worker is a companion target, not a TestPrograms entry (that list is for Modular test targets).
    // The lighting bake starts IgnisWorker the same way (Docs/Design/Ignis section 14.10.12).
    public override IReadOnlyList<string> CompanionTargets => ["ShaderCompileWorker", "IgnisWorker"];
}

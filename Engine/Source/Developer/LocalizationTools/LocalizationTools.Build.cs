using Rocks.Build;
using Rocks.Build.Rules;

// Localization tools (Docs/Design/Localization section 7.3 "LZ3h implementation rules", section 7.7 "LZ3i implementation rules"): the
// C++ code text lexer, the text-sync file synchronization and the text-check inspection behind the RocksCommandlet text-* commands.
// Developer module: the commandlet and tool programs link it, shipping runtime targets do not.
public sealed class LocalizationTools : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "LocalizationTools";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // Core: String and Array appear in the public headers.
    protected override string[] PublicDependencies => ["Core"];

    // Localization: key grammar, literal limits, the format grammar and outline, rich text markup, culture tags and the text allocator.
    // TextCatalog: the translation file constants (extension, format, size limit, reserved tool file names) and InspectCultureFiles
    // for text-check. Projects: FindEngineDirectory, the default repository folder of the text-* commands. ObjectRuntime: the type
    // registry and the editor display text sources that GatherMetadataTexts reads (section 7.3 "LZ5a2d1 implementation rules").
    protected override string[] PrivateDependencies => ["Localization", "TextCatalog", "Projects", "ObjectRuntime"];
}

using Rocks.Build;
using Rocks.Build.Rules;

// Translation file reader (Docs/Design/Localization section 7.2 "runtime read", LZ3c1): reads the JSON5 source language and language
// files of the Localization folders and builds one CatalogSnapshot per language folder. Development builds (editor, Sandbox, game
// development builds) use it; shipping builds load the binary catalog (section 7.6). Engine layer module above Core's Localization.
public sealed class TextCatalog : EngineModuleRules
{
    protected override string ModuleName => "TextCatalog";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // Localization: CatalogSnapshot and CultureTag appear in the public header. TraceCapture: the translation miss counters
    // (section 8.7) are public TraceCounter objects.
    protected override string[] PublicDependencies => ["Core", "Localization", "TraceCapture"];

    // ContentHashing computes the acceptance hash (BLAKE3); Config registers, reads and follows the internationalization.culture
    // user setting (sections 8.2 and 8.3). The public headers only forward-declare config types.
    protected override string[] PrivateDependencies => ["ContentHashing", "Config"];
}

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

    // Core: String and Array appear in the public headers. Localization and TextCatalog: TextCook.h exposes CultureTag and
    // TextCatalogDiagnostic (section 7.6 "LZ5b2a implementation rules"); privately they also give the key grammar, literal limits,
    // the format grammar and outline, rich text markup, the text allocator, the translation file constants and InspectCultureFiles.
    // ObjectRuntime: AssetTextGather.h takes the package ObjectHandle (section 7.3 "LZ5c3c implementation rules"); privately it also
    // gives the type registry and the editor display text sources that GatherMetadataTexts reads (section 7.3 "LZ5a2d1
    // implementation rules").
    protected override string[] PublicDependencies => ["Core", "Localization", "TextCatalog", "ObjectRuntime"];

    // Projects: FindEngineDirectory, the default repository folder of the text-* commands. ReflectionText: the reflection value walk
    // and the path key text hook that GatherAssetTexts uses (section 7.3 "LZ5c3c implementation rules"). ObjectSerialization: the
    // unsaveable object test (IsUnsaveableObject) that keeps GatherAssetTexts to the objects a cooked package writes.
    // AssetRuntime: text-fix-ids derives the new asset text ids with DeriveDuplicatedTextId, the same derivation as an editor
    // duplicate (Docs/Design/Localization section 7.3 "LZ5c3e2a implementation rules"). AssetDatabase: text-check --assets pairs
    // localized asset variants with their originals by logical path keys (LocalizedAssetPath.h — section 6.5 "LZ5d1
    // implementation rules"). SparksCompiler: the syntax-only Loc collection of the project's Sparks packages (section 7.3 "LZ6
    // implementation rules").
    protected override string[] PrivateDependencies =>
        ["Projects", "ReflectionText", "ObjectSerialization", "AssetRuntime", "AssetDatabase", "SparksCompiler"];
}

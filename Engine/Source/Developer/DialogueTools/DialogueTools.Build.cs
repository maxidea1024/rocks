using Rocks.Build;
using Rocks.Build.Rules;

// Dialogue recording tools (Docs/Design/AudioSystem section 3.59.5): the `dialogue-script-export` and `dialogue-script-import` commands of
// RocksCommandlet. Kept apart from AudioTools because programs without editor data (AudioBench) link AudioTools, while these commands edit
// packages through AssetCommandlets. Developer module: the commandlet program and EngineTests link it.
public sealed class DialogueTools : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "DialogueTools";

    // Core: the commandlet output types in the public header.
    protected override string[] PublicDependencies => ["Core"];

    // AssetCommandlets and AssetDatabase: the asset session, the index and the package set. AssetRuntime: the localized asset culture rules.
    // AudioAssets: the dialogue lines, voices and clips. AudioTools: the SoundClip importer name and extensions. ContentHashing: recording
    // codes and the source file hash. Localization and TextCatalog: the texts and the translation files. LocalizationTools: CSV cells
    // (TextCsvCell.h). ReflectionText: the assignments that link clips to dialogue contexts.
    protected override string[] PrivateDependencies => ["AssetCommandlets", "AssetDatabase", "AssetRuntime", "AudioAssets", "AudioTools", "ContentHashing",
        "Localization", "TextCatalog", "LocalizationTools", "ReflectionText"];
}

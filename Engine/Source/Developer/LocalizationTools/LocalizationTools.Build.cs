using Rocks.Build;
using Rocks.Build.Rules;

// Localization tools (Docs/Design/Localization section 7.3 "LZ3h implementation rules"): the C++ code text lexer and the text-sync
// file synchronization behind the RocksCommandlet text-* commands. Developer module: the commandlet and tool programs link it, shipping
// runtime targets do not.
public sealed class LocalizationTools : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "LocalizationTools";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // Core: String and Array appear in the public headers.
    protected override string[] PublicDependencies => ["Core"];

    // Localization: key grammar, literal limits, the format grammar, culture tags and the text allocator. TextCatalog: the translation
    // file constants (extension, format, size limit, reserved tool file names). Projects: FindEngineDirectory, the default repository
    // folder of the text-sync command.
    protected override string[] PrivateDependencies => ["Localization", "TextCatalog", "Projects"];
}

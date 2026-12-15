using Rocks.Build;
using Rocks.Build.Rules;

// Plume cooking and authoring sources (Docs/Design/Plume/03-TermsAndModules.ko.md section 3.3, stage PU4f): the Plume script text
// source importer (.rplumescript — Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.13-BasicModules.ko.md PU4f1a). Later stages add the
// cook processor (system compile results, shaders, live constant baking, platform filtering) and the commandlets. Developer module:
// the cooker and the editor link it, shipping runtime targets do not.
public sealed class PlumeCook : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "PlumeCook";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // AssetDatabase for the importer interface in the public header.
    protected override string[] PublicDependencies => ["Core", "AssetDatabase"];

    // Plume for the script asset classes, PlumeSchema for the script graph domain (graph validation), NodeGraph and NodeGraphTools for reading the graph text,
    // ReflectionText for the property assignments, Localization for the Text fields, ContentHashing for the derived text ids,
    // ObjectRuntime for Registry access.
    protected override string[] PrivateDependencies => ["Plume", "PlumeSchema", "NodeGraph", "NodeGraphTools", "ReflectionText", "Localization", "ContentHashing", "ObjectRuntime"];
}

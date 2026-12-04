using Rocks.Build;
using Rocks.Build.Rules;

// SoundGraph tools (Docs/Design/AudioSystem section 3.57.17 AU10f3): the node graph domain "Sound" (schema, pin type table, the document node
// type table with UE style variants and auto conversion types), its NodeTypeRegistry registration and the document compiler that turns a
// GraphDocument into an immutable SoundGraphProgram with located diagnostics. Developer module: editor, cooker and tool programs link it,
// shipping runtime targets do not.
public sealed class SoundGraphTools : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "SoundGraphTools";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // SoundGraph: runtime node types, the program builder and the record structs. NodeGraph: documents, schema, registry, flattening and
    // property record reading.
    protected override string[] PublicDependencies => ["SoundGraph", "NodeGraph"];
}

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

    // SoundGraph: runtime node types, the program builder, the record structs and the SoundGraph asset. NodeGraph: documents, schema,
    // registry, flattening and property record reading. AssetCooker: the SoundGraph cook processor (section 3.57.18).
    protected override string[] PublicDependencies => ["SoundGraph", "NodeGraph", "AssetCooker"];

    // ContentHashing: deterministic ids of expanded patch nodes (DeriveGuid, section 3.57.46). ObjectSerialization: node property
    // records written by the editing helpers (RefreshSoundGraphPatchNodes, section 3.57.46 f9b3). NodeGraphTools: placing a member node
    // with the node menu rules (section 3.60a.7).
    protected override string[] PrivateDependencies => ["ContentHashing", "NodeGraphTools", "ObjectSerialization"];
}

using Rocks.Build;
using Rocks.Build.Rules;

// Plume script graph schema (Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md section 6.11, stage PU3b): the NodeGraph domain "Plume"
// with its pin type table (Plume type ids plus a static range), the connection rules (UE strict type assignment, lossy conversion
// warnings, automatic Convert nodes), the 20 node kinds with their reflected property structs and dynamic pin functions, the built-in
// op table (the 100 UE ops) and the catalog that registers all of it in a NodeTypeRegistry. Edit data only: no compiler, no editor
// screens. Generated headers <PlumeSchema/...generated.h>, module registration rocks::generated::PlumeSchema::RegisterModuleTypes
// (called by RegisterPlumeSchemaTypes), identity spec PlumeSchema.rocksids.json.
public sealed class PlumeSchema : EngineModuleRules
{
    protected override string ModuleName => "PlumeSchema";

    protected override UnityMode Unity => UnityMode.On;

    // NodeGraph for the schema, registry, descriptors and property record reading. Plume for the type ids, type registry, script roles
    // and the stored parameter struct the Assignment node keeps.
    protected override string[] PublicDependencies => ["NodeGraph", "Plume"];

    // MaterialSchema for the vertex input tag key and the PlumeSprite vertex input name the system tag hook writes
    // (Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md PU6d1).
    protected override string[] PrivateDependencies => ["MaterialSchema"];
}

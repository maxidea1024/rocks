using Rocks.Build;
using Rocks.Build.Rules;

// The mesh commands of the command-line tool (Docs/Design/MeshEditor/10-MX2dReimport.ko.md section 10.15): asset-import-lod adds or replaces
// one LOD of a static mesh from a file without the editor. Developer module: the RocksCommandlet program registers the command, and EngineTests
// calls it in process.
public sealed class MeshCommandlets : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "MeshCommandlets";

    // AssetCommandlets: the asset command context, session and output helpers.
    protected override string[] PublicDependencies => ["AssetCommandlets"];

    // MeshTools: the LOD import itself and the mesh file readers. Mesh, MeshSource: the mesh that is edited and its source data.
    protected override string[] PrivateDependencies => ["Mesh", "MeshSource", "MeshTools", "ModuleLoader"];
}

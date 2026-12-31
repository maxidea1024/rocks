using Rocks.Build.Rules;

// Unreal exchange importer (Docs/Design/UnrealExchange section 10.1): reads exchange bundles written by the RocksExport Unreal Engine
// plugin and imports them as Rocks assets. The plugin descriptor (UnrealExchange.rocksplugin) gives the module type (Developer: never in
// Release game targets) and folder. It is disabled by default; the module adds its importers to the AssetDatabase registry, so a project uses them by enabling the plugin.
// Stage UX1a adds the bundle reader, path mapping and import order (section 10.4); stage UX1c adds the import plan, the existing asset
// lookup, the kind importer table and the asset-import-unreal command (section 10.5). Stage UX2b adds the common kind import frame
// (section 10.6: the reflected import options struct, asset document re-reading, settings translation) and the texture import (section
// 4.6). Stage UX3b adds the static mesh record loading, the conversion to the static mesh import spec and the unreal_static_mesh
// importer (section 5.5); stage UX7b adds the skeleton and skeletal mesh conversion and importers (section 6.4); stage UX8b adds the animation clip conversion and importer (section 7.2); stage UX9b adds the physical material importer (section 19.2); stage UX13b adds the terrain grass type importer (section 24.2); stage ACM9 adds the float curve and AnimMontage importers (section 21); stage AB7c adds the blend space importer (section 23); stage IK7b adds the IK rig importer (section 25); stage RTG9 adds the retargeter importer (section 26); stage CTR13b adds the Control Rig importer (section 28). Plugin modules may depend on engine modules, never the reverse (Docs/Design/BuildTargets BD39). Generated headers are
// <UnrealExchange/<Header>.generated.h>, module registration is rocks::generated::UnrealExchange::RegisterModuleTypes (called by
// RegisterUnrealExchangeTypes), and the identity spec is UnrealExchange.rocksids.json.
public sealed class UnrealExchange : PluginModuleRules
{
    protected override string ModuleName => "UnrealExchange";

    // AssetRuntime: AssetDiagnosticCode. MeshSource: variable blob layout limits (MeshMaxSourceInfluences, MaxNameFieldBytes).
    // AssetDatabase: the AssetIndex tag lookup and AssetService (section 10.5). AssetCommandlets: the asset command session.
    // ObjectRuntime: the reflected import options struct. ReflectionText: ImportJson for the translated settings (section 10.6 item 8).
    // Texture: the texture output classes and TextureSource (section 4.6). Mesh, MeshTools: the static mesh settings structs, collision
    // and the static mesh import service spec (section 5.5). Animation, AnimationTools: the skeleton and clip types and the skeleton and clip
    // import service specs (sections 6.4, 7.2). Curves: TangentCurve for clip curves (section 7.2). MaterialSchema, Material: the material
    // traits, usage and preview settings the material settings translation fills (section 8.7 item 7). NodeGraph: the material graph document
    // the graph translation builds (section 8.7 item 14).
    // IkRig, PoseRetarget: the solver and step settings the IK rig and retargeter conversions fill (sections 25.5, 26.4).
    // ControlRig: the hierarchy, control, connector and variable types the Control Rig conversion fills (section 28.4).
    // MaterialCompiler: MaterialTranslationTarget in the public graph input and FindReachingUnknownNodes (section 8.7 item 14, UX4b1b4b).
    protected override string[] PublicDependencies =>
        ["Core", "ObjectRuntime", "ReflectionText", "AssetRuntime", "MeshSource", "AssetDatabase", "AssetCommandlets", "Texture", "Mesh",
         "MeshTools", "Animation", "AnimationTools", "Curves", "IkRig", "PoseRetarget", "ControlRig", "MaterialSchema", "Material", "NodeGraph", "MaterialCompiler"];

    // ModuleLoader: the module start context that finds the importer registry.
    // ImageCodec: the source size limits shared with file imports (ImageDecodeLimits defaults — section 4.6 item 2).
    // ObjectSerialization: material graph node property records (section 8.7 item 14).
    // MaterialCook: the material importer's node registry and reference sync, the same as the material file importer (section 8.7 item 14);
    // CurveAtlas because the generated module registration includes the reflected modules MaterialCook links privately; Physics for the
    // same reason through MeshTools (static mesh physics cooking — PhysicsModule section 7.1.30 PH6e3b). PhysicsAssets: the physical
    // material importer's output type (section 19.2, stage UX9b). CurveAssets: the float curve importer's output type (section 21.3). Physics, PhysicsAssets: the physics asset importer (section 22.2, stage UX12b).
    // Terrain: the output type of the grass type importer (section 23.2, stage UX13b).
    // ControlRigTools: the graph domain, node catalog and compiler the Control Rig graph conversion uses (sections 28.6-28.9).
    protected override string[] PrivateDependencies => ["ModuleLoader", "ContentHashing", "ImageCodec", "ObjectSerialization", "MaterialCook", "AssetCooker", "CurveAssets", "CurveAtlas", "Physics", "PhysicsAssets", "Terrain", "ControlRigTools"];
}

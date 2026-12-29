using Rocks.Build;
using Rocks.Build.Rules;

// Device-free render description values (Docs/Design/Renderer section 3.2). The numbering tables owned by the Renderer spec
// (section 14.2, decision RN5): MaterialDomain, BlendMode and ShadingModel. Material stage MS3b created the module early because the
// material asset fields need these enums (Docs/Design/MaterialSystem section 4.6, request MRD15). Renderer RS0a2 adds the scene
// description value types (section 22.2): ids, the id allocator, the scene change list, view and mesh descriptions and the frame packet.
// The runtime virtual texture enums, values and size functions live here because the renderer and the material schema both need them
// (Docs/Design/VirtualTexture decision VTD17).
// GraphicsTypes provides the vertex and index formats and MetaSchema the lane transfer mark. Reflected enums need ObjectRuntime for the
// generated code. Generated header <RenderData/MaterialEnums.generated.h>, module registration
// rocks::generated::RenderData::RegisterModuleTypes (called by RegisterRenderDataTypes), identity spec RenderData.rocksids.json.
public sealed class RenderData : EngineModuleRules
{
    protected override string ModuleName => "RenderData";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // Curves provides the key type of the fixed-capacity post-process curve PostCurve (Docs/Design/Renderer section 51.3). PolyteData
    // provides the table counts of a cooked Polyte mesh (RenderMeshPolyteDesc, Docs/Design/Polyte section 4.1).
    protected override string[] PublicDependencies => ["ObjectRuntime", "GraphicsTypes", "MetaSchema", "Curves", "PolyteData"];

    // C++ and HLSL shared layout headers (Engine/Shaders/Shared): the editor picking result layout (Docs/Design/Renderer section
    // 49.4) is decoded here and written by the picking compute shaders, included as <Shared/EditorPickLayout.h>.
    protected override IReadOnlyList<string> PrivateIncludeDirectories(BuildContext context) => [context.PathInRoot("Engine/Shaders")];
}

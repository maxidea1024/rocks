using Rocks.Build;
using Rocks.Build.Rules;

// The runtime virtual texture asset (Docs/Design/VirtualTexture section 5.1, stage VT3): RuntimeVirtualTexture, a settings asset without
// pixel data. It is its own module because every primitive component names the virtual textures it draws into and World must not depend on
// Texture or the renderer (decision VTD2). The enums, the plain value copy and the size functions live in RenderData (decision VTD17).
// Generated headers are <VirtualTextureTypes/*.generated.h>, module registration is
// rocks::generated::VirtualTextureTypes::RegisterModuleTypes (called by RegisterVirtualTextureTypes), and the identity spec is
// VirtualTextureTypes.rocksids.json.
public sealed class VirtualTextureTypes : EngineModuleRules
{
    protected override string ModuleName => "VirtualTextureTypes";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // AssetRuntime: the Asset base class. RenderData: the content, priority and tile enums and RuntimeVirtualTextureValues.
    // CoreTypeBindings: the Vec4 field mirror.
    protected override string[] PublicDependencies => ["AssetRuntime", "RenderData", "CoreTypeBindings"];
}

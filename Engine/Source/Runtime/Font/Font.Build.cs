using Rocks.Build;
using Rocks.Build.Rules;

// The font asset types (Docs/Design/Font chapter 4, stage FT3c): FontFace (one source font file with its raster settings) and Font (a
// composite font made of faces, or a prebaked atlas font) and TextLibraryData (the ICU data of the engine, stage FT7a), plus the checks the
// cook and the runtime share. Runtime module without a font library: it depends on TextLayout, not on TextLayoutBackend, so server targets
// link it (Docs/Design/Font/03-Modules.ko.md). Generated headers are <Font/*.generated.h>, module registration is
// rocks::generated::Font::RegisterModuleTypes (called by RegisterFontTypes), and the identity spec is Font.rocksids.json.
public sealed class Font : EngineModuleRules
{
    protected override string ModuleName => "Font";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // AssetRuntime: the Asset base class and bulk data references. CoreTypeBindings: the LinearColor field mirror. Texture: the pages of
    // prebaked fonts. TextLayout: the plain setting types the reflected ones mirror.
    protected override string[] PublicDependencies => ["AssetRuntime", "CoreTypeBindings", "Texture", "TextLayout"];
}

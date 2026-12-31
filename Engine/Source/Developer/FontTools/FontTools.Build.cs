using Rocks.Build;
using Rocks.Build.Rules;

// Font asset tools (Docs/Design/Font chapter 14, stage FT4b): the font file importer (font_face for ttf, ttc, otf and otc files — UE
// UFontFileImportFactory). It makes a FontFace and, on a new import, a Font that uses it. Developer module: editors and tool programs link
// it. It doesn't depend on TextLayoutBackend, which only client targets link; the host passes the function that opens the faces. The cook
// processors of both assets (stage FT4c) check them and put the font file where the loading policy says. The one of TextLibraryData (stage
// FT7a) keeps the ICU data inside the package and leaves it out of server cooks. The prebaked font importer (chapter 16,
// prebaked_font — UE UTrueTypeFontFactory) draws the glyphs of a font file into page textures; the host passes the function that draws them.
public sealed class FontTools : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "FontTools";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // AssetCooker: CookProcessor. AssetDatabase: AssetImporter and AssetImportContext. Font: the font asset classes and the import options.
    // TextLayout: the font file header reader and the inspection function type.
    protected override string[] PublicDependencies => ["Core", "AssetCooker", "AssetDatabase", "Font", "TextLayout"];

    // Localization: the text of the import options window (section 14.6). RasterCodec: the distance fields of prebaked fonts (section
    // 16.7). Texture: the pages of prebaked fonts.
    protected override string[] PrivateDependencies => ["Localization", "RasterCodec", "Texture"];
}

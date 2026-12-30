using Rocks.Build;
using Rocks.Build.Rules;

// Editor and cooker image import (Docs/Design/AssetSystem sections 12.2 and 12.9-12.11). PNG and JPEG share the game runtime RasterCodec
// decoder (Docs/Design/Networking/RemoteImage.ko.md); BMP, TGA, PSD, DDS and Radiance HDR (own code), TIFF (libtiff) and OpenEXR
// (OpenEXRCore) and the asset diagnostic mapping belong to this developer module.
public sealed class ImageCodec : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "ImageCodec";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core", "Texture", "AssetRuntime"];

    // TIFF uses its own libjpeg allocator binding. Keep LibTiff before its static dependencies.
    protected override string[] PrivateDependencies => ["Compression", "OpenExr", "LibTiff", "LibJpegTurbo", "Zlib", "RasterCodec"];
}

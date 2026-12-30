using Rocks.Build;
using Rocks.Build.Rules;
using Rocks.Tooling.Common;
using System.Linq;
using System.Security.Cryptography;
using System.Text;

// Open Image Denoise 2.5.1 (Apache-2.0): the denoiser of the static lighting baker (Docs/Design/Ignis sections 14.15.5 and 14.15.6). Imported
// for the CPU device and the RTLightmap filter. ThirdParty.json in the same folder pins the sources, weights, licenses and file hashes;
// Rocks.patch removes TBB and everything that makes the result depend on the CPU or the thread count.
public sealed class OpenImageDenoise : ThirdPartyModuleRules
{
    protected override string ModuleName => "OpenImageDenoise";

    // The sources include each other by the path from the library root.
    public override NativeModuleInput Configure(BuildContext context)
    {
        string library = LibraryDirectory(context, ModuleName);
        string root = library + "/oidn-2.5.1";
        NativeModuleInput module = base.Configure(context);
        return module with
        {
            ConsumerDefines = [.. module.ConsumerDefines, $"OIDN_SOURCE_HASH=\"{SourceHash(context.PathInRoot(library))}\""],
            PrivateIncludeDirectories = [context.PathInRoot(root), context.PathInRoot(root + "/devices/cpu"), context.PathInRoot(root + "/include/OpenImageDenoise")]
        };
    }

    // Hash of every imported file as the manifest pins it (patched sources and weights included). The baker stores it with the results so
    // that a changed library makes them stale.
    private static string SourceHash(string library)
    {
        var files = ThirdPartyManifest.Read(library).Files.OrderBy(file => file.Key, StringComparer.Ordinal).Select(file => $"{file.Key} {file.Value}\n");
        return Convert.ToHexStringLower(SHA256.HashData(Encoding.UTF8.GetBytes(string.Concat(files))))[..16];
    }
}

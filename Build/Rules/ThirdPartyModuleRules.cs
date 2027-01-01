using Rocks.Build;
using Rocks.Build.Rules;
using Rocks.Tooling.Common;

/// <summary>
/// Rules for pinned-version third-party library modules (counterpart of UE ThirdParty modules). Sources, defines and includes
/// are read from the library folder's <c>ThirdParty.json</c> (single source of truth). A library used by Core lives under
/// <c>Core/Source/ThirdParty</c>; one used only by the engine or tools lives under <c>Engine/Source/ThirdParty</c>
/// (<see cref="ThirdPartyManifest.ThirdPartyRoots"/>). Folder layout:
/// <code>
/// &lt;Root&gt;/&lt;Module&gt;/
///   &lt;Module&gt;.Build.cs   rule deriving from this class (states only the name)
///   ThirdParty.json      version, origin, license, per-file SHA-256, translation units, defines (checked by the third-party policy check)
///   &lt;lib&gt;-&lt;version&gt;/      release sources kept byte for byte (never modified; excluded from format and lexical checks)
///   *.c                  Rocks glue, only when needed (subject to policy checks)
/// </code>
/// Rule contract:
/// <list type="bullet">
/// <item>Third-party modules are dependencies like any other module (Docs/Design/BuildTargets section 3.5 BS3a, UE External modules): the
/// manifest include directories are public includes and its consumerDefines are consumer defines (dependents only; the library's own build
/// defines stay private).
/// Consuming modules list the library as a private dependency (engine public headers never include third-party headers; the public header
/// check catches it). Header-only (<c>kind: headers</c>) and binary (<c>kind: binary</c>, loaded at run time) libraries with include
/// directories are modules without sources. The library folder is the ModuleDirectory, so the include ownership check sees third-party
/// headers.</item>
/// <item>Always optimized (<see cref="CodeOptimization.Always"/>) so that asset decoding is not drastically slower in Debug
/// builds. CRT, configuration macros and NDEBUG follow the configuration. A manifest with <c>linkTimeOptimization: false</c> is
/// excluded from ThinLTO even in Release, and one with <c>sanitizerInstrumentation: false</c> is not instrumented even in Asan.</item>
/// <item>The rule loader runs Configure of every rule on each build, so a manifest error becomes a build error immediately.</item>
/// <item>A binary with a <c>download</c> origin (SDK files that may not be committed, e.g. the NVIDIA DLSS SDK — Docs/Design/BuildTargets
/// section 3.5, revision 45) reads its files from the user store: <c>download.includeDirectories</c> under the store directory become public
/// includes, <c>link</c> files are prebuilt libraries and <c>redist</c> files are copied next to linked executables. Only the build host's
/// files are used. If the store directory or a file is missing, the module is unavailable: a build that reaches it fails with the bootstrap
/// hint, and other builds are unaffected. A host the manifest does not list gets an empty module (consumers are platform-specific).</item>
/// <item>A binary with a <c>build</c> origin can also have <c>redist</c> files (e.g. Cef). Its headers are committed; the files under
/// <c>redist/</c> of the archive are copied next to linked executables and keep their relative path (<c>redist/Cef/x</c> becomes
/// <c>&lt;out&gt;/bin/Cef/x</c>). Missing store files make the module unavailable in the same way.</item>
/// </list>
/// Usage example (Core/Source/ThirdParty/Zstd/Zstd.Build.cs):
/// <code>
/// public sealed class Zstd : ThirdPartyModuleRules
/// {
///     protected override string ModuleName => "Zstd";
/// }
/// </code>
/// </summary>
public abstract class ThirdPartyModuleRules : ModuleRules
{
    /// <summary>Module name. Must match the library folder name.</summary>
    protected abstract string ModuleName { get; }

    /// <summary>
    /// Library folder relative to the repository root, e.g. Core/Source/ThirdParty/Zstd. It is looked up in the root list;
    /// a missing library or one present under both roots throws <see cref="FormatException"/> (a build error).
    /// </summary>
    public static string LibraryDirectory(BuildContext context, string module) => ThirdPartyManifest.FindLibrary(context.RootDirectory, module);

    public override NativeModuleInput Configure(BuildContext context)
    {
        string library = LibraryDirectory(context, ModuleName);
        ThirdPartyManifest manifest = ThirdPartyManifest.Read(context.PathInRoot(library));
        if (manifest.Binary?.Download is ThirdPartyDownload download)
        {
            return ConfigureDownload(context, library, manifest, download);
        }

        if (manifest.Kind == ThirdPartyKind.Data || manifest.Kind != ThirdPartyKind.Code && manifest.IncludeDirectories.Count == 0)
        {
            throw new FormatException($"{library}: only a code library or a header-only or binary library with include directories has a module rule " +
                $"(kind is {manifest.Kind})");
        }

        bool code = manifest.Kind == ThirdPartyKind.Code;
        // Vector width and addressing the ISPC sources need (Docs/Design/BuildTargets section 3.12, BD47a).
        IspcOptions ispc = new(manifest.IspcWidth, manifest.IspcAddressing);
        NativeModuleInput input = new()
        {
            Name = ModuleName,
            ModuleDirectory = library,
            // Objective-C units (.m) are Apple-only glue, built only for macOS and iOS.
            Sources = code ? manifest.TranslationUnits
                .Where(unit => NativePlatforms.IsApple(context.Platform) || !unit.EndsWith(".m", StringComparison.Ordinal))
                .Select(unit => context.PathInRoot($"{library}/{unit}")).ToArray() : [],
            // ISPC sources (manifest ispcUnits) are compiled with the pinned ISPC (Docs/Design/BuildTargets section 3.12).
            IspcSources = manifest.IspcUnits.Select(unit => context.PathInRoot($"{library}/{unit}")).ToArray(),
            Ispc = ispc,
            PublicIncludeDirectories = manifest.IncludeDirectories.Select(directory => context.PathInRoot($"{library}/{directory}")).ToArray(),
            // Consumer defines go to dependents only: the library sources #define some of them themselves (BS3a).
            // A library with ISPC sources also tells its consumers the ISPC identity (version, target and fixed arguments — BD50); encoders put it
            // in their nugget key. Android and iOS have no ISPC build (BD46), so no identity there either.
            ConsumerDefines = manifest.IspcUnits.Count != 0 && !NativePlatforms.IsMobile(context.Platform)
                ? [.. manifest.ConsumerDefines, IspcTools.IdentityDefine(context.Platform, context.Architecture, ispc)]
                : manifest.ConsumerDefines,
            PrivateDefines = code ? manifest.DefinesFor(context.Platform.ToString(), context.Architecture.ToString()) : [],
            // Manifest compileArguments use GCC-style spellings, which clang-cl accepts as is (ThirdPartyManifest.AllowedCompileArguments).
            // The /clang: escape is not used because build input validation rejects it.
            AdditionalCompileArguments = manifest.CompileArguments,
            Optimization = CodeOptimization.Always,
            LinkTimeOptimization = manifest.LinkTimeOptimization,
            SanitizerInstrumentation = manifest.SanitizerInstrumentation,
            // Process-wide state limits direct consumers to one module (Docs/Design/BuildTargets section 3.8, BD29).
            HasGlobalState = manifest.GlobalState,
            // RTTI only for the C++ translation units of a third-party library that needs it (ICU4C, Docs/Design/Compression.ko.md section 3.3).
            RuntimeTypeInformation = manifest.RuntimeTypeInformation,
            // Exceptions only for the C++ translation units of a library that catches all of them at its C API (Embree, Docs/Design/Ignis
            // section 14.10.2).
            Exceptions = manifest.Exceptions,
            // C23 only for the C translation units of a library that uses a C23 feature (Docs/Design/Compression.ko.md section 3.3).
            CStandard = manifest.C23 ? CLanguageStandard.C23 : CLanguageStandard.C17,
            // Third-party code has no module lifetime object, so it stays out of the module table (Docs/Design/ModuleLoader section 3.1).
            ThirdParty = true
        };
        return manifest.Binary is { Origin: ThirdPartyBinaryOrigin.Build } binary && binary.Hosts.Values.Any(HasRedist)
            ? WithRedist(context, manifest, input)
            : input;
    }

    private static bool HasRedist(ThirdPartyHost host) => host.Files.Any(file => file.Role == ThirdPartyFileRole.Redist);

    // Files of the build host are used only for a target of the same platform (an SDK for the desktop it runs on).
    private static bool IsHostPlatform(BuildContext context, string hostKey) => context.Platform switch
    {
        NativePlatform.Windows => hostKey.StartsWith("windows-", StringComparison.Ordinal),
        NativePlatform.MacOS => hostKey.StartsWith("macos-", StringComparison.Ordinal),
        _ => false
    };

    // Absolute path of the first listed file that the store lacks. Existence only: hashing runs in bootstrap (and costs every build here). A changed
    // file fails the bootstrap check, not this one.
    private static string? MissingReason(ThirdPartyManifest manifest, ThirdPartyHost host, string directory)
    {
        string? missing = host.Files.Select(file => Path.Combine(directory, file.Path)).FirstOrDefault(path => !File.Exists(path));
        return missing is null ? null : $"{manifest.Name}: {missing} is missing from the third-party store " +
            "(run the bootstrap command: Rocks.Build.Cli bootstrap --root <repository>)";
    }

    // A built binary with redist files (e.g. CEF): the headers are committed, and the files under redist/ of the published archive are copied next to
    // linked executables with their relative path.
    private static NativeModuleInput WithRedist(BuildContext context, ThirdPartyManifest manifest, NativeModuleInput input)
    {
        if (context.Platform is not (NativePlatform.Windows or NativePlatform.MacOS))
        {
            return input;
        }

        string hostKey = ThirdPartyManifest.CurrentHostKey();
        if (!IsHostPlatform(context, hostKey) || !manifest.Binary!.Hosts.TryGetValue(hostKey, out ThirdPartyHost? host))
        {
            return input with { UnavailableReason = $"{manifest.Name}: there are no {context.Platform} files for the build host {hostKey}" };
        }

        string directory = ThirdPartyStore.DirectoryOf(ThirdPartyStore.DefaultRoot(), host);
        return MissingReason(manifest, host, directory) is { } missing
            ? input with { UnavailableReason = missing }
            : input with
            {
                RedistributableFiles = host.Files.Where(file => file.Role == ThirdPartyFileRole.Redist)
                    .Select(file => Path.Combine(directory, file.Path)).ToArray(),
                RedistributableRoot = Path.Combine(directory, ThirdPartyManifest.RedistDirectory)
            };
    }

    private NativeModuleInput ConfigureDownload(BuildContext context, string library, ThirdPartyManifest manifest, ThirdPartyDownload download)
    {
        NativeModuleInput empty = new() { Name = ModuleName, ModuleDirectory = library, ThirdParty = true };
        // A target of another platform gets nothing.
        string hostKey = ThirdPartyManifest.CurrentHostKey();
        if (!IsHostPlatform(context, hostKey) || !manifest.Binary!.Hosts.TryGetValue(hostKey, out ThirdPartyHost? host))
        {
            return empty;
        }

        string directory = ThirdPartyStore.DirectoryOf(ThirdPartyStore.DefaultRoot(), host);
        if (MissingReason(manifest, host, directory) is { } missing)
        {
            return empty with { UnavailableReason = missing };
        }

        return empty with
        {
            PublicIncludeDirectories = download.IncludeDirectories.Select(include => Path.Combine(directory, include)).ToArray(),
            // A link file pinned to a C runtime (runtimeLibrary) is linked only by the matching configuration (Debug uses /MDd).
            PrebuiltLibraries = host.Files.Where(file => file.Role == ThirdPartyFileRole.Link &&
                    (file.DebugRuntime is null || file.DebugRuntime == (context.Configuration == NativeConfiguration.Debug)))
                .Select(file => Path.Combine(directory, file.Path)).ToArray(),
            RedistributableFiles = host.Files.Where(file => file.Role == ThirdPartyFileRole.Redist)
                .Select(file => Path.Combine(directory, file.Path)).ToArray(),
            Optimization = CodeOptimization.Always
        };
    }
}

using Rocks.Build;
using Rocks.Build.Rules;

// Metal graphics backend (macOS on Apple silicon, Docs/Design/MacPlatform.ko.md MD7). Device creation returns Unsupported on
// other platforms. The implementation is Objective-C++ (.mm, manual reference counting — MD4).
public sealed class MetalGraphics : EngineModuleRules
{
    protected override string ModuleName => "MetalGraphics";

    // Unity build: Objective-C++ sources never join a unity batch; the platform-neutral entry point does.
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Graphics"];

    // Not used by the public headers, so dependents do not see them (Docs/Design/BuildTargets section 3.5 BS3b).
    // PlatformWindow runs the CAMetalLayer setup on the Cocoa main thread (RunOnMainThread).
    protected override string[] PrivateDependencies => ["ModuleLoader", "PlatformWindow"];

    public override NativeModuleInput Configure(BuildContext context)
    {
        string backend = $"{ModuleDirectory}/Private";
        bool mac = context.Platform == NativePlatform.MacOS;
        return new()
        {
            Name = ModuleName,
            ModuleDirectory = ModuleDirectory,
            Unity = UnityFor(context),
            UnityExclude = UnityExclude(context),
            // The entry point (Private/<Module>Module.cpp) is built on every platform.
            Sources = [ModuleEntrySource(context), .. context.Sources(mac ? $"{backend}/Mac" : $"{backend}/Unsupported")],
            PublicIncludeDirectories = [context.PathInRoot($"{ModuleDirectory}/Public")],
            PublicDependencies = PublicDependencies,
            PrivateDependencies = PrivateDependencies,
            // Shaders arrive cooked (metallib from the shader library, ShaderSystem METAL_SM5). MSL source is
            // compiled at run time only as a fallback (newLibraryWithSource) when no metallib is supplied.
            Frameworks = mac ? ["Metal", "QuartzCore", "Foundation", "AppKit"] : []
        };
    }
}

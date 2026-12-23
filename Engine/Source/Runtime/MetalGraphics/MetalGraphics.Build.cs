using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Metal graphics backend (macOS on Apple silicon, Docs/Design/MacPlatform.ko.md MD7; iOS, Docs/Design/IosPlatform.ko.md section 7).
// Device creation returns Unsupported on other platforms. The implementation is Objective-C++ (.mm, manual reference counting — MD4):
// Private/Apple holds the device, resources, frames and uploads shared by macOS and iOS; Private/Mac (NSView) and Private/IOS (UIView)
// only connect the window view to its CAMetalLayer.
public sealed class MetalGraphics : EngineModuleRules
{
    protected override string ModuleName => "MetalGraphics";

    // Dedicated servers create no graphics device (Docs/Design/BuildTargets section 3.7).
    protected override ModuleType ModuleType => ModuleType.ClientOnly;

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
        bool ios = context.Platform == NativePlatform.IOS;
        return new()
        {
            Name = ModuleName,
            Type = ModuleType,
            ModuleDirectory = ModuleDirectory,
            Unity = UnityFor(context),
            UnityExclude = UnityExclude(context),
            // The entry point (Private/<Module>Module.cpp) is built on every platform.
            Sources = [ModuleEntrySource(context), .. (mac ? [.. context.Sources($"{backend}/Apple"), .. context.Sources($"{backend}/Mac")]
                : ios ? [.. context.Sources($"{backend}/Apple"), .. context.Sources($"{backend}/IOS")]
                : context.Sources($"{backend}/Unsupported"))],
            PublicIncludeDirectories = [context.PathInRoot($"{ModuleDirectory}/Public")],
            PublicDependencies = PublicDependencies,
            PrivateDependencies = PrivateDependencies,
            // Shaders arrive cooked (metallib from the shader library, ShaderSystem METAL_SM5). MSL source is
            // compiled at run time only as a fallback (newLibraryWithSource) when no metallib is supplied.
            Frameworks = mac ? ["Metal", "QuartzCore", "Foundation", "CoreGraphics", "AppKit"] : ios ? ["Metal", "QuartzCore", "Foundation", "CoreGraphics", "UIKit"] : []
        };
    }
}

using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// OpenGL ES 3.2 graphics backend (ShaderSystem P11, Docs/Design/OpenGLESGraphics.ko.md). Private/Common holds the
// device on the ES 3.2 core API only; Private/<Platform> holds the platform layer: Win64 is the GLES31_PC preview over
// WGL (ES profile or desktop core context), Android is EGL. Other platforms build Private/Unsupported and device
// creation is Unsupported.
public sealed class OpenGLGraphics : EngineModuleRules
{
    protected override string ModuleName => "OpenGLGraphics";

    // Dedicated servers create no graphics device (Docs/Design/BuildTargets section 3.7).
    protected override ModuleType ModuleType => ModuleType.ClientOnly;

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Graphics"];

    // The module lifecycle object registers the device factory in the host service (Docs/Design/RocksStrata section 16.12).
    protected override string[] PrivateDependencies => ["ModuleLoader"];

    public override NativeModuleInput Configure(BuildContext context)
    {
        string backend = $"{ModuleDirectory}/Private";
        return new()
        {
            Name = ModuleName,
            Type = ModuleType,
            ModuleDirectory = ModuleDirectory,
            // The unity batch of this module is verified on Windows only (the Android sources are built by no target whose compile
            // database the development host can produce yet).
            Unity = context.Platform == NativePlatform.Windows ? UnityFor(context) : UnityMode.Off,
            UnityExclude = UnityExclude(context),
            // The entry point (Private/OpenGLGraphicsModule.cpp) is built on every platform.
            Sources =
            [
                ModuleEntrySource(context),
                .. context.Platform switch
                {
                    NativePlatform.Windows => context.Sources($"{backend}/Win64", $"{backend}/Common"),
                    NativePlatform.Android => context.Sources($"{backend}/Android", $"{backend}/Common"),
                    _ => context.Sources($"{backend}/Unsupported")
                }
            ],
            PublicIncludeDirectories = [context.PathInRoot($"{ModuleDirectory}/Public")],
            PublicDependencies = PublicDependencies,
            PrivateDependencies = PrivateDependencies,
            // Windows: WGL and the GL 1.0/1.1 entry points come from opengl32; every other GL function is obtained at
            // run time with wglGetProcAddress. Android: EGL and GLESv3 are NDK system libraries; GL functions are
            // obtained with eglGetProcAddress (dlsym fallback).
            SystemLibraries = context.Platform switch
            {
                NativePlatform.Windows => ["opengl32", "gdi32", "user32"],
                NativePlatform.Android => ["EGL", "GLESv3"],
                _ => []
            }
        };
    }
}

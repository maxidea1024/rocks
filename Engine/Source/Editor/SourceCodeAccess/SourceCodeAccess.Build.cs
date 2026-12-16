using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Source code editor launching for the editor (Docs/Design/ScriptRuntime/36-EI6f4.ko.md section 32.122 d1-D2, UE Developer/SourceCodeAccess and
// the VisualStudioCodeSourceCodeAccess plugin): finds Visual Studio Code, starts it detached and opens files with the system default app. The
// shell's SourceCodeAccess service picks the editor from the settings and calls it. Private/Common is platform neutral (the registry command
// parse, the detached launch and the default app open through PlatformBase); Windows finds Visual Studio Code in Private/Win64 (registry),
// other platforms use Private/Unsupported until their lookup exists (macOS bundle identifier, Linux once the platform layer has it).
public sealed class SourceCodeAccess : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "SourceCodeAccess";

    // Nothing to start; loaded with the shell module that depends on it (Docs/Design/ModuleLoader MD6).
    protected override LoadingPhase LoadingPhase => LoadingPhase.Default;

    protected override string[] PublicDependencies => ["Core"];

    public override NativeModuleInput Configure(BuildContext context)
    {
        string backend = $"{ModuleDirectory}/Private";
        bool windows = context.Platform == NativePlatform.Windows;
        NativeModuleInput input = base.Configure(context);
        return input with
        {
            Sources = [ModuleEntrySource(context), .. context.Sources($"{backend}/Common", windows ? $"{backend}/Win64" : $"{backend}/Unsupported")],
            // advapi32 reads the Visual Studio Code open command from the registry (RegGetValueW).
            SystemLibraries = windows ? ["advapi32"] : []
        };
    }
}

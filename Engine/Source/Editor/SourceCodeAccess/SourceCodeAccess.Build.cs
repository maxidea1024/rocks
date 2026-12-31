using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Source code editor launching for the editor (Docs/Design/ScriptRuntime/36-EI6f4.ko.md sections 32.122 d1-D2 and 32.125 d2-D1, UE
// Developer/SourceCodeAccess and the VisualStudioCodeSourceCodeAccess and VisualStudioSourceCodeAccess plugins): finds Visual Studio Code and
// Visual Studio, starts them detached, opens files in a running Visual Studio through its automation object (DTE) and opens files with the
// system default app. The shell's SourceCodeAccess service picks the editor from the settings and calls it. Private/Common is platform
// neutral (the source file check, the registry command and vswhere output parse, the detached launch and the default app open through
// PlatformBase); Windows finds the editors and calls Visual Studio in Private/Win64, other platforms use Private/Unsupported until their
// lookup exists (macOS bundle identifier, Linux once the platform layer has it).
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
        bool mac = context.Platform == NativePlatform.MacOS;
        string platformDirectory = windows ? "Win64" : mac ? "Mac" : "Unsupported";
        NativeModuleInput input = base.Configure(context);
        return input with
        {
            Sources = [ModuleEntrySource(context), .. context.Sources($"{backend}/Common", $"{backend}/{platformDirectory}")],
            // advapi32 reads the Visual Studio Code open command from the registry (RegGetValueW). ole32 and oleaut32 call a running Visual
            // Studio (running object table, IDispatch, BSTR and VARIANT); shell32 finds the vswhere folder (SHGetKnownFolderPath).
            SystemLibraries = windows ? ["advapi32", "ole32", "oleaut32", "shell32"] : [],
            // Cocoa finds the Visual Studio Code application by its bundle identifier (NSWorkspace).
            Frameworks = mac ? ["Cocoa"] : []
        };
    }
}

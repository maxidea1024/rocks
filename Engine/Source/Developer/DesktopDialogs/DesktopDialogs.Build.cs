using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// OS desktop dialogs for editor tools (Docs/Design/RocksStrata sections 23 STD55 and 27 STD97): the open file dialog that the Asset Browser
// Import button shows, the save file dialog and the folder picker. Not a runtime module - games never open it. Private/Common is platform
// neutral (filter strings, argument checks); Windows uses Private/Win64 (IFileOpenDialog, IFileSaveDialog, FOS_PICKFOLDERS), other
// platforms Private/Unsupported until their dialogs exist (macOS NSOpenPanel/NSSavePanel and the Linux portal are follow-up work).
public sealed class DesktopDialogs : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "DesktopDialogs";

    // Nothing to start; the phase only has to be no earlier than PlatformWindow's (Docs/Design/ModuleLoader MD6).
    protected override LoadingPhase LoadingPhase => LoadingPhase.Default;

    // PlatformWindow: the parent window OS handle (NativeWindowHandle) in the public arguments.
    protected override string[] PublicDependencies => ["Core", "PlatformWindow"];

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
            // ole32 and uuid create the dialog through COM (CoCreateInstance, CLSID_FileOpenDialog); shell32 turns the start folder into a
            // shell item (SHCreateItemFromParsingName).
            SystemLibraries = windows ? ["ole32", "uuid", "shell32"] : [],
            // Cocoa holds NSOpenPanel and NSSavePanel; UniformTypeIdentifiers turns filter extensions into content types.
            Frameworks = mac ? ["Cocoa", "UniformTypeIdentifiers"] : []
        };
    }
}

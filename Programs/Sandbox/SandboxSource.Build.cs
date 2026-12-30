using Rocks.Build;
using Rocks.Build.Rules;

// Sandbox built with editor data for the editor asset source mode (--editor-source=<project>, Docs/Design/RocksStrata/
// 39-EditorAssetSourceHost.ko.md STD217). The sources and every other option are the Sandbox module's (SandboxProgram.Create); this module adds
// EditorAssetSourceHost, whose cook modules read EditorOnly data, so only the SandboxSource Program target (WithEditorData) builds it.
public sealed class SandboxSourceProgram : ModuleRules
{
    public override NativeModuleInput Configure(BuildContext context)
    {
        return SandboxProgram.Create(context, sourceTarget: true);
    }
}

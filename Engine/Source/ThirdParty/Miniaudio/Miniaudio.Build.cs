using Rocks.Build;
using Rocks.Build.Rules;

// miniaudio builds from one glue unit per platform: MiniaudioGlue.m (Objective-C) on iOS, where the AVAudioSession backend is
// Objective-C, and MiniaudioGlue.c everywhere else (Docs/Design/IosPlatform.ko.md section 6).
public sealed class Miniaudio : ThirdPartyModuleRules
{
    protected override string ModuleName => "Miniaudio";

    public override NativeModuleInput Configure(BuildContext context)
    {
        NativeModuleInput input = base.Configure(context);
        string excluded = context.Platform == NativePlatform.IOS ? "/MiniaudioGlue.c" : "/MiniaudioGlue.m";
        return input with
        {
            Sources = input.Sources.Where(source => !source.Replace('\\', '/').EndsWith(excluded, StringComparison.Ordinal)).ToArray()
        };
    }
}

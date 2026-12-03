using Rocks.Build;
using Rocks.Build.Rules;

// curl 8.23.0. The initial backend uses the Windows x64 Schannel configuration; other platforms are not enabled yet.
public sealed class LibCurl : ThirdPartyModuleRules
{
    protected override string ModuleName => "LibCurl";

    public override NativeModuleInput Configure(BuildContext context)
    {
        NativeModuleInput input = base.Configure(context);
        if (context.Platform != NativePlatform.Windows || context.Architecture != NativeArchitecture.X64)
        {
            return input with { Sources = [] };
        }

        string source = $"{input.ModuleDirectory}/curl-8.23.0";
        return input with
        {
            PrivateIncludeDirectories = [context.PathInRoot($"{source}/lib"), context.PathInRoot($"{source}/rocks/Win64")],
            SystemLibraries = ["bcrypt", "advapi32", "crypt32", "secur32", "ws2_32", "iphlpapi"]
        };
    }
}

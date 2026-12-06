using Rocks.Build;
using Rocks.Build.Rules;

// Mbed TLS 4.1.2 (with the bundled TF-PSA-Crypto). It is the TLS backend of libcurl on macOS, iOS and Android; Windows uses Schannel, so
// other platforms compile nothing.
public sealed class MbedTls : ThirdPartyModuleRules
{
    protected override string ModuleName => "MbedTls";

    public override NativeModuleInput Configure(BuildContext context)
    {
        NativeModuleInput input = base.Configure(context);
        if (context.Platform is not (NativePlatform.MacOS or NativePlatform.IOS or NativePlatform.Android))
        {
            return input with { Sources = [] };
        }

        string source = $"{input.ModuleDirectory}/mbedtls-4.1.2";
        string crypto = $"{source}/tf-psa-crypto";
        return input with
        {
            PrivateIncludeDirectories =
            [
                context.PathInRoot($"{source}/library"), context.PathInRoot($"{crypto}/core"), context.PathInRoot($"{crypto}/dispatch"),
                context.PathInRoot($"{crypto}/extras"), context.PathInRoot($"{crypto}/platform"), context.PathInRoot($"{crypto}/utilities"),
                context.PathInRoot($"{crypto}/drivers/builtin/src")
            ]
        };
    }
}

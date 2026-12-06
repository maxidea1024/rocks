using Rocks.Build;
using Rocks.Build.Rules;

// curl 8.23.0. Windows x64 uses the Schannel configuration (rocks/Win64); macOS, iOS and Android use the POSIX configuration
// (rocks/Posix) with Mbed TLS. Other targets compile nothing.
public sealed class LibCurl : ThirdPartyModuleRules
{
    protected override string ModuleName => "LibCurl";

    public override NativeModuleInput Configure(BuildContext context)
    {
        NativeModuleInput input = base.Configure(context);
        string source = $"{input.ModuleDirectory}/curl-8.23.0";
        if (context.Platform == NativePlatform.Windows && context.Architecture == NativeArchitecture.X64)
        {
            return input with
            {
                PrivateIncludeDirectories = [context.PathInRoot($"{source}/lib"), context.PathInRoot($"{source}/rocks/Win64")],
                SystemLibraries = ["bcrypt", "advapi32", "crypt32", "secur32", "ws2_32", "iphlpapi"]
            };
        }

        if (context.Platform is NativePlatform.MacOS or NativePlatform.IOS or NativePlatform.Android)
        {
            return input with
            {
                PrivateIncludeDirectories = [context.PathInRoot($"{source}/lib"), context.PathInRoot($"{source}/rocks/Posix")],
                PrivateDependencies = ["MbedTls"],
                // lib/macos.c calls SCDynamicStoreCopyProxies once at curl_global_init (the getaddrinfo proxy-lookup workaround, macOS only).
                Frameworks = context.Platform == NativePlatform.MacOS ? ["CoreFoundation", "SystemConfiguration"] : []
            };
        }

        return input with { Sources = [] };
    }
}

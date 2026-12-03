using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

namespace Rocks.Build.IntegrationTests;

internal static class ModuleRuleValidationTests
{
    internal static void Run()
    {
        string root = Path.GetFullPath(".");
        var context = new BuildContext(root, Path.Combine(root, "out"), NativePlatform.Windows, NativeArchitecture.X64,
            NativeConfiguration.Debug);
        var platform = (IModuleRuleValidation)new global::PlatformBase();
        var valid = new NativeModuleInput { Name = "PlatformBase", ModuleDirectory = "Core/Source/Runtime/PlatformBase", Type = ModuleType.Runtime };
        platform.ValidateModuleInput(context, valid);

        foreach (NativeModuleInput invalid in new[]
        {
            valid with { Name = "Other" },
            valid with { ModuleDirectory = null },
            valid with { ModuleDirectory = "Core/Source/Runtime/Other" },
            valid with { ModuleDirectory = "Core/Source/Runtime/Other/../PlatformBase" },
            valid with { ModuleDirectory = Path.Combine(root, "Core/Source/Runtime/PlatformBase") },
            valid with { Type = ModuleType.Developer },
            valid with { ThirdParty = true }
        })
        {
            bool rejected = false;
            try
            {
                platform.ValidateModuleInput(context, invalid);
            }
            catch (InvalidOperationException)
            {
                rejected = true;
            }

            Require(rejected, "inconsistent module input was accepted: " + invalid);
        }

        var nested = (IModuleRuleValidation)new global::HttpRequest();
        nested.ValidateModuleInput(context, new() { Name = "HttpRequest", ModuleDirectory = "Engine/Source/Runtime/Networking/HttpRequest" });

        var splashRules = new global::SplashScreen();
        NativeModuleInput splash = splashRules.Configure(context);
        ((IModuleRuleValidation)splashRules).ValidateModuleInput(context, splash);
        Require(splash.Type == ModuleType.ClientOnly, "SplashScreen must preserve its declared ClientOnly type");
        foreach (TargetType type in new[] { TargetType.Game, TargetType.Client, TargetType.Program })
        {
            Require(ModuleTypeRules.Allows(new TargetKind(type), NativeConfiguration.Release, ModuleType.ClientOnly),
                $"ClientOnly must be available to {type}");
        }

        Require(!ModuleTypeRules.Allows(new TargetKind(TargetType.Server), NativeConfiguration.Release, ModuleType.ClientOnly),
            "ClientOnly must be excluded from Server");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}

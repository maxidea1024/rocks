using System.Globalization;
using System.Security;
using System.Text;
using Rocks.Build;
using Rocks.Tooling.Common;

namespace Rocks.Build.Cli;

/// <summary>
/// iOS 앱 번들 조립이다(Docs/Design/IosPlatform.ko.md 9절). Xcode 프로젝트 없이 만든다: <c>bin/&lt;Program&gt;.app/</c>에 실행 파일·
/// <c>Info.plist</c>·<c>PkgInfo</c>·자료 폴더를 넣고 서명한다.
/// <list type="bullet">
/// <item>시뮬레이터: ad-hoc 서명(<c>codesign --sign -</c>)이다.</item>
/// <item>기기: <c>ROCKS_IOS_SIGNING_IDENTITY</c>(Apple Development 인증서)와 <c>ROCKS_IOS_PROVISIONING_PROFILE</c>(<c>.mobileprovision</c>)로
/// 서명한다. 프로필을 <c>embedded.mobileprovision</c>으로 넣고 entitlements는 프로필에서 만든다(Release가 아니면 <c>get-task-allow</c>).</item>
/// </list>
/// </summary>
internal static class IosPackager
{
    public const string SigningIdentityVariable = "ROCKS_IOS_SIGNING_IDENTITY";
    public const string ProvisioningProfileVariable = "ROCKS_IOS_PROVISIONING_PROFILE";

    // 도구 실행 상한이다(멈춘 도구를 끊는 장치다).
    private static readonly TimeSpan ToolTimeout = TimeSpan.FromMinutes(5);

    /// <summary>
    /// 링크된 <paramref name="executable"/>을 <c>bin/&lt;module&gt;.app</c>으로 묶고 서명해 번들 경로를 돌려준다. 기기 서명 설정이 없으면
    /// 설정 방법을 담은 <see cref="InvalidOperationException"/>이다. <paramref name="notices"/>는 번들 루트에 넣을 서드파티 고지 파일이다
    /// (없으면 null).
    /// </summary>
    public static async Task<string> PackageAsync(string root, NativeModuleInput module, string executable, NativeToolchain toolchain,
        NativeConfiguration configuration, EngineVersion version, string? notices, CancellationToken cancellationToken)
    {
        IosPackage package = module.IosPackage ?? throw new ArgumentException($"Module {module.Name} has no IosPackage.");
        string? identity = null;
        string? profile = null;
        if (!toolchain.Simulator)
        {
            identity = Environment.GetEnvironmentVariable(SigningIdentityVariable);
            profile = Environment.GetEnvironmentVariable(ProvisioningProfileVariable);
            if (string.IsNullOrWhiteSpace(identity) || string.IsNullOrWhiteSpace(profile) || !File.Exists(profile))
            {
                throw new InvalidOperationException(
                    $"iOS device bundles need code signing: set {SigningIdentityVariable} to an Apple Development certificate name " +
                    $"(security find-identity -v -p codesigning) and {ProvisioningProfileVariable} to a .mobileprovision file that " +
                    $"covers {package.BundleIdentifier}. Simulator builds (--ios-sdk simulator) need neither.");
            }
        }

        string bundle = Path.Combine(Path.GetDirectoryName(executable)!, IosPackage.BundleDirectoryName(module.Name));
        // 앞 번들의 남은 파일(지운 자료, 다른 서명)을 남기지 않는다.
        if (Directory.Exists(bundle))
        {
            Directory.Delete(bundle, recursive: true);
        }

        Directory.CreateDirectory(bundle);
        File.Copy(executable, Path.Combine(bundle, module.Name));
        File.WriteAllText(Path.Combine(bundle, "Info.plist"), InfoPlist(package, module.Name, toolchain.Simulator, version),
            new UTF8Encoding(false));
        File.WriteAllText(Path.Combine(bundle, "PkgInfo"), "APPL????", Encoding.ASCII);
        if (notices is not null)
        {
            File.Copy(notices, Path.Combine(bundle, ThirdPartyNotices.FileName));
        }

        PackageTextFiles.WriteIos(bundle, Path.Combine(root, "Engine", "Content", "Localization"), LocalizedTexts(package));
        if (package.ResourcesDirectory is string resources && Directory.Exists(resources))
        {
            CopyTree(resources, bundle);
        }

        // 저장소 상대 폴더다(번들은 저장소 루트를 흉내 낸다 — 엔진 폴더 기준 개발 자료).
        foreach (string directory in package.RepositoryDirectories ?? [])
        {
            string source = Path.Combine(root, directory);
            if (!Directory.Exists(source))
            {
                throw new InvalidOperationException($"iOS bundle content directory does not exist: {source}");
            }

            CopyTree(source, Path.Combine(bundle, directory));
        }

        // 엔진 설정과 엔진 쿠킹 결과다. 실행 파일 위에서 Engine/Config를 찾으므로 번들의 Engine/가 엔진 폴더가 된다.
        if (package.EngineContent)
        {
            string cookProfile = toolchain.Simulator ? "IOSSimulator" : "IOS";
            string cooked = Path.Combine(root, "Engine", "Saved", "Cooked", cookProfile);
            CopyTree(Path.Combine(root, "Engine", "Config"), Path.Combine(bundle, "Engine", "Config"));
            if (File.Exists(Path.Combine(cooked, "CookedManifest.rman")))
            {
                CopyTree(cooked, Path.Combine(bundle, "Engine", "Saved", "Cooked", cookProfile));
            }
            else
            {
                Console.WriteLine($"warning: no engine cook for {cookProfile}; the app has no engine shaders. Cook on this Mac with " +
                    $"RocksCommandlet asset-cook --engine --profile={cookProfile} (Docs/Design/IosPlatform.ko.md section 7.3).");
            }
        }

        var sign = new List<string> { "--force", "--timestamp=none", "--generate-entitlement-der" };
        if (toolchain.Simulator)
        {
            sign.AddRange(["--sign", "-"]);
        }
        else
        {
            File.Copy(profile!, Path.Combine(bundle, "embedded.mobileprovision"));
            string entitlements = Path.Combine(Path.GetDirectoryName(executable)!, module.Name + ".entitlements");
            await WriteEntitlementsAsync(profile!, entitlements, configuration != NativeConfiguration.Release, toolchain.Environment,
                cancellationToken);
            sign.AddRange(["--sign", identity!, "--entitlements", entitlements]);
        }

        sign.Add(bundle);
        await RunAsync("codesign", sign, toolchain.Environment, cancellationToken);
        return bundle;
    }

    // 언어마다 바뀌는 Info.plist 키와 문구다(Docs/Design/Localization 6.6절).
    internal static IReadOnlyList<(string Name, PackageText Text)> LocalizedTexts(IosPackage package)
    {
        var texts = new List<(string Name, PackageText Text)>();
        if (package.DisplayName is { } displayName)
        {
            texts.Add(("CFBundleDisplayName", displayName));
        }

        if (package.MicrophoneUsageDescription is { } microphone)
        {
            texts.Add(("NSMicrophoneUsageDescription", microphone));
        }

        return texts;
    }

    /// <summary>번들의 <c>Info.plist</c>다(9절 값 표). 시험에서도 부른다.</summary>
    public static string InfoPlist(IosPackage package, string executable, bool simulator, EngineVersion version)
    {
        string shortVersion = string.Create(CultureInfo.InvariantCulture, $"{version.Major}.{version.Minor}.{version.Patch}");
        var plist = new StringBuilder();
        plist.Append("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
        plist.Append("<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n");
        plist.Append("<plist version=\"1.0\">\n<dict>\n");
        String(plist, "CFBundleDevelopmentRegion", "en");
        String(plist, "CFBundleExecutable", executable);
        String(plist, "CFBundleIdentifier", package.BundleIdentifier);
        String(plist, "CFBundleInfoDictionaryVersion", "6.0");
        String(plist, "CFBundleName", executable);
        String(plist, "CFBundleDisplayName", package.DisplayName is { } displayName ? PackageTextFiles.SourceValue(displayName) : executable);
        String(plist, "CFBundlePackageType", "APPL");
        String(plist, "CFBundleShortVersionString", shortVersion);
        String(plist, "CFBundleVersion", shortVersion);
        Key(plist, "CFBundleSupportedPlatforms");
        plist.Append("<array>\n");
        Value(plist, simulator ? "iPhoneSimulator" : "iPhoneOS");
        plist.Append("</array>\n");
        String(plist, "MinimumOSVersion", NativeToolchains.IosDeploymentTarget);
        // 마이크 권한 창 문구다(Docs/Design/AudioSystem 3.57.45.7절). 없으면 넣지 않는다.
        if (package.MicrophoneUsageDescription is { } microphone)
        {
            String(plist, "NSMicrophoneUsageDescription", PackageTextFiles.SourceValue(microphone));
        }

        Key(plist, "UIDeviceFamily");
        plist.Append("<array>\n<integer>1</integer>\n<integer>2</integer>\n</array>\n");
        Key(plist, "UIRequiredDeviceCapabilities");
        plist.Append("<array>\n");
        Value(plist, "arm64");
        Value(plist, "metal");
        plist.Append("</array>\n");
        Key(plist, "UILaunchScreen");
        plist.Append("<dict/>\n");
        // scene 하나를 RocksSceneDelegate가 받는다(ND11 — PlatformWindow Private/IOS/IOSMainThread.mm).
        Key(plist, "UIApplicationSceneManifest");
        plist.Append("<dict>\n");
        Key(plist, "UIApplicationSupportsMultipleScenes");
        plist.Append("<false/>\n");
        Key(plist, "UISceneConfigurations");
        plist.Append("<dict>\n");
        Key(plist, "UIWindowSceneSessionRoleApplication");
        plist.Append("<array>\n<dict>\n");
        String(plist, "UISceneConfigurationName", "Default");
        String(plist, "UISceneDelegateClassName", "RocksSceneDelegate");
        plist.Append("</dict>\n</array>\n</dict>\n</dict>\n");
        string[] orientations = ["UIInterfaceOrientationPortrait", "UIInterfaceOrientationPortraitUpsideDown",
            "UIInterfaceOrientationLandscapeLeft", "UIInterfaceOrientationLandscapeRight"];
        foreach (string key in new[] { "UISupportedInterfaceOrientations", "UISupportedInterfaceOrientations~ipad" })
        {
            Key(plist, key);
            plist.Append("<array>\n");
            foreach (string orientation in orientations)
            {
                Value(plist, orientation);
            }

            plist.Append("</array>\n");
        }

        Key(plist, "UIStatusBarHidden");
        plist.Append("<true/>\n");
        Key(plist, "UIRequiresFullScreen");
        plist.Append("<true/>\n");
        plist.Append("</dict>\n</plist>\n");
        return plist.ToString();
    }

    // 프로필(CMS 서명된 plist)의 Entitlements를 꺼내 쓴다. get-task-allow는 디버거 연결 허용이다(Release가 아니면 켠다).
    private static async Task WriteEntitlementsAsync(string profile, string destination, bool debuggable,
        IReadOnlyDictionary<string, string?> environment, CancellationToken cancellationToken)
    {
        string decoded = destination + ".profile.plist";
        await RunAsync("security", ["cms", "-D", "-i", profile, "-o", decoded], environment, cancellationToken);
        File.Delete(destination);
        await RunAsync("plutil", ["-extract", "Entitlements", "xml1", "-o", destination, decoded], environment, cancellationToken);
        await RunAsync("plutil", ["-replace", "get-task-allow", "-bool", debuggable ? "YES" : "NO", destination], environment,
            cancellationToken);
    }

    // 폴더 아래 파일을 같은 상대 경로로 복사한다. 쿠커의 작업 폴더(.staging 등 점으로 시작하는 항목)는 넣지 않는다.
    private static void CopyTree(string source, string destination)
    {
        foreach (string file in Directory.GetFiles(source, "*", SearchOption.AllDirectories).Order(StringComparer.Ordinal))
        {
            string relative = Path.GetRelativePath(source, file);
            if (relative.Split(Path.DirectorySeparatorChar).Any(part => part.StartsWith('.')))
            {
                continue;
            }

            string target = Path.Combine(destination, relative);
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            File.Copy(file, target);
        }
    }

    private static void Key(StringBuilder plist, string key) => plist.Append("<key>").Append(SecurityElement.Escape(key)).Append("</key>\n");

    private static void Value(StringBuilder plist, string value) =>
        plist.Append("<string>").Append(SecurityElement.Escape(value)).Append("</string>\n");

    private static void String(StringBuilder plist, string key, string value)
    {
        Key(plist, key);
        Value(plist, value);
    }

    private static async Task RunAsync(string tool, IReadOnlyList<string> arguments, IReadOnlyDictionary<string, string?> environment,
        CancellationToken cancellationToken)
    {
        var run = await ProcessRunner.RunAsync(new(tool, arguments, Directory.GetCurrentDirectory(), environment, Timeout: ToolTimeout),
            cancellationToken);
        if (run.ExitCode != 0)
        {
            throw new InvalidOperationException($"{tool} failed ({run.ExitCode}): {run.StdErr}{run.StdOut}");
        }
    }
}

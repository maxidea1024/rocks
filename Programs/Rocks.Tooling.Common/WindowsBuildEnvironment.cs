using System.Globalization;
using Microsoft.Win32;

namespace Rocks.Tooling.Common;

/// <summary>
/// 레지스트리 문자열 값 하나를 읽는다. key는 <c>HKLM\SOFTWARE\...</c>나 <c>HKCU\SOFTWARE\...</c>이고, 키나 값이 없으면 null이다.
/// 실제 구현은 <see cref="WindowsBuildEnvironment.ReadRegistry"/>이고 시험은 가짜를 넘긴다.
/// </summary>
public delegate string? WindowsRegistryReader(string key, string name);

/// <summary>
/// x64 Windows용 Visual Studio C++ 빌드 환경이다(Docs/Design/WindowsBuildEnvironment.ko.md). <c>VsDevCmd.bat</c>을 실행하지 않고 설치 폴더와
/// 레지스트리를 읽어 만든다. 그 스크립트는 작은 프로세스를 차례로 띄워, 바쁜 PC에서 몇 분씩 걸렸다.
/// <para>
/// 값은 그 스크립트가 주는 것과 글자까지 같다. <c>INCLUDE</c> 등이 증분 key에 들어가므로 철자(<c>10\\include</c>처럼 겹친 구분자 포함)를 바꾸면
/// 모든 출력이 한 번 전부 다시 컴파일된다.
/// </para>
/// <para>사용 예: <c>WindowsBuildEnvironment.Create(installation, null, WindowsBuildEnvironment.ReadRegistry).Variables["INCLUDE"]</c>.</para>
/// </summary>
public sealed class WindowsBuildEnvironment
{
    // 32비트 보기를 먼저 보는 순서다(winsdk.bat, netfxsdk.bat).
    private static readonly string[] SdkRegistryRoots =
        [@"HKLM\SOFTWARE\Wow6432Node\", @"HKCU\SOFTWARE\Wow6432Node\", @"HKLM\SOFTWARE\", @"HKCU\SOFTWARE\"];

    // 64비트 보기를 먼저 보는 순서다(dotnet.bat).
    private static readonly string[] FrameworkRegistryRoots =
        [@"HKLM\SOFTWARE\", @"HKCU\SOFTWARE\", @"HKLM\SOFTWARE\Wow6432Node\", @"HKCU\SOFTWARE\Wow6432Node\"];

    private static readonly string[] FrameworkSdkVersions = ["4.8.1", "4.8", "4.7.2", "4.7.1", "4.7", "4.6.2", "4.6.1", "4.6"];

    // 기본 도구 모음 버전을 적은 파일의 이름은 이 앞뒤 사이에 도구 모음 번호(v145)가 들거나 아무것도 없다.
    private const string ToolsetFilePrefix = "Microsoft.VCToolsVersion.";

    private const string ToolsetFileSuffix = "default.txt";

    private WindowsBuildEnvironment(IReadOnlyDictionary<string, string> variables, IReadOnlyList<string> executableDirectories)
    {
        Variables = variables;
        ExecutableDirectories = executableDirectories;
    }

    /// <summary>
    /// <see cref="NativeEnvironment.WindowsKeyedVariables"/>에서 <c>SOURCE_DATE_EPOCH</c>을 뺀 전부다. 이름은 그 목록의 철자다.
    /// </summary>
    public IReadOnlyDictionary<string, string> Variables { get; }

    /// <summary><c>PATH</c> 앞에 이 순서로 더할 폴더다(도구 모음과 Windows SDK의 실행 파일). 있는 폴더만 담는다.</summary>
    public IReadOnlyList<string> ExecutableDirectories { get; }

    /// <summary>
    /// installation(Visual Studio나 Build Tools의 설치 폴더)의 환경을 만든다. toolset은 고를 MSVC 도구 모음이다(<c>14.44</c>면 가장 높은
    /// <c>14.44.*</c>, <c>14.44.35207</c>이면 그것만, null이면 설치의 기본). 필요한 폴더나 파일이 없으면 무엇을 어디서 찾았는지 적은
    /// InvalidOperationException이다. 프로세스를 띄우지 않고 결과를 저장하지 않는다.
    /// </summary>
    public static WindowsBuildEnvironment Create(string installation, string? toolset, WindowsRegistryReader registry)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(installation);
        ArgumentNullException.ThrowIfNull(registry);
        string studio = WithSeparator(installation);
        string cpp = studio + @"VC\";
        string toolsVersion = toolset is null ? DefaultToolset(cpp) : PinnedToolset(cpp, toolset);
        string tools = cpp + @"Tools\MSVC\" + toolsVersion + @"\";
        (string sdk, string sdkVersion) = FindSdk(registry);
        (string runtime, string runtimeVersion) = FindRuntime(registry);
        string? frameworkSdk = FindFrameworkSdk(registry);

        // 겹친 구분자는 winsdk.bat의 철자다(폴더 값이 \로 끝나는데 다시 \를 붙인다).
        string sdkInclude = sdk + @"\include\" + sdkVersion + @"\\";
        string sdkLibrary = sdk + @"\lib\" + sdkVersion + @"\\um\x64";
        string runtimeInclude = runtime + @"include\" + runtimeVersion + @"\ucrt";
        string runtimeLibrary = runtime + @"lib\" + runtimeVersion + @"\ucrt\x64";
        Require("MSVC toolset", tools + "include", tools + @"lib\x64");
        Require("Windows SDK", sdkInclude + "um", sdkInclude + "shared", sdkLibrary);
        Require("Universal C Runtime", runtimeInclude, runtimeLibrary);

        string include = Join([
            .. Existing(tools + "include", tools + @"ATLMFC\include", cpp + @"Auxiliary\VS\include"),
            runtimeInclude, sdkInclude + "um", sdkInclude + "shared", sdkInclude + "winrt", sdkInclude + "cppwinrt",
            .. frameworkSdk is null ? [] : Existing(frameworkSdk + @"include\um")]);
        string library = Join([
            .. Existing(tools + @"ATLMFC\lib\x64", tools + @"lib\x64"),
            .. frameworkSdk is null ? [] : Existing(frameworkSdk + @"lib\um\x64"),
            runtimeLibrary, sdkLibrary]);
        string metadata = Directory.Exists(sdk + @"UnionMetadata\" + sdkVersion) ? @"\" + sdkVersion : "";
        string libraryPath = Join([
            .. Existing(tools + @"ATLMFC\lib\x64", tools + @"lib\x64", tools + @"lib\x86\store\references"),
            sdk + "UnionMetadata" + metadata, sdk + "References" + metadata,
            .. FrameworkDirectories(registry)]);
        var variables = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
        {
            ["INCLUDE"] = include,
            ["EXTERNAL_INCLUDE"] = include,
            ["LIB"] = library,
            ["LIBPATH"] = libraryPath,
            ["VCToolsInstallDir"] = tools,
            ["VCToolsVersion"] = toolsVersion,
            ["VCINSTALLDIR"] = cpp,
            ["VSINSTALLDIR"] = studio,
            ["WindowsSdkDir"] = sdk,
            ["WindowsSDKVersion"] = sdkVersion + @"\",
            ["WindowsSDKLibVersion"] = sdkVersion + @"\",
            ["UniversalCRTSdkDir"] = runtime,
            ["UCRTVersion"] = runtimeVersion
        };
        return new WindowsBuildEnvironment(variables, Existing(tools + @"bin\HostX64\x64", sdk + @"bin\" + sdkVersion + @"\x64", sdk + @"bin\x64"));
    }

    /// <summary>이 PC의 레지스트리를 64비트 보기로 읽는 <see cref="WindowsRegistryReader"/>다(32비트 값은 키에 <c>Wow6432Node</c>를 적는다). Windows에서만 부른다.</summary>
    public static string? ReadRegistry(string key, string name)
    {
        ArgumentNullException.ThrowIfNull(key);
        if (!OperatingSystem.IsWindows())
        {
            throw new PlatformNotSupportedException("The registry exists only on Windows.");
        }

        RegistryHive hive = key.StartsWith(@"HKLM\", StringComparison.Ordinal) ? RegistryHive.LocalMachine
            : key.StartsWith(@"HKCU\", StringComparison.Ordinal) ? RegistryHive.CurrentUser
            : throw new ArgumentException(@"A registry key starts with HKLM\ or HKCU\: " + key, nameof(key));
        using RegistryKey root = RegistryKey.OpenBaseKey(hive, RegistryView.Registry64);
        using RegistryKey? opened = root.OpenSubKey(key[(key.IndexOf('\\', StringComparison.Ordinal) + 1)..]);
        return opened?.GetValue(name) as string;
    }

    private static string DefaultToolset(string cpp)
    {
        string directory = cpp + @"Auxiliary\Build\";
        // vcvars.bat은 판마다 자기 번호의 파일(Visual Studio 18은 v145, 2022는 v143)을 먼저 본다. 한 설치에 옛 번호의 파일도 함께 있고 자기 번호가
        // 가장 높다.
        string? file = !Directory.Exists(directory) ? null
            : Directory.EnumerateFiles(directory, ToolsetFilePrefix + "v*." + ToolsetFileSuffix)
                .Select(path => (Path: path, Number: ToolsetNumber(Path.GetFileName(path)))).Where(item => item.Number is not null)
                .OrderByDescending(item => item.Number).Select(item => item.Path)
                .Append(directory + ToolsetFilePrefix + ToolsetFileSuffix).FirstOrDefault(File.Exists);
        if (file is null)
        {
            throw Missing($"the default MSVC toolset version ({ToolsetFilePrefix}{ToolsetFileSuffix}) in {directory}");
        }

        string version = File.ReadAllText(file).Trim();
        if (!Version.TryParse(version, out _))
        {
            throw new InvalidOperationException($"{file} does not hold an MSVC toolset version: '{version}'. Repair Visual Studio in Visual Studio Installer.");
        }

        return version;
    }

    private static int? ToolsetNumber(string file) =>
        int.TryParse(file[(ToolsetFilePrefix.Length + 1)..^(ToolsetFileSuffix.Length + 1)], NumberStyles.None, CultureInfo.InvariantCulture, out int number)
            ? number : null;

    private static string PinnedToolset(string cpp, string toolset)
    {
        string directory = cpp + @"Tools\MSVC\";
        string[] installed = Versions(directory).ToArray();
        return installed.FirstOrDefault(version => (version + ".").StartsWith(toolset + ".", StringComparison.Ordinal))
            ?? throw new InvalidOperationException($"{NativeEnvironment.MsvcToolsetVariable}={toolset} is not installed in {directory} " +
                $"(installed: {(installed.Length == 0 ? "none" : string.Join(", ", installed))}). Install that toolset in Visual Studio Installer or clear the variable.");
    }

    private static (string Directory, string Version) FindSdk(WindowsRegistryReader registry)
    {
        var searched = new List<string>();
        foreach (string directory in RegistryDirectories(registry, SdkRegistryRoots, @"Microsoft\Microsoft SDKs\Windows\v10.0", "InstallationFolder"))
        {
            string? version = Versions(directory + "include").FirstOrDefault(value => IsWindows10(value) &&
                File.Exists(directory + @"include\" + value + @"\um\winsdkver.h"));
            if (version is not null)
            {
                return (directory, version);
            }

            searched.Add(directory + @"include\10.*\um\winsdkver.h");
        }

        throw Missing("a Windows 10 or 11 SDK" + Searched(searched, @"registry value Microsoft SDKs\Windows\v10.0 InstallationFolder"));
    }

    private static (string Directory, string Version) FindRuntime(WindowsRegistryReader registry)
    {
        string? directory = RegistryDirectories(registry, SdkRegistryRoots, @"Microsoft\Windows Kits\Installed Roots", "KitsRoot10").FirstOrDefault();
        string? version = directory is null ? null : Versions(directory + "Lib").FirstOrDefault(value => IsWindows10(value) &&
            File.Exists(directory + @"Lib\" + value + @"\ucrt\x64\ucrt.lib"));
        return version is not null ? (directory!, version)
            : throw Missing("the Universal C Runtime of the Windows SDK" + Searched(directory is null ? [] : [directory + @"Lib\10.*\ucrt\x64\ucrt.lib"],
                @"registry value Windows Kits\Installed Roots KitsRoot10"));
    }

    private static string? FindFrameworkSdk(WindowsRegistryReader registry) =>
        SdkRegistryRoots.SelectMany(root => FrameworkSdkVersions.Select(version => registry(root + @"Microsoft\Microsoft SDKs\NETFXSDK\" + version, "KitsInstallationFolder")))
            .Where(value => !string.IsNullOrEmpty(value)).Select(value => WithSeparator(value!)).FirstOrDefault();

    // 없으면 dotnet.bat의 기본값이다. v4.0은 그 스크립트가 버전 폴더 뒤에 함께 넣는 폴더로, 있을 때만 들어간다.
    private static string[] FrameworkDirectories(WindowsRegistryReader registry)
    {
        const string Key = @"Microsoft\VisualStudio\SxS\VC7";
        string directory = RegistryDirectories(registry, FrameworkRegistryRoots, Key, "FrameworkDir64").FirstOrDefault() ?? @"C:\Windows\Microsoft.NET\Framework64\";
        string version = FrameworkRegistryRoots.Select(root => registry(root + Key, "FrameworkVer64")).FirstOrDefault(value => !string.IsNullOrEmpty(value)) ?? "v4.0.30319";
        return Existing(directory + version, directory + "v4.0");
    }

    private static IEnumerable<string> RegistryDirectories(WindowsRegistryReader registry, string[] roots, string key, string name) =>
        roots.Select(root => registry(root + key, name)).Where(value => !string.IsNullOrEmpty(value)).Select(value => WithSeparator(value!));

    // 이름이 버전인 하위 폴더를 높은 것부터 준다. 폴더가 없으면 비어 있다.
    private static IEnumerable<string> Versions(string directory) => !Directory.Exists(directory) ? []
        : new DirectoryInfo(directory).EnumerateDirectories().Select(item => (item.Name, Value: Version.TryParse(item.Name, out Version? value) ? value : null))
            .Where(item => item.Value is not null).OrderByDescending(item => item.Value).Select(item => item.Name);

    private static bool IsWindows10(string version) => version.StartsWith("10.", StringComparison.Ordinal);

    private static string[] Existing(params string[] directories) => directories.Where(Directory.Exists).ToArray();

    private static string Join(IEnumerable<string> directories) => string.Join(';', directories);

    private static string WithSeparator(string directory) => directory.EndsWith('\\') ? directory : directory + @"\";

    private static void Require(string part, params string[] directories)
    {
        string[] missing = directories.Where(directory => !Directory.Exists(directory)).ToArray();
        if (missing.Length != 0)
        {
            throw Missing($"{part} directories: {string.Join(", ", missing)}");
        }
    }

    private static string Searched(IReadOnlyList<string> paths, string source) =>
        paths.Count == 0 ? $" ({source} is not set)" : $" (searched {string.Join(", ", paths)})";

    private static InvalidOperationException Missing(string what) =>
        new($"Visual Studio environment initialization failed: cannot find {what}. Run Setup.bat, or repair the installation in Visual Studio Installer.");
}

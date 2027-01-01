using System.Collections;

namespace Rocks.Tooling.Common;

/// <summary>
/// 빌드 환경을 만든 결과다. Variables는 자식 프로세스에 그대로 넘길 환경(허용 목록의 정규 철자만)이고, Removed는 허용 목록 밖이라
/// 빠진 변수 중 컴파일러·링커 동작에 영향을 주는 것으로 알려진 이름이다(<see cref="NativeEnvironment.CompilerBehaviorVariables"/>
/// 철자, ordinal 정렬 — 빌드 출력에 알린다). Visual Studio 환경을 새로 만들면서 버린 검색 경로(<c>INCLUDE</c>·<c>EXTERNAL_INCLUDE</c>·<c>LIB</c>·
/// <c>LIBPATH</c>)의 이름도 든다.
/// </summary>
public sealed record NativeEnvironmentResult(Dictionary<string, string?> Variables, IReadOnlyList<string> Removed);

/// <summary>
/// 네이티브 빌드 환경이다(Docs/Design/ReflectionFoundations.ko.md 8.1절 빌드 환경 위생). 프로세스 환경을 통째로 물려주지 않고 허용
/// 목록의 변수만 담은 새 환경을 만든다. 허용 목록은 둘로 나뉜다.
/// <list type="bullet">
/// <item>Keyed: 컴파일 결과에 영향을 줄 수 있어 증분 key(<c>Fingerprints.Toolchain</c>)에 들어가는 변수(SDK·도구 위치·버전,
/// SOURCE_DATE_EPOCH 등).</item>
/// <item>Runtime: 자식 프로세스 실행에만 필요하고 key에서 빼는 변수(PATH·TEMP·시스템 폴더 등). 도구는 절대 경로와 바이너리
/// digest로 고정되므로 PATH가 달라도 결과가 같다.</item>
/// </list>
/// 그 밖의 변수(<c>CL</c>·<c>LINK</c>·<c>CCC_OVERRIDE_OPTIONS</c> 같은 컴파일러 동작 변수, 실행마다 바뀌는 세션 ID 등)는 넘기지
/// 않는다. 이름은 목록의 정규 철자로 담는다(Windows의 Path·PATH 차이를 없앤다).
/// </summary>
public static class NativeEnvironment
{
    /// <summary>
    /// 허용 목록 밖에서 컴파일러·링커 동작을 몰래 바꾸는 것으로 알려진 변수다. CL·_CL_는 clang-cl, LINK·_LINK_는 lld-link·link.exe,
    /// CCC_OVERRIDE_OPTIONS는 clang driver 인자를 바꾸고(실측: <c>CL=/fp:fast</c>가 clang-cl에 fast-math를 켠다), 나머지는
    /// include·라이브러리·도구 검색 경로를 더한다. 허용 목록 방식이라 언제나 빠지며, 프로세스 환경에 있었으면 이름을 알린다.
    /// </summary>
    public static readonly IReadOnlyList<string> CompilerBehaviorVariables =
    [
        "CL", "_CL_", "LINK", "_LINK_", "CCC_OVERRIDE_OPTIONS", "COMPILER_PATH", "CPATH", "C_INCLUDE_PATH",
        "CPLUS_INCLUDE_PATH", "OBJC_INCLUDE_PATH", "LIBRARY_PATH"
    ];

    /// <summary>
    /// 고를 MSVC 도구 모음 버전을 담는 환경 변수 이름이다(예: <c>14.44</c>). Windows에서 Visual Studio 환경을 만들 때 그 버전을
    /// 고르고(<see cref="WindowsBuildEnvironment.Create"/>), 만든 환경의 <c>VCToolsVersion</c>이 그 버전인지 확인한다(아니면 예외). 비면 기본(최신) 도구 모음이다.
    /// </summary>
    public const string MsvcToolsetVariable = "ROCKS_MSVC_TOOLSET";

    /// <summary>
    /// <see cref="MsvcToolsetVariable"/> 값이 MSVC 도구 모음 버전 형식(<c>14.44</c>, <c>14.44.35207</c>)인지 본다. 아니면 InvalidOperationException이다
    /// (폴더를 찾기 전에 거부한다).
    /// </summary>
    public static void CheckMsvcToolsetVersion(string toolset)
    {
        if (!System.Text.RegularExpressions.Regex.IsMatch(toolset, @"^[0-9]{2}\.[0-9]{1,2}(\.[0-9]{1,5})?$",
            System.Text.RegularExpressions.RegexOptions.CultureInvariant, RegexLimits.MatchTimeout))
        {
            throw new InvalidOperationException($"{MsvcToolsetVariable} must be an MSVC toolset version such as 14.44 or 14.44.35207: '{toolset}'.");
        }
    }

    /// <summary>
    /// 만든 환경의 <c>VCToolsVersion</c>(actual — 없으면 null)이 고른 도구 모음(wanted — <c>14.44</c>면 <c>14.44.*</c>)인지 본다. 아니면
    /// InvalidOperationException이다.
    /// </summary>
    public static void CheckActiveMsvcToolset(string wanted, string? actual)
    {
        if (actual is null || !(actual.Trim() + ".").StartsWith(wanted + ".", StringComparison.Ordinal))
        {
            throw new InvalidOperationException($"{MsvcToolsetVariable}={wanted} is not the active MSVC toolset (VCToolsVersion={actual}); " +
                "install that toolset or start from a shell without a Visual Studio environment.");
        }
    }

    /// <summary>
    /// 만든 환경의 <c>VCToolsVersion</c>(actual — 없으면 null)이 <see cref="ToolchainTable.MinimumMsvcToolset"/> 이상인지 본다. 아니면
    /// InvalidOperationException이다. vswhere는 최소 Visual Studio 버전으로 거르지만, 이미 초기화된 Developer 셸이나
    /// <see cref="MsvcToolsetVariable"/>로 고른 옛 도구 모음은 이 확인만 잡는다(Docs/Design/ClangVersionSupport.ko.md 6.2절).
    /// 사용 예: <c>CheckMinimumMsvcToolset("14.52.37025")</c>는 통과하고 <c>"14.29.30133"</c>은 거부한다.
    /// </summary>
    public static void CheckMinimumMsvcToolset(string? actual)
    {
        string minimum = ToolchainTable.MinimumMsvcToolset;
        if (actual is null || !Version.TryParse(actual.Trim(), out Version? version) || version < Version.Parse(minimum))
        {
            throw new InvalidOperationException($"MSVC toolset {actual?.Trim() ?? "(none)"} is older than the minimum {minimum} " +
                "(Build/Toolchain.json visualStudio.minimumMsvc); install Visual Studio 2022 17.8 or newer, or run Setup.bat.");
        }
    }

    private const string ResourceProbe = "asking the compiler for its resource directory";

    /// <summary>Windows 대상의 Keyed 변수다(Visual Studio·Windows SDK 환경과 SOURCE_DATE_EPOCH).</summary>
    public static readonly IReadOnlyList<string> WindowsKeyedVariables =
    [
        "INCLUDE", "EXTERNAL_INCLUDE", "LIB", "LIBPATH", "VCToolsInstallDir", "VCToolsVersion", "VCINSTALLDIR", "VSINSTALLDIR",
        "WindowsSdkDir", "WindowsSDKVersion", "WindowsSDKLibVersion", "UniversalCRTSdkDir", "UCRTVersion", "SOURCE_DATE_EPOCH"
    ];

    /// <summary>
    /// Windows 호스트의 Runtime 변수다. ROCKS_CLANG_FORMAT(MetaCompiler·ToolTests의 고정 formatter 위치)과 APPDATA(dotnet·NuGet 사용자
    /// 설정 — 게임 규칙 빌드)는 같은 환경으로 실행하는 빌드 도구를 위해 더한다.
    /// </summary>
    public static readonly IReadOnlyList<string> WindowsRuntimeVariables =
    [
        "PATH", "PATHEXT", "SystemRoot", "SystemDrive", "windir", "ComSpec", "TEMP", "TMP", "USERPROFILE", "LOCALAPPDATA", "APPDATA",
        "ProgramData", "ProgramFiles", "ProgramFiles(x86)", "ProgramW6432", "NUMBER_OF_PROCESSORS", "PROCESSOR_ARCHITECTURE",
        "ROCKS_CLANG_FORMAT"
    ];

    /// <summary>macOS 대상의 Keyed 변수다(Xcode 선택·SDK·배포 대상·결정적 archive·SOURCE_DATE_EPOCH).</summary>
    public static readonly IReadOnlyList<string> MacKeyedVariables =
    [
        "DEVELOPER_DIR", "SDKROOT", "TOOLCHAINS", "MACOSX_DEPLOYMENT_TARGET", "IPHONEOS_DEPLOYMENT_TARGET", "ZERO_AR_DATE",
        "SOURCE_DATE_EPOCH"
    ];

    /// <summary>macOS 호스트의 Runtime 변수다(ROCKS_CLANG_FORMAT은 Windows와 같은 이유로 더한다).</summary>
    public static readonly IReadOnlyList<string> MacRuntimeVariables =
    [
        "PATH", "HOME", "TMPDIR", "USER", "LANG", "LC_ALL", "ROCKS_CLANG_FORMAT"
    ];

    /// <summary>Android 대상의 Keyed 변수다. Runtime은 호스트 OS 목록을 쓴다.</summary>
    public static readonly IReadOnlyList<string> AndroidKeyedVariables = ["SOURCE_DATE_EPOCH"];

    /// <summary>이 호스트의 Runtime 변수 목록이다.</summary>
    public static IReadOnlyList<string> HostRuntimeVariables => OperatingSystem.IsWindows() ? WindowsRuntimeVariables : MacRuntimeVariables;

    /// <summary>이 호스트를 대상으로 하는 빌드(Windows 또는 macOS)의 Keyed 변수 목록이다.</summary>
    public static IReadOnlyList<string> HostKeyedVariables => OperatingSystem.IsWindows() ? WindowsKeyedVariables : MacKeyedVariables;

    /// <summary>
    /// 호스트 대상 빌드 환경을 만든다(Windows는 Visual Studio 환경을 더한 뒤 고른다). 허용 목록(<see cref="HostKeyedVariables"/>·
    /// <see cref="HostRuntimeVariables"/>) 밖의 변수는 넘기지 않는다. 빠진 컴파일러 동작 변수 이름이 필요하면
    /// <see cref="CreateReportedAsync"/>를 쓴다.
    /// </summary>
    public static async Task<Dictionary<string, string?>> CreateAsync(string? compiler = null,
        CancellationToken cancellationToken = default) =>
        (await CreateReportedAsync(compiler, cancellationToken)).Variables;

    /// <summary>
    /// <see cref="CreateAsync"/>와 같은 환경을 만들고, 허용 목록 밖이라 빠진 컴파일러 동작 변수 이름을 함께 돌려준다(toolchain
    /// discovery의 <c>NativeToolchain.RemovedEnvironment</c>). compiler를 주면(Windows) 그 컴파일러의 ASan runtime DLL 디렉터리를
    /// PATH 앞에 더한다. 그 probe가 실패하면 InvalidOperationException이다. phases를 주면 Visual Studio 환경을 만든 시간을
    /// <c>prepare.toolchain.visual-studio</c>로 적는다(컴파일러에 묻는 시간은 넣지 않는다).
    /// </summary>
    public static async Task<NativeEnvironmentResult> CreateReportedAsync(string? compiler = null,
        CancellationToken cancellationToken = default, BuildPhases? phases = null)
    {
        var source = new Dictionary<string, string?>(OperatingSystem.IsWindows()
            ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal);
        foreach (DictionaryEntry item in System.Environment.GetEnvironmentVariables())
        {
            source[(string)item.Key] = (string?)item.Value;
        }

        string[] replaced = [];
        if (OperatingSystem.IsWindows() && !source.ContainsKey("VCToolsInstallDir"))
        {
            replaced = await AddVisualStudioAsync(source, cancellationToken);
        }

        if (OperatingSystem.IsWindows() && source.TryGetValue(MsvcToolsetVariable, out string? wanted) && !string.IsNullOrEmpty(wanted))
        {
            // 이미 초기화된 환경(VCToolsInstallDir가 있는 셸)이 다른 도구 모음을 골랐으면 고정이 지켜지지 않은 것이다.
            CheckActiveMsvcToolset(wanted, source.GetValueOrDefault("VCToolsVersion"));
        }

        if (OperatingSystem.IsWindows())
        {
            CheckMinimumMsvcToolset(source.GetValueOrDefault("VCToolsVersion"));
        }

        // Visual Studio 환경까지 합친 뒤 고른다. 아래 probe도 고른 환경으로 실행한다.
        NativeEnvironmentResult restricted = Restrict(source, HostKeyedVariables);
        restricted = restricted with { Removed = restricted.Removed.Concat(replaced).Order(StringComparer.Ordinal).ToArray() };
        Dictionary<string, string?> environment = restricted.Variables;
        phases?.Mark("prepare.toolchain.visual-studio");
        // Windows ASan 런타임 DLL 디렉터리를 PATH에 더하는 probe다. clang-cl 전용 철자(/clang:)를 쓰므로 clang-cl일 때만
        // 한다 — Windows 호스트의 Android NDK clang++는 이 런타임과 무관하고 /clang: 인자를 파일로 읽어 실패한다.
        if (compiler is not null && OperatingSystem.IsWindows() && IsClangCl(compiler))
        {
            // 없는 컴파일러는 실행하기 전에 무엇을 설치할지와 함께 알린다.
            compiler = FindCompiler(compiler, environment);
            // 기본 config 파일을 끄는 인자는 받는 컴파일러에만 쓴다(discovery와 같은 조건 — 받지 않으면 인자 없이 다시 묻는다).
            var result = await ProcessRunner.RunAsync(new(compiler, ["--no-default-config", "/clang:-print-resource-dir"],
                Directory.GetCurrentDirectory(), environment, Purpose: ResourceProbe), cancellationToken);
            if (result.ExitCode != 0 || result.StdErr.Contains("--no-default-config", StringComparison.Ordinal))
            {
                result = await ProcessRunner.RunAsync(new(compiler, ["/clang:-print-resource-dir"],
                    Directory.GetCurrentDirectory(), environment, Purpose: ResourceProbe), cancellationToken);
            }

            if (result.ExitCode != 0 || result.StdOut.Trim().Length == 0)
            {
                throw new InvalidOperationException($"Cannot identify the compiler resource directory ({compiler}): {result.StdErr}");
            }

            var resource = result.StdOut.Trim();
            var directories = new[] { "lib/x86_64-unknown-windows-msvc", "lib/x86_64-pc-windows-msvc", "lib/windows" }
                .Select(relative => Path.Combine(resource, relative)).Where(Directory.Exists);
            environment["PATH"] = string.Join(Path.PathSeparator, directories.Append(environment.GetValueOrDefault("PATH") ?? ""));
        }

        return restricted;
    }

    // 이 PC의 Visual Studio 환경을 source에 더한다(Docs/Design/WindowsBuildEnvironment.ko.md). 물려받은 검색 경로는 새 값으로 바꾸고, 버린 변수의
    // 이름을 돌려준다(빌드 출력에 알린다).
    private static async Task<string[]> AddVisualStudioAsync(Dictionary<string, string?> source, CancellationToken cancellationToken)
    {
        // ROCKS_MSVC_TOOLSET(예: 14.44)은 로컬에서 같은 Visual Studio 안에 나란히 설치된 MSVC 도구 모음 중 하나를 고를 때 쓴다(UE의 선호 도구 모음
        // 고정과 같은 목적). 비면 그 설치의 기본(최신) 도구 모음이다. MSVC STL은 받는 Clang 버전의 하한을 올리므로(14.52는 Clang 22 이상),
        // 오래된 LLVM과 짝이 맞는 도구 모음을 고를 때 쓴다. CI는 쓰지 않는다(Docs/Design/ClangVersionSupport.ko.md 6.4절).
        string? toolset = source.TryGetValue(MsvcToolsetVariable, out string? pinned) && !string.IsNullOrEmpty(pinned) ? pinned : null;
        if (toolset is not null)
        {
            CheckMsvcToolsetVersion(toolset);
        }

        string installation = await FindVisualStudioAsync(source, cancellationToken);
        var studio = WindowsBuildEnvironment.Create(installation, toolset, WindowsBuildEnvironment.ReadRegistry);
        string[] replaced = new[] { "INCLUDE", "EXTERNAL_INCLUDE", "LIB", "LIBPATH" }
            .Where(name => !string.IsNullOrEmpty(source.GetValueOrDefault(name))).ToArray();
        foreach ((string name, string value) in studio.Variables)
        {
            source[name] = value;
        }

        source["PATH"] = string.Join(Path.PathSeparator, studio.ExecutableDirectories.Append(source.GetValueOrDefault("PATH") ?? ""));
        return replaced;
    }

    /// <summary>
    /// 빌드가 쓸 Visual Studio나 Build Tools의 설치 폴더를 찾는다(<see cref="ToolchainTable.MinimumVisualStudioVersion"/> 이상이고 C++ 도구가 있는 가장 새
    /// 것). 없으면 InvalidOperationException이다. environment는 띄우는 vswhere에 줄 환경이다. Windows에서만 부른다.
    /// </summary>
    public static async Task<string> FindVisualStudioAsync(IReadOnlyDictionary<string, string?> environment, CancellationToken cancellationToken)
    {
        string locator = Path.Combine(System.Environment.GetFolderPath(System.Environment.SpecialFolder.ProgramFilesX86),
            "Microsoft Visual Studio", "Installer", "vswhere.exe");
        string installation = "";
        // vswhere는 Visual Studio Installer가 설치한다. 없으면 Visual Studio도 없는 것이다.
        if (File.Exists(locator))
        {
            ProcessResult result = await ProcessRunner.RunAsync(new(locator,
                ["-latest", "-products", "*", "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                 "-version", $"[{ToolchainTable.MinimumVisualStudioVersion},)", "-property", "installationPath"],
                Directory.GetCurrentDirectory(), environment, Purpose: "finding Visual Studio"), cancellationToken);
            installation = result.ExitCode == 0 ? result.StdOut.Trim() : "";
        }

        return installation.Length != 0 ? installation
            : throw new InvalidOperationException($"Visual Studio C++ toolchain {ToolchainTable.MinimumVisualStudioVersion} or newer not found " +
                "(Visual Studio or Build Tools with the C++ tools); run Setup.bat.");
    }

    /// <summary>
    /// compiler가 clang-cl 드라이버(파일 이름 clang-cl, 확장자·대소문자 무시)인지 본다. resource-dir probe처럼 clang-cl 전용 철자를
    /// 쓰는 동작의 조건이다.
    /// </summary>
    public static bool IsClangCl(string compiler)
    {
        ArgumentNullException.ThrowIfNull(compiler);
        return Path.GetFileNameWithoutExtension(compiler).Equals("clang-cl", StringComparison.OrdinalIgnoreCase);
    }

    /// <summary>
    /// source에서 keyed 목록과 이 호스트의 Runtime 목록(<see cref="HostRuntimeVariables"/>)에 있는 변수만 골라 정규 철자로 담은 새
    /// 환경을 만든다. 이름 대조는 Windows 호스트에서 대소문자를 무시한다. Removed는 source에 있던
    /// <see cref="CompilerBehaviorVariables"/>다. Android NDK discovery는 keyed로 <see cref="AndroidKeyedVariables"/>를 넘긴다.
    /// </summary>
    public static NativeEnvironmentResult Restrict(IEnumerable<KeyValuePair<string, string?>> source, IReadOnlyList<string> keyed)
    {
        ArgumentNullException.ThrowIfNull(source);
        ArgumentNullException.ThrowIfNull(keyed);
        StringComparer comparer = OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;
        var values = new Dictionary<string, string?>(comparer);
        foreach (var pair in source)
        {
            values[pair.Key] = pair.Value;
        }

        var environment = new Dictionary<string, string?>(comparer);
        foreach (string name in keyed.Concat(HostRuntimeVariables))
        {
            if (values.TryGetValue(name, out string? value) && value is not null && !environment.ContainsKey(name))
            {
                environment.Add(name, value);
            }
        }

        string[] removed = CompilerBehaviorVariables.Where(values.ContainsKey).Order(StringComparer.Ordinal).ToArray();
        return new NativeEnvironmentResult(environment, removed);
    }

    /// <summary>
    /// compiler(null이면 이 호스트의 기본 — Windows는 clang-cl, macOS는 clang++)의 전체 경로를 찾는다. 없으면 무엇을 설치하고 어느 폴더를
    /// 찾아봤는지 적은 FileNotFoundException이다.
    /// </summary>
    public static string FindCompiler(string? compiler, IReadOnlyDictionary<string, string?> environment)
    {
        string name = compiler ?? (OperatingSystem.IsWindows() ? "clang-cl" : "clang++");
        try
        {
            return FindExecutable(name, environment);
        }
        catch (FileNotFoundException error)
        {
            string install = OperatingSystem.IsWindows()
                ? $"install LLVM {ToolchainTable.WindowsLlvmVersion} with Setup.bat, then open a new terminal" : "install Xcode or its command line tools";
            throw new FileNotFoundException($"C++ compiler {name} not found: {install}. {error.Message}", name, error);
        }
    }

    /// <summary>
    /// 실행 파일의 전체 경로를 찾는다. name에 폴더가 있으면 그 파일이고, 이름뿐이면 environment의 <c>PATH</c>에서 찾는다(Windows는 확장자를 빼도
    /// 된다). 없으면 찾아본 폴더를 적은 FileNotFoundException이다. 예: <c>FindExecutable("clang-cl", environment)</c>.
    /// </summary>
    public static string FindExecutable(string name, IReadOnlyDictionary<string, string?> environment)
    {
        if (Path.IsPathRooted(name) || name.Contains(Path.DirectorySeparatorChar) || name.Contains(Path.AltDirectorySeparatorChar))
        {
            if (File.Exists(name))
            {
                return Path.GetFullPath(name);
            }

            throw new FileNotFoundException("Executable not found: " + name, name);
        }

        var path = environment.FirstOrDefault(pair => string.Equals(pair.Key, "PATH",
            OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal)).Value ?? "";
        var suffixes = OperatingSystem.IsWindows() && Path.GetExtension(name).Length == 0
            ? new[] { ".exe", ".cmd", ".bat", "" } : new[] { "" };
        foreach (var directory in path.Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries))
        {
            foreach (var suffix in suffixes)
            {
                var candidate = Path.Combine(directory.Trim('"'), name + suffix);
                if (File.Exists(candidate))
                {
                    return Path.GetFullPath(candidate);
                }
            }
        }

        throw new FileNotFoundException($"Executable {name} not found on PATH (searched {(path.Length == 0 ? "nothing, PATH is empty" : path)}).", name);
    }
}

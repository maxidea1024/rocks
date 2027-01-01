using System.Globalization;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace Rocks.Tooling.Common;

/// <summary>
/// 미리 빌드한 바이너리의 출처다(manifest 필드로 정해진다).
/// <list type="bullet">
/// <item>Build: Rocks 오프라인 도구 빌드(<c>&lt;Lib&gt;/Build/</c> 스크립트)가 고정 태그에서 만들어 GitHub Release에 게시한 archive다
/// (manifest <c>build</c>).</item>
/// <item>Sdk: 버전을 고정한 설치 SDK의 파일을 SHA-256 검사 뒤 저장소로 복사한다(manifest <c>sdk</c>, 예: Windows SDK의 FXC).
/// 설치기라 다시 게시하지 않는다.</item>
/// <item>System: 저장소로 받지 않는 시스템 도구다(manifest <c>status: "system"</c>, 예: Xcode Metal 도구). 최소 버전만 고정하고 파일
/// SHA는 고정하지 않는다(도구가 갱신될 때마다 바뀐다). 실제 지문은 워커가 잰다.</item>
/// <item>Download: 재배포 조건 때문에 저장소에 둘 수 없는 SDK 파일을 upstream commit 고정 https URL에서 파일마다 받는다(manifest
/// <c>download</c>, 예: NVIDIA DLSS SDK — Docs/Design/BuildTargets 3.5절 개정 45). 헤더(<see cref="ThirdPartyFileRole.Header"/>)·링크
/// 라이브러리(<see cref="ThirdPartyFileRole.Link"/>)를 소비 모듈이 쓴다.</item>
/// <item>Package: 버전을 고정한 공식 패키지(zip 형식, 예: nupkg)에서 시험만 쓰는 파일을 꺼낸다(manifest <c>package</c>, 예: 시험용 소프트웨어 장치
/// WARP — Docs/Design/PinnedWarp.ko.md). 배포물에 들어갈 수 없는 <see cref="ThirdPartyFileRole.Test"/>와 라이선스 고지만 담는다.</item>
/// </list>
/// </summary>
public enum ThirdPartyBinaryOrigin { Build, Sdk, System, Download, Package }

/// <summary>
/// binary 파일의 역할이다(manifest <c>role</c>). Runtime은 워커가 여는 공유 라이브러리, Redist는 그 모듈을 링크한 실행 파일의 출력 폴더에
/// 복사만 하는 재배포 파일, Symbols는 PDB·dSYM, Tool은 실행 파일, Notice는 라이선스 고지다. Header(소비 모듈 include)·Link(정적·import
/// 라이브러리 — 소비 모듈이 링크)는 download 출처만 쓴다. Test는 시험이 저장소의 전체 경로로 여는 파일이다: package 출처만 쓰고, 셰이더 도구 표와
/// 실행 파일 옆에 복사하는 목록 어디에도 들어가지 않는다.
/// </summary>
public enum ThirdPartyFileRole { Runtime, Redist, Symbols, Tool, Notice, Header, Link, Test }

/// <summary>게시한 archive 하나다. <see cref="Url"/>의 마지막 조각이 asset 이름이며 미러 디렉터리에서도 같은 이름으로 찾는다.</summary>
public sealed record ThirdPartyArchive(string Url, string Sha256, long Size)
{
    /// <summary>asset 파일 이름(URL의 마지막 조각)이다. 예: <c>SpirvCross-1.4.363.0-r1-windows-x64.tar.gz</c>.</summary>
    public string FileName => Url[(Url.LastIndexOf('/') + 1)..];
}

/// <summary>
/// 도구 빌드가 받는 원본 하나다. <see cref="Path"/>는 원본 트리 안 위치(주 원본은 null), <see cref="Commit"/>은 고정한 git 커밋,
/// <see cref="Url"/>·<see cref="Sha256"/>은 그 커밋의 원본 archive와 SHA-256이다. 스크립트가 받아 SHA를 검사한다.
/// </summary>
public sealed record ThirdPartyBuildInput(string? Path, string Repository, string Commit, string Url, string Sha256);

/// <summary>
/// Rocks 오프라인 도구 빌드의 고정 입력이다(manifest <c>build</c>). <see cref="Tag"/>는 업스트림 원본 태그, <see cref="Revision"/>은
/// 같은 태그를 다시 빌드할 때(스크립트·patch 변경) 올리는 번호로 Release 태그와 asset 이름에 들어간다. <see cref="Scripts"/>·
/// <see cref="Patches"/>는 라이브러리 폴더 기준 <c>Build/</c> 아래 경로다.
/// </summary>
public sealed record ThirdPartyToolBuild(string Tag, int Revision, ThirdPartyBuildInput Source, IReadOnlyList<ThirdPartyBuildInput> Dependencies,
    IReadOnlyList<string> Scripts, IReadOnlyList<string> Patches)
{
    /// <summary>
    /// 게시 Release 태그다(<c>third-party-&lt;이름&gt;-&lt;버전&gt;-r&lt;revision&gt;</c>). 도구 빌드 workflow와 manifest의 archive URL이
    /// 같은 규칙을 쓴다.
    /// </summary>
    public static string ReleaseTag(string name, string version, int revision) => $"third-party-{name}-{version}-r{revision}";

    /// <summary>호스트별 asset 이름이다(<c>&lt;이름&gt;-&lt;버전&gt;-r&lt;revision&gt;-&lt;호스트&gt;.tar.gz</c>).</summary>
    public static string AssetName(string name, string version, int revision, string host) => $"{name}-{version}-r{revision}-{host}.tar.gz";
}

/// <summary>
/// 설치 SDK 출처다(manifest <c>sdk</c>). <see cref="Name"/>은 현재 <c>"Windows SDK"</c>만 받는다. <see cref="Package"/>는 설치한 SDK의 파일이 없거나 고정한 파일과 다를
/// 때 대신 받는 공식 패키지다(없으면 null).
/// </summary>
public sealed record ThirdPartySdk(string Name, string Version, ThirdPartySdkPackage? Package = null);

/// <summary>
/// SDK 파일을 담은 공식 패키지(zip 형식, 예: nupkg)다(manifest <c>sdk.package</c>). SDK 설치기는 같은 버전 번호로 나중에 고친 파일을 주므로, 버전을 고정한 패키지에서 같은 파일을
/// 받는다. <see cref="Archive"/>는 받는 곳과 SHA-256, <see cref="Root"/>는 패키지 안에서 SDK 루트에 해당하는 디렉터리다.
/// </summary>
public sealed record ThirdPartySdkPackage(ThirdPartyArchive Archive, string Root);

/// <summary>
/// download 출처다(manifest <c>download</c>). <see cref="Repository"/>는 upstream 저장소(https), <see cref="Commit"/>은 고정한 git 커밋(파일 URL은
/// 이 커밋을 경로 조각으로 담는다), <see cref="IncludeDirectories"/>는 저장소 디렉터리 기준 include 디렉터리다(소비 모듈의 public include).
/// </summary>
public sealed record ThirdPartyDownload(string Repository, string Commit, IReadOnlyList<string> IncludeDirectories);

/// <summary>
/// 호스트별 파일 하나다. <see cref="Path"/>는 저장소 디렉터리(archive를 푼 위치) 기준 경로다. system 출처는 <see cref="Sha256"/>·
/// <see cref="Size"/>·<see cref="Blake3"/>가 null이고 <see cref="Path"/>는 실행 파일 이름이다. sdk 출처는 <see cref="SdkPath"/>가 SDK 루트
/// 기준 원본 경로다. package 출처는 <see cref="PackagePath"/>가 패키지 안의 경로다. <see cref="Blake3"/>는 파일 byte의 BLAKE3-256(64자 소문자 hex)이고, 엔진 도구 적재 검사가 쓴다(ContentHash 4.1.3절 —
/// <c>record-blake3</c>가 기록하므로 아직 기록하지 않은 manifest는 null). download 출처는 <see cref="Url"/>이 그 파일을 받는 commit 고정
/// https URL이다. <see cref="DebugRuntime"/>은 link 파일이 기대하는 C runtime이다(manifest <c>runtimeLibrary</c>: <c>"debug"</c>는 true —
/// Windows Debug 구성의 <c>/MDd</c>, <c>"release"</c>는 false — 그 밖 구성의 <c>/MD</c>, 없으면 null — 모든 구성). 규칙이 구성에 맞는 것만
/// 링크한다(섞으면 LNK2038 RuntimeLibrary·_ITERATOR_DEBUG_LEVEL 불일치).
/// </summary>
public sealed record ThirdPartyHostFile(string Path, ThirdPartyFileRole Role, string? Sha256, long? Size, string? SdkPath,
    string? Blake3 = null, string? Url = null, bool? DebugRuntime = null, string? PackagePath = null);

/// <summary>
/// 호스트 하나의 파일 목록이다. build 출처만 <see cref="Archive"/>가 있고, download·package 출처만 <see cref="ListKey"/>(파일 목록 지문)가 있다.
/// </summary>
public sealed record ThirdPartyHost(string Key, ThirdPartyArchive? Archive, IReadOnlyList<ThirdPartyHostFile> Files, string? ListKey = null)
{
    /// <summary>
    /// 사용자 저장소의 디렉터리 이름(내용 주소)이다. build는 archive SHA-256, download·package는 파일 목록 지문(<see cref="ListDigest"/>), sdk는
    /// 유일한 파일의 SHA-256이다. system은 저장소에 두지 않으므로 null이다.
    /// </summary>
    public string? StoreKey => Archive?.Sha256 ?? ListKey ?? (Files.Count == 1 ? Files[0].Sha256 : null);

    /// <summary>
    /// 파일 목록 지문이다: 경로 순(ordinal)으로 <c>경로\n SHA-256\n 크기\n</c>을 이은 UTF-8의 SHA-256(64자 소문자 hex). 파일 하나라도
    /// 바뀌면 저장소 디렉터리가 바뀐다.
    /// </summary>
    public static string ListDigest(IEnumerable<ThirdPartyHostFile> files)
    {
        var text = new StringBuilder();
        foreach (ThirdPartyHostFile file in files.OrderBy(file => file.Path, StringComparer.Ordinal))
        {
            text.Append(file.Path).Append('\n').Append(file.Sha256).Append('\n')
                .Append((file.Size ?? 0).ToString(CultureInfo.InvariantCulture)).Append('\n');
        }

        return Convert.ToHexStringLower(SHA256.HashData(Encoding.UTF8.GetBytes(text.ToString())));
    }
}

/// <summary>
/// binary 종류 manifest의 출처와 호스트별 파일 목록이다(<see cref="ThirdPartyManifest.Binary"/>). <see cref="Package"/>는 package 출처가 받는 곳과
/// SHA-256이다.
/// </summary>
public sealed record ThirdPartyBinary(string Name, ThirdPartyBinaryOrigin Origin, ThirdPartyToolBuild? Build, ThirdPartySdk? Sdk,
    string? MinimumVersion, IReadOnlyDictionary<string, ThirdPartyHost> Hosts, ThirdPartyDownload? Download = null,
    ThirdPartyArchive? Package = null)
{
    /// <summary>
    /// 호스트 키(<see cref="ThirdPartyManifest.HostKeys"/>)의 파일 목록을 돌려준다. 사용 예:
    /// <c>manifest.Binary!.Host(ThirdPartyManifest.CurrentHostKey())</c>.
    /// </summary>
    /// <exception cref="FormatException">manifest가 그 호스트를 적지 않았다(호스트 누락). 다른 호스트 산출물로 대신하지 않는다.</exception>
    public ThirdPartyHost Host(string key) => Hosts.TryGetValue(key, out ThirdPartyHost? host)
        ? host
        : throw new FormatException($"{Name}: binary manifest has no files for host '{key}' (listed: {string.Join(", ", Hosts.Keys)})");
}

public sealed partial record ThirdPartyManifest
{
    /// <summary>
    /// 셰이더 도구인가다(Docs/Design/ShaderSystem 9절): 셰이더 컴파일 워커가 여는 <see cref="ThirdPartyFileRole.Runtime"/>이나 실행하는
    /// <see cref="ThirdPartyFileRole.Tool"/> 파일이 어느 호스트에든 있는 binary 라이브러리다. 도구 표와 도구 참조 정책이 이 값 하나를 쓴다. 실행 파일 옆에
    /// 복사하거나 링크만 하는 라이브러리(CEF, NVIDIA DLSS, Intel XeSS)는 출처와 상관없이 셰이더 도구가 아니다.
    /// </summary>
    public bool IsShaderTool => Binary is { } binary &&
        binary.Hosts.Values.Any(host => host.Files.Any(file => file.Role is ThirdPartyFileRole.Runtime or ThirdPartyFileRole.Tool));

    /// <summary>
    /// binary 호스트 키다(<c>&lt;플랫폼&gt;-&lt;아키텍처&gt;</c>, 소문자). 지원 개발 호스트는 Windows·macOS뿐이고, x64·ARM64 산출물을
    /// 섞지 않도록 아키텍처를 키에 넣는다.
    /// </summary>
    public static readonly IReadOnlyList<string> HostKeys = ["windows-x64", "windows-arm64", "macos-x64", "macos-arm64"];

    /// <summary>
    /// 현재 OS·OS 아키텍처의 호스트 키다(에뮬레이션 중인 프로세스 아키텍처가 아니라 OS 아키텍처를 본다).
    /// </summary>
    /// <exception cref="PlatformNotSupportedException">지원 개발 호스트가 아니다.</exception>
    public static string CurrentHostKey()
    {
        string platform = OperatingSystem.IsWindows() ? "windows"
            : OperatingSystem.IsMacOS() ? "macos"
            : throw new PlatformNotSupportedException("third-party binaries are provided only for Windows and macOS development hosts");
        string architecture = RuntimeInformation.OSArchitecture switch
        {
            Architecture.X64 => "x64",
            Architecture.Arm64 => "arm64",
            Architecture other => throw new PlatformNotSupportedException($"unsupported host architecture {other}")
        };
        return $"{platform}-{architecture}";
    }

    private static readonly Regex CommitText = new("^[0-9a-f]{40}$", RegexOptions.CultureInvariant, RegexLimits.MatchTimeout);
    private static readonly Regex VersionText = new("^[0-9A-Za-z][0-9A-Za-z.+-]*$", RegexOptions.CultureInvariant, RegexLimits.MatchTimeout);

    // binary의 커밋한 공개 헤더 묶음이다. build 출처에서는 모두 있어야 하고 sdk·system에서는 없어야 한다.
    private static readonly string[] BinaryHeaderFields =
        ["upstreamDirectory", "licenses", "includeDirectories", "consumerDefines", "adapterHeaders", "files", "pragmaDirectives"];

    private static readonly string[] BinaryFields = ["schema", "kind", "name", "hosts", "notes"];

    private static readonly string[] OptionalBinaryFields = ["status", "version", "minimumVersion", "build", "sdk", "download", "package", .. BinaryHeaderFields];

    private static readonly string[] SupportedSdks = ["Windows SDK"];

    /// <summary>build 출처 스크립트·patch를 두는 라이브러리 폴더 바로 아래 디렉터리 이름이다.</summary>
    public const string BuildDirectory = "Build";

    /// <summary>
    /// build 출처 archive에서 재배포 파일을 두는 맨 위 폴더 이름이다. 그 아래 상대 경로가 실행 파일 폴더에서도 그대로다(예:
    /// <c>redist/Cef/libcef.dll</c>은 <c>&lt;out&gt;/bin/Cef/libcef.dll</c>).
    /// </summary>
    public const string RedistDirectory = "redist";

    /// <summary>
    /// build.scripts가 받는 확장자다. Windows 스크립트(.ps1·.cmd), macOS 스크립트(.sh), 스크립트가 작업 디렉터리에 복사해 쓰는 CMake
    /// 래퍼(.cmake, 업스트림 원본을 고치지 않고 빌드 대상을 더할 때), 스크립트가 함께 빌드해 묶음에 넣는 Rocks 프로그램(.cpp, 예: CEF의 자식
    /// 프로세스 프로그램)이다.
    /// </summary>
    public static readonly IReadOnlyList<string> BuildScriptExtensions = [".ps1", ".cmd", ".sh", ".cmake", ".cpp"];

    private static ThirdPartyManifest ParseBinary(JsonElement root)
    {
        Dictionary<string, JsonElement> fields = Object(root, "manifest", BinaryFields, optionalFields: OptionalBinaryFields);
        if (Integer(fields["schema"], "schema") != 1)
        {
            throw new FormatException("schema: unsupported version (expected 1)");
        }

        string name = Text(fields["name"], "name");
        if (!ModuleName.IsMatch(name))
        {
            throw new FormatException($"name: '{name}' must be an identifier (it names release assets)");
        }

        bool system = false;
        if (fields.TryGetValue("status", out JsonElement statusElement))
        {
            if (Text(statusElement, "status") != "system")
            {
                throw new FormatException("status: only \"system\" is allowed (omit the field for a published or SDK binary)");
            }

            system = true;
        }

        ThirdPartyBinaryOrigin origin = system ? ThirdPartyBinaryOrigin.System
            : (fields.ContainsKey("build"), fields.ContainsKey("sdk"), fields.ContainsKey("download"), fields.ContainsKey("package")) switch
            {
                (true, false, false, false) => ThirdPartyBinaryOrigin.Build,
                (false, true, false, false) => ThirdPartyBinaryOrigin.Sdk,
                (false, false, true, false) => ThirdPartyBinaryOrigin.Download,
                (false, false, false, true) => ThirdPartyBinaryOrigin.Package,
                _ => throw new FormatException("binary: declare exactly one of build, sdk, download, package or status \"system\"")
            };
        if (system && (fields.ContainsKey("build") || fields.ContainsKey("sdk") || fields.ContainsKey("download") || fields.ContainsKey("package")))
        {
            throw new FormatException("binary: a system tool declares neither build, sdk, download nor package");
        }

        // 버전: system은 최소 버전만, 나머지는 고정 버전만 적는다.
        string version;
        string? minimumVersion = null;
        if (system)
        {
            if (fields.ContainsKey("version"))
            {
                throw new FormatException("version: a system tool pins only minimumVersion");
            }

            minimumVersion = VersionField(fields, "minimumVersion");
            version = minimumVersion;
        }
        else
        {
            if (fields.ContainsKey("minimumVersion"))
            {
                throw new FormatException("minimumVersion: only a system tool declares a minimum version");
            }

            version = VersionField(fields, "version");
        }

        bool hasHeaders = origin == ThirdPartyBinaryOrigin.Build;
        foreach (string field in BinaryHeaderFields)
        {
            if (fields.ContainsKey(field) != hasHeaders)
            {
                throw new FormatException(hasHeaders
                    ? $"{field}: a built binary commits its public headers and license (missing field)"
                    : $"{field}: an SDK, download, package or system binary has no committed files");
            }
        }

        string upstream = "";
        IReadOnlyList<ThirdPartyLicense> licenses = [];
        IReadOnlyList<string> includeDirectories = [];
        IReadOnlyList<string> consumerDefines = [];
        IReadOnlyList<string> adapterHeaders = [];
        IReadOnlyDictionary<string, string> files = new SortedDictionary<string, string>(StringComparer.Ordinal);
        IReadOnlyList<ThirdPartyPragma> pragmas = [];
        if (hasHeaders)
        {
            upstream = RelativePath(Text(fields["upstreamDirectory"], "upstreamDirectory"), "upstreamDirectory");
            if (upstream.Contains('/') || upstream == BuildDirectory)
            {
                throw new FormatException($"upstreamDirectory: must be a single directory name other than '{BuildDirectory}'");
            }

            licenses = LicenseList(fields["licenses"]);
            includeDirectories = Paths(fields["includeDirectories"], "includeDirectories", nonEmpty: true);
            consumerDefines = DefineList(fields["consumerDefines"], "consumerDefines");
            adapterHeaders = Paths(fields["adapterHeaders"], "adapterHeaders", nonEmpty: true);
            files = FileList(fields["files"]);
            pragmas = PragmaList(fields["pragmaDirectives"]);
        }

        ThirdPartyToolBuild? build = origin == ThirdPartyBinaryOrigin.Build ? ToolBuild(fields["build"]) : null;
        ThirdPartySdk? sdk = null;
        if (origin == ThirdPartyBinaryOrigin.Sdk)
        {
            Dictionary<string, JsonElement> sdkFields = Object(fields["sdk"], "sdk", ["name", "version"], optionalFields: ["package"]);
            string sdkName = Text(sdkFields["name"], "sdk.name");
            if (!SupportedSdks.Contains(sdkName, StringComparer.Ordinal))
            {
                throw new FormatException($"sdk.name: '{sdkName}' is not supported (supported: {string.Join(", ", SupportedSdks)})");
            }

            sdk = new(sdkName, VersionField(sdkFields, "version", "sdk.version"),
                sdkFields.TryGetValue("package", out JsonElement package) ? SdkPackage(package) : null);
        }

        ThirdPartyDownload? download = origin == ThirdPartyBinaryOrigin.Download ? DownloadSource(fields["download"]) : null;
        ThirdPartyArchive? testPackage = origin == ThirdPartyBinaryOrigin.Package ? PackageSource(fields["package"]) : null;

        Dictionary<string, JsonElement> hostFields = Object(fields["hosts"], "hosts", HostKeys, optional: true);
        if (hostFields.Count == 0)
        {
            throw new FormatException("hosts: must list at least one host");
        }

        var hosts = new SortedDictionary<string, ThirdPartyHost>(StringComparer.Ordinal);
        foreach ((string key, JsonElement value) in hostFields)
        {
            hosts.Add(key, Host(key, value, origin, name, version, build, download));
        }

        return new(name, version, upstream, null, licenses, [], includeDirectories, [],
            new Dictionary<string, IReadOnlyList<string>>(StringComparer.Ordinal), consumerDefines, adapterHeaders, files, pragmas,
            Strings(fields["notes"], "notes"))
        {
            Kind = ThirdPartyKind.Binary,
            Binary = new(name, origin, build, sdk, minimumVersion, hosts, download, testPackage)
        };
    }

    private static ThirdPartySdkPackage SdkPackage(JsonElement element)
    {
        Dictionary<string, JsonElement> fields = Object(element, "sdk.package", ["url", "sha256", "size", "root"]);
        return new(PackageArchive(fields, "sdk.package"), RelativePath(Text(fields["root"], "sdk.package.root"), "sdk.package.root"));
    }

    private static ThirdPartyArchive PackageSource(JsonElement element) =>
        PackageArchive(Object(element, "package", ["url", "sha256", "size"]), "package");

    private static ThirdPartyArchive PackageArchive(Dictionary<string, JsonElement> fields, string label)
    {
        string sha256 = Text(fields["sha256"], label + ".sha256");
        if (!Sha256Text.IsMatch(sha256))
        {
            throw new FormatException($"{label}.sha256: must be 64 lowercase hex digits");
        }

        return new(Https(fields["url"], label + ".url"), sha256, Size(fields["size"], label + ".size"));
    }

    private static ThirdPartyDownload DownloadSource(JsonElement element)
    {
        Dictionary<string, JsonElement> fields = Object(element, "download", ["repository", "commit", "includeDirectories"]);
        string repository = Https(fields["repository"], "download.repository");
        string commit = Text(fields["commit"], "download.commit");
        if (!CommitText.IsMatch(commit))
        {
            throw new FormatException("download.commit: must be 40 lowercase hex digits (a pinned git commit)");
        }

        return new(repository, commit, Paths(fields["includeDirectories"], "download.includeDirectories", nonEmpty: true));
    }

    private static string VersionField(Dictionary<string, JsonElement> fields, string field, string? label = null)
    {
        label ??= field;
        if (!fields.TryGetValue(field, out JsonElement element))
        {
            throw new FormatException($"manifest: missing field '{label}'");
        }

        string value = Text(element, label);
        if (!VersionText.IsMatch(value))
        {
            throw new FormatException($"{label}: '{value}' must be a version of [0-9A-Za-z.+-] (it names release assets)");
        }

        return value;
    }

    private static ThirdPartyToolBuild ToolBuild(JsonElement element)
    {
        Dictionary<string, JsonElement> fields = Object(element, "build", ["tag", "revision", "source", "dependencies", "scripts", "patches"]);
        int revision = Integer(fields["revision"], "build.revision");
        if (revision < 1)
        {
            throw new FormatException("build.revision: must be at least 1");
        }

        ThirdPartyBuildInput source = BuildInput(fields["source"], "build.source", hasPath: false);
        var dependencies = new List<ThirdPartyBuildInput>();
        var paths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (JsonElement entry in Array(fields["dependencies"], "build.dependencies"))
        {
            ThirdPartyBuildInput input = BuildInput(entry, "build.dependencies[]", hasPath: true);
            if (!paths.Add(input.Path!))
            {
                throw new FormatException($"build.dependencies[].path: '{input.Path}' appears twice");
            }

            dependencies.Add(input);
        }

        IReadOnlyList<string> scripts = Paths(fields["scripts"], "build.scripts", nonEmpty: true);
        IReadOnlyList<string> patches = Paths(fields["patches"], "build.patches", nonEmpty: false);
        foreach (string script in scripts)
        {
            if (!script.StartsWith(BuildDirectory + "/", StringComparison.Ordinal) ||
                !BuildScriptExtensions.Any(extension => script.EndsWith(extension, StringComparison.Ordinal)))
            {
                throw new FormatException(
                    $"build.scripts: '{script}' must be a {string.Join(", ", BuildScriptExtensions)} file under {BuildDirectory}/");
            }
        }

        foreach (string patch in patches)
        {
            if (!patch.StartsWith(BuildDirectory + "/", StringComparison.Ordinal) || !patch.EndsWith(".patch", StringComparison.Ordinal))
            {
                throw new FormatException($"build.patches: '{patch}' must be a .patch file under {BuildDirectory}/");
            }
        }

        return new(Text(fields["tag"], "build.tag"), revision, source, dependencies, scripts, patches);
    }

    private static ThirdPartyBuildInput BuildInput(JsonElement element, string name, bool hasPath)
    {
        string[] required = hasPath ? ["path", "repository", "commit", "url", "sha256"] : ["repository", "commit", "url", "sha256"];
        Dictionary<string, JsonElement> fields = Object(element, name, required);
        string repository = Https(fields["repository"], name + ".repository");
        string url = Https(fields["url"], name + ".url");
        string commit = Text(fields["commit"], name + ".commit");
        if (!CommitText.IsMatch(commit))
        {
            throw new FormatException($"{name}.commit: must be 40 lowercase hex digits (a pinned git commit)");
        }

        string sha256 = Text(fields["sha256"], name + ".sha256");
        if (!Sha256Text.IsMatch(sha256))
        {
            throw new FormatException($"{name}.sha256: must be 64 lowercase hex digits");
        }

        string? path = hasPath ? RelativePath(Text(fields["path"], name + ".path"), name + ".path") : null;
        return new(path, repository, commit, url, sha256);
    }

    private static ThirdPartyHost Host(string key, JsonElement element, ThirdPartyBinaryOrigin origin, string name, string version,
        ThirdPartyToolBuild? build, ThirdPartyDownload? download)
    {
        string label = "hosts." + key;
        Dictionary<string, JsonElement> fields = origin == ThirdPartyBinaryOrigin.Build
            ? Object(element, label, ["archive", "files"])
            : Object(element, label, ["files"]);
        ThirdPartyArchive? archive = null;
        if (build is not null)
        {
            Dictionary<string, JsonElement> archiveFields = Object(fields["archive"], label + ".archive", ["url", "sha256", "size"]);
            string url = Https(archiveFields["url"], label + ".archive.url");
            string sha256 = Text(archiveFields["sha256"], label + ".archive.sha256");
            if (!Sha256Text.IsMatch(sha256))
            {
                throw new FormatException($"{label}.archive.sha256: must be 64 lowercase hex digits");
            }

            long size = Size(archiveFields["size"], label + ".archive.size");
            if (size == 0)
            {
                throw new FormatException($"{label}.archive.size: must be positive");
            }

            archive = new(url, sha256, size);
            string expected = ThirdPartyToolBuild.AssetName(name, version, build.Revision, key);
            if (archive.FileName != expected)
            {
                throw new FormatException($"{label}.archive.url: asset name must be '{expected}' (release asset naming rule)");
            }
        }

        var files = new List<ThirdPartyHostFile>();
        var paths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (JsonElement entry in Array(fields["files"], label + ".files"))
        {
            string item = label + ".files[]";
            Dictionary<string, JsonElement> fileFields = origin switch
            {
                ThirdPartyBinaryOrigin.Build => Object(entry, item, ["path", "sha256", "size", "role"], optionalFields: ["blake3"]),
                ThirdPartyBinaryOrigin.Sdk => Object(entry, item, ["path", "sdkPath", "sha256", "size", "role"],
                    optionalFields: ["blake3"]),
                ThirdPartyBinaryOrigin.Download => Object(entry, item, ["path", "url", "sha256", "size", "role"],
                    optionalFields: ["blake3", "runtimeLibrary"]),
                ThirdPartyBinaryOrigin.Package => Object(entry, item, ["path", "packagePath", "sha256", "size", "role"],
                    optionalFields: ["blake3"]),
                _ => Object(entry, item, ["path", "role"])
            };
            string path = RelativePath(Text(fileFields["path"], item + ".path"), item + ".path");
            if (!paths.Add(path))
            {
                throw new FormatException($"{item}.path: '{path}' appears twice (paths differing only by case are the same file)");
            }

            ThirdPartyFileRole role = Text(fileFields["role"], item + ".role") switch
            {
                "runtime" => ThirdPartyFileRole.Runtime,
                "redist" => ThirdPartyFileRole.Redist,
                "symbols" => ThirdPartyFileRole.Symbols,
                "tool" => ThirdPartyFileRole.Tool,
                "notice" => ThirdPartyFileRole.Notice,
                "header" => ThirdPartyFileRole.Header,
                "link" => ThirdPartyFileRole.Link,
                "test" => ThirdPartyFileRole.Test,
                string other => throw new FormatException(
                    $"{item}.role: '{other}' must be runtime, redist, symbols, tool, notice, header, link or test")
            };
            if (role is ThirdPartyFileRole.Header or ThirdPartyFileRole.Link && origin != ThirdPartyBinaryOrigin.Download)
            {
                throw new FormatException($"{item}.role: only a download binary has header and link files ('{path}')");
            }

            // 시험용 파일이 배포물에 들어갈 길을 여기서 막는다: test는 package 출처만, package 출처는 test와 라이선스 고지만 적는다.
            if (role == ThirdPartyFileRole.Test && origin != ThirdPartyBinaryOrigin.Package)
            {
                throw new FormatException($"{item}.role: only a package binary has test files ('{path}')");
            }

            if (origin == ThirdPartyBinaryOrigin.Package && role is not (ThirdPartyFileRole.Test or ThirdPartyFileRole.Notice))
            {
                throw new FormatException($"{item}.role: a package binary has only test and notice files ('{path}')");
            }

            if (origin == ThirdPartyBinaryOrigin.Build && role == ThirdPartyFileRole.Redist !=
                path.StartsWith(RedistDirectory + "/", StringComparison.Ordinal))
            {
                throw new FormatException($"{item}: a built binary keeps its redist files, and only them, under {RedistDirectory}/ ('{path}')");
            }

            if (origin == ThirdPartyBinaryOrigin.System)
            {
                if (role != ThirdPartyFileRole.Tool || path.Contains('/'))
                {
                    throw new FormatException($"{item}: a system tool lists only executable names with role \"tool\"");
                }

                files.Add(new(path, role, null, null, null));
                continue;
            }

            string sha256 = Text(fileFields["sha256"], item + ".sha256");
            if (!Sha256Text.IsMatch(sha256))
            {
                throw new FormatException($"{item}.sha256: '{path}' must be 64 lowercase hex digits");
            }

            string? blake3 = null;
            if (fileFields.TryGetValue("blake3", out JsonElement blake3Element))
            {
                blake3 = Text(blake3Element, item + ".blake3");
                if (!Sha256Text.IsMatch(blake3))
                {
                    throw new FormatException($"{item}.blake3: '{path}' must be 64 lowercase hex digits");
                }
            }

            string? sdkPath = origin == ThirdPartyBinaryOrigin.Sdk
                ? RelativePath(Text(fileFields["sdkPath"], item + ".sdkPath"), item + ".sdkPath")
                : null;
            string? packagePath = origin == ThirdPartyBinaryOrigin.Package
                ? RelativePath(Text(fileFields["packagePath"], item + ".packagePath"), item + ".packagePath")
                : null;
            string? fileUrl = null;
            if (download is not null)
            {
                // commit 고정 경로만 받는다: 브랜치·태그 URL은 같은 이름으로 다른 byte를 낼 수 있다(SHA 검사가 잡지만 원인이 흐려진다).
                fileUrl = Https(fileFields["url"], item + ".url");
                if (!fileUrl.Contains("/" + download.Commit + "/", StringComparison.Ordinal))
                {
                    throw new FormatException($"{item}.url: '{path}' must contain the pinned commit {download.Commit} as a path segment");
                }
            }

            bool? debugRuntime = null;
            if (fileFields.TryGetValue("runtimeLibrary", out JsonElement runtimeElement))
            {
                if (role != ThirdPartyFileRole.Link)
                {
                    throw new FormatException($"{item}.runtimeLibrary: only a link file names its C runtime ('{path}')");
                }

                debugRuntime = Text(runtimeElement, item + ".runtimeLibrary") switch
                {
                    "debug" => true,
                    "release" => false,
                    string other => throw new FormatException($"{item}.runtimeLibrary: '{other}' must be debug or release")
                };
            }

            files.Add(new(path, role, sha256, Size(fileFields["size"], item + ".size"), sdkPath, blake3, fileUrl, debugRuntime, packagePath));
        }

        if (files.Count == 0)
        {
            throw new FormatException($"{label}.files: must list at least one file");
        }

        if (origin == ThirdPartyBinaryOrigin.Sdk && files.Count != 1)
        {
            // 저장소 디렉터리 이름이 그 파일의 SHA-256이다(내용 주소). 파일이 더 필요하면 manifest를 나눈다.
            throw new FormatException($"{label}.files: an SDK binary copies exactly one file");
        }

        if (download is null)
        {
            return new(key, archive, files, origin == ThirdPartyBinaryOrigin.Package ? ThirdPartyHost.ListDigest(files) : null);
        }

        // include 디렉터리마다 그 아래 header 파일이 있어야 한다(빈 include는 오타다).
        foreach (string include in download.IncludeDirectories)
        {
            if (!files.Any(file => file.Role == ThirdPartyFileRole.Header && file.Path.StartsWith(include + "/", StringComparison.Ordinal)))
            {
                throw new FormatException($"{label}.files: no header file under download.includeDirectories '{include}'");
            }
        }

        return new(key, null, files, ThirdPartyHost.ListDigest(files));
    }

    private static string Https(JsonElement element, string name)
    {
        string url = Text(element, name);
        if (!url.StartsWith("https://", StringComparison.Ordinal) || url.EndsWith('/'))
        {
            throw new FormatException($"{name}: must be an https URL naming a resource");
        }

        return url;
    }

    private static long Size(JsonElement element, string name) =>
        element.ValueKind == JsonValueKind.Number && element.TryGetInt64(out long value) && value >= 0
            ? value
            : throw new FormatException($"{name}: must be a non-negative 64-bit integer");
}

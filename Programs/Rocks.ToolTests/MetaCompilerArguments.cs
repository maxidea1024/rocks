namespace Rocks.ToolTests;

// MetaCompiler 모듈 모드의 단일 헤더 probe 인자다(Docs/Design/ReflectionFoundations.ko.md 1.3절). 모듈 이름은 Probe,
// 출력 루트는 <directory>/meta, descriptor는 출력 루트 밖의 <directory>/Probe.rocksmeta.json이다. 생성 헤더는
// <출력 루트>/Public/<철자에서 .h를 .generated.h로 바꾼 경로>, 타입별 생성 소스(본문)는 <출력 루트>/Source/Public/<철자에서 .h를
// .generated.cpp로 바꾼 경로>, 모듈 생성 소스는 <출력 루트>/Source/Probe.module.generated.cpp다.
// 시험은 빌드 없이 MetaCompiler만 실행하므로 --verify-sources로 생성 소스(타입별 본문·등록 함수 정의)도 게시 전에 컴파일하게 한다
// (Docs/Design/ReflectionGeneratedSources.ko.md 7절 — 빌드에서는 그 모듈의 compile action이 한다). 시험 스위트가 MetaCompiler를 여럿 함께
// 띄우므로 한 실행의 검증 컴파일은 하나씩 돌린다(--jobs 1).
internal static class MetaCompilerArguments
{
    public const string Module = "Probe";

    public static string OutputRoot(string directory) => Path.Combine(directory, "meta");

    public static string Descriptor(string directory) => Path.Combine(directory, Module + ".rocksmeta.json");

    // Sparks binding schema(Docs/Design/SparksBinding.ko.md B2)는 descriptor 옆이다. 빌드처럼 늘 넘긴다.
    public static string BindingSchema(string directory) => Path.Combine(directory, Module + ".sparkbind.json");

    public static string GeneratedPath(string directory, string include) =>
        Path.Combine(OutputRoot(directory), "Public", include[..^2] + ".generated.h");

    // 타입별 생성 소스(그 헤더의 타입 본문 — Schema·Ops·Register·정적 검사)의 경로다.
    public static string GeneratedSourcePath(string directory, string include) =>
        Path.Combine(OutputRoot(directory), "Source", "Public", include[..^2] + ".generated.cpp");

    public static string AggregatePath(string directory) =>
        Path.Combine(OutputRoot(directory), "Public", Module, Module + ".module.generated.h");

    // 생성 소스도 검증 컴파일하게 하는 MetaCompiler 옵션이다.
    public const string VerifySources = "--verify-sources";

    // 한 MetaCompiler 실행이 함께 돌리는 검증 컴파일 수다(--jobs 값).
    public const string VerifyJobs = "1";

    public static string ModuleSourcePath(string directory, string module = Module) =>
        Path.Combine(OutputRoot(directory), "Source", module + ".module.generated.cpp");

    // 시험 묶음의 메타 앞단이다(--meta-frontend=clang|header — Docs/Design/ReflectionHeaderParser.ko.md HP5). null이면 MetaCompiler 기본(clang)이다.
    // 시험 환경은 허용 목록으로 걸러지므로(NativeEnvironment) 환경 변수가 아니라 인자로 넘긴다.
    public static string? FrontEnd { get; set; }

    // 시험 하나가 앞단을 고정할 때 Probe 환경 사전에 두는 key다(새 앞단만 내는 진단).
    public const string FrontEndOverride = "ROCKS_META_FRONTEND";

    // MetaCompiler 생성 실행에 붙일 앞단 인자다: 시험의 고정(overrides) → 묶음 옵션 → 없음.
    public static IEnumerable<string> FrontEndArguments(IReadOnlyDictionary<string, string?>? overrides = null) =>
        (overrides is not null && overrides.TryGetValue(FrontEndOverride, out string? fixedFrontEnd) && fixedFrontEnd is { Length: > 0 } ? fixedFrontEnd : FrontEnd)
            is string value ? ["--frontend=" + value] : [];

    // module은 생성할 모듈 이름이다(Binds 시험은 CoreTypeBindings로 실행한다). descriptor 경로는 모듈과 무관하게 같다.
    public static string[] Single(string directory, string input, string include, string module = Module) =>
        ["--module", module, "--input", input, "--include", include, "--output-root", OutputRoot(directory), "--descriptor", Descriptor(directory),
            "--binding-schema", BindingSchema(directory), VerifySources, "--jobs", VerifyJobs];
}

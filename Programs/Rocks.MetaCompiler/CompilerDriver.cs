using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using Rocks.Tooling.Common;

namespace Rocks.MetaCompiler;

// 생성물이 놓이는 출력 루트 아래 자리다. Public·Private은 모듈의 생성 include 루트이고 Source는 생성 소스 디렉터리다(include 루트가
// 아니다 — Docs/Design/ReflectionGeneratedSources.ko.md 6.1절).
internal enum GeneratedRoot { Public, Private, Source }

internal static class CompilerDriver
{
    // 테스트 주입점은 명세 변경 시점을 결정적으로 검증하기 위한 내부 경계다.
    internal static async Task RunAsync(CompilerOptions options, Action? afterManifestRead = null,
        Action? beforeManifestVerification = null)
    {
        string? repository = FindRoot();
        string root = repository ?? Directory.GetCurrentDirectory();
        MetaRunRecorder? recorder = MetaRunRecorder.Current;
        recorder?.Mark("environment");
        // 자기 출력은 입력이 아니다(Docs/Design/BuildReuse 2.4절 제외 규칙).
        recorder?.Exclude(options.OutputRoot);
        foreach (ModuleInput input in options.Inputs)
        {
            if (!File.Exists(input.Path))
            {
                throw new MetadataException($"input header not found: {input.Path}", "RMC1000", "Pass an existing input header.");
            }

            if (input.Path.IndexOfAny(['\r', '\n', '"']) >= 0)
            {
                throw new MetadataException("unsupported input path spelling", "RMC1000");
            }
        }

        // 리플렉션 선언의 조건 블록 규칙(Docs/Design/BuildTargets 3.4절 BD6 — RMC2501)은 Clang 실행 전에 원문으로 본다.
        ConditionalScan scan = ConditionalScan.Scan(options.Inputs);
        // 새 앞단의 빌드 경로(--verify-sources 없음)는 clang을 돌리지 않으므로 네이티브 환경(컴파일러 런타임 탐침 포함)·컴파일러 해석·인자 검사를 하지 않는다
        // (Docs/Design/ReflectionHeaderParser.ko.md HP7c — 모듈마다 프로세스 기동 비용). 컴파일러 이름은 usize 데이터 모델(clang-cl 여부)에만 쓴다.
        bool clangFree = options.FrontEnd == MetaFrontEnd.Header && !options.VerifySources;
        Dictionary<string, string?> environment = clangFree ? new(StringComparer.OrdinalIgnoreCase) : await NativeEnvironment.CreateAsync(options.Compiler);
        string compiler = clangFree ? options.Compiler ?? (OperatingSystem.IsWindows() ? "clang-cl" : "clang++")
            : NativeEnvironment.FindExecutable(options.Compiler ?? (OperatingSystem.IsWindows() ? "clang-cl" : "clang++"), environment);
        bool clangCl = Path.GetFileNameWithoutExtension(compiler).Contains("clang-cl", StringComparison.OrdinalIgnoreCase);
        // 기본 config 파일을 끄는 --no-default-config는 고정 인자에 넣지 않는다: 네이티브 프로필(--clang-arg)이 toolchain discovery가 그
        // 인자를 받는다고 확인한 컴파일러일 때만 그것을 싣고(접두 없음 — clang-cl도 직접 받는다), 아래 명령이 ClangArguments를 그대로
        // 이어 붙인다. 받지 않는 컴파일러에 무조건 넣으면 MetaCompiler만 실패한다.
        List<string> arguments = clangCl
            ? ["/nologo", "/TP", "/utf-8", "/clang:-std=c++23", "/W4", "/WX", "/GR-", "/EHs-c-", "/Zc:__cplusplus", "/clang:-fsyntax-only", "/clang:-Xclang", "/clang:-ast-dump=json"]
            : ["-x", "c++", "-std=c++23", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-fno-exceptions", "-fno-rtti", "-fsyntax-only", "-Xclang", "-ast-dump=json"];
        // 실제 빌드가 include 문맥을 제공하면 그 순서를 그대로 사용한다. 저장소 전체 헤더를 몰래
        // 추가하여 선언되지 않은 모듈 의존성을 통과시키지 않는다. 자동 탐색은 standalone fallback뿐이다.
        List<string> includes;
        if (options.IncludeDirectories.Count != 0)
        {
            includes = options.IncludeDirectories.Select(Path.GetFullPath).ToList();
        }
        else
        {
            // 단독 실행의 자동 탐색이다. 빌드는 늘 --include-dir를 넘기므로 이 열거는 의존 기록에 담지 않고 기록할 수 없다고 알린다.
            recorder?.NoteUnrecordable("standalone include discovery (no --include-dir)");
            IEnumerable<string> engineModules = repository is null ? [] : Directory.EnumerateDirectories(Path.Combine(repository, "Core", "Source", "Runtime"));
            includes = engineModules.Select(path => Path.Combine(path, "Public")).Where(Directory.Exists)
                .Order(StringComparer.Ordinal).Append(root).Concat(options.Inputs.Select(input => Path.GetDirectoryName(input.Path)!)).Distinct().ToList();
        }

        if (!clangFree)
        {
            await ValidateCompilerArgumentsAsync(options.ClangArguments, clangCl, root, environment);
        }

        // 모듈 정의 헤더는 모든 Clang 실행(AST·탐침·검증 컴파일)에 강제 include한다 — native compile과 같은 파일이다.
        // 타깃 매크로는 메타 컴파일러가 정한다(Docs/Design/BuildTargets 3.4절 BS2c): 모든 Clang 실행이 에디터 조합이고, 두 변형 비교만 게임 조합으로
        // 한 번 더 돈다. 그래서 생성물·descriptor·명세는 타깃과 무관한 합집합이다.
        List<string> clangArguments = [.. options.ClangArguments, .. TargetMacroArguments(clangCl, editor: true),
            .. options.DefinitionsHeader is null ? [] : clangCl ? new[] { "/FI" + options.DefinitionsHeader } : ["-include", options.DefinitionsHeader]];
        foreach (ModuleInput input in options.Inputs)
        {
            ValidateIncludeBinding(input.Path, input.Include, includes);
        }

        void AddIncludes(List<string> command, IEnumerable<string> directories)
        {
            foreach (string path in directories)
            {
                if (clangCl)
                {
                    command.Add("/I" + path);
                }
                else
                {
                    command.Add("-I");
                    command.Add(path);
                }
            }
        }

        // 검증 컴파일은 같은 플래그에 include만 바꿔 쓴다(AST dump 제외).
        List<string> validationArguments = arguments.Where(argument => argument is not ("/clang:-Xclang" or "/clang:-ast-dump=json" or "-Xclang" or "-ast-dump=json")).ToList();
        // 탐침(NATIVE 판정·레코드 닫힘)은 include 검색 순서에서 이 모듈의 출력(생성) 루트를 뺀다 — 이번 실행이 만드는 중인 생성 헤더가
        // 깨끗한 빌드에서는 없고 출력을 유지한 빌드에서는 낡은 채 있어, 그것을 (public 헤더를 거쳐) include하는 헤더의 판정이 빌드
        // 상태에 따라 갈리지 않게 한다.
        List<string> probeIncludeArguments = [.. arguments];
        StringComparer probePathComparer = OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;
        string[] ownOutputRoots = [Path.Combine(options.OutputRoot, "Public"), Path.Combine(options.OutputRoot, "Private")];
        AddIncludes(probeIncludeArguments, includes.Where(directory => !ownOutputRoots.Contains(Path.TrimEndingDirectorySeparator(directory), probePathComparer)));
        probeIncludeArguments.AddRange(clangArguments);
        AddIncludes(arguments, includes);
        arguments.AddRange(clangArguments);
        arguments.Add("-");
        // 모듈의 리플렉션 헤더 전부를 한 번역 단위로 읽는다(같은 모듈 안 헤더 사이의 base·참조가 풀린다).
        string unit = string.Concat(options.Inputs.Select(input => $"#include \"{input.Path.Replace('\\', '/')}\"\n"));
        // 앞단 선택(--frontend — Docs/Design/ReflectionHeaderParser.ko.md HP5): header면 clang AST 대신 새 앞단(UHT식 헤더 파서)이 모델을 짓는다.
        bool headerFrontEnd = options.FrontEnd == MetaFrontEnd.Header;
        recorder?.Mark("ast");
        ProcessResult compiled = headerFrontEnd ? new ProcessResult(0, "", "")
            : await ClangInvocation.RunAsync(new(compiler, arguments, root, environment, ValidateGeneratedCode(unit), TimeSpan.FromMinutes(2),
                CompactUtf8Output: true), clangCl);
        if (compiled.ExitCode != 0 || compiled.StdErr.Contains("warning:", StringComparison.OrdinalIgnoreCase))
        {
            if (compiled.ExitCode != 0 && ArrayElementFailure(compiled, options.Inputs, root) is MetadataException converted)
            {
                throw converted;
            }

            throw new MetadataException("Clang rejected reflection input:\n" + compiled.StdErr, "RMC3000",
                "Fix the Clang diagnostic at the reported source location. Place ROCKS_CLASS before class or struct; do not suppress or downgrade warnings.");
        }

        (Dictionary<string, ClassModel> imported, List<string> importedModules) = LoadImports(options.Imports, options.Module);
        string? ResolveHeader(string spelling)
        {
            foreach (string directory in includes)
            {
                string candidate = Path.GetFullPath(Path.Combine(directory, spelling));
                bool exists = File.Exists(candidate);
                recorder?.NoteExists(candidate, exists);
                if (exists)
                {
                    return CanonicalPath.Resolve(candidate);
                }
            }

            return null;
        }

        byte[]? identitySnapshot = options.IdentityManifest is null ? null : ReadIdentitySnapshot(options.IdentityManifest);
        afterManifestRead?.Invoke();
        StableIdManifest? manifest = options.IdentityManifest is null ? null : StableIdManifest.Load(options.IdentityManifest);
        VerifyIdentitySnapshot(options.IdentityManifest, identitySnapshot);
        recorder?.Mark("parse");
        var parser = new ClangAstParser(options.Inputs, manifest, imported, ResolveHeader, options.RequireGeneratedBody, options.Module);
        SchemaModel schema;
        try
        {
            Dictionary<string, ClassModel> declared = headerFrontEnd
                ? HeaderFrontEnd.Build(options.Inputs, manifest, imported, options.Module, options.RequireGeneratedBody, DataModelOf(clangCl, clangArguments))
                : parser.Parse(compiled.Utf8StdOut, "parse");
            // AST JSON은 수십–수백 MB다. 게임 조합의 AST를 읽는 동안 함께 들고 있지 않는다.
            compiled = compiled with { Utf8StdOut = default };
            CheckBindsModule(declared, options.Module);
            long placementStart = System.Diagnostics.Stopwatch.GetTimestamp();
            // EditorOnly 필드와 #if ROCKS_WITH_EDITOR_DATA 블록의 양방향 일치(RMC2502)와 두 변형 비교(RMC2503 — 어휘 스캔을 빠져나간 조건을 잡는다).
            CheckEditorOnlyPlacement(declared, scan);
            recorder?.AddTime("parse.editorOnlyPlacement", System.Diagnostics.Stopwatch.GetTimestamp() - placementStart);
            if (!headerFrontEnd)
            {
                List<string> gameArguments = [.. arguments.Select(argument => GameVariantArgument(argument, clangCl))];
                recorder?.Mark("game-ast");
                long gameClangStart = System.Diagnostics.Stopwatch.GetTimestamp();
                ProcessResult gameCompiled = await ClangInvocation.RunAsync(new(compiler, gameArguments, root, environment, ValidateGeneratedCode(unit), TimeSpan.FromMinutes(2),
                CompactUtf8Output: true), clangCl);
                recorder?.AddTime("game.clang", System.Diagnostics.Stopwatch.GetTimestamp() - gameClangStart);
                if (gameCompiled.ExitCode != 0 || gameCompiled.StdErr.Contains("warning:", StringComparison.OrdinalIgnoreCase))
                {
                    throw new MetadataException("Clang rejected reflection input without editor data (ROCKS_WITH_EDITOR=0, ROCKS_WITH_EDITOR_DATA=0):\n" +
                        gameCompiled.StdErr, "RMC2503",
                        "Put every use of an EditorOnly member in '#if ROCKS_WITH_EDITOR_DATA' (Docs/Design/BuildTargets section 3.4).");
                }

                Dictionary<string, ClassModel> gameDeclared = new ClangAstParser(options.Inputs, manifest, imported, ResolveHeader, options.RequireGeneratedBody,
                    options.Module).Parse(gameCompiled.Utf8StdOut, "game-parse");
                long compareStart = System.Diagnostics.Stopwatch.GetTimestamp();
                CompareVariants(declared, gameDeclared);
                recorder?.AddTime("game.compareVariants", System.Diagnostics.Stopwatch.GetTimestamp() - compareStart);
                // 형식 철자는 첫 실행 JSON의 qualType·desugaredQualType이 아니라 정규 형식 탐침이 돌려준 Clang 정규 철자로 판단한다
                // (Docs/Design/ClangVersionSupport.ko.md 4절 — Clang 22는 한정 없이 쓴 비템플릿 레코드의 desugar 철자를 내지 않는다). 1단계는
                // PROPERTY·NATIVE 형식, C 배열 원소·크기, base이고, 레코드 닫힘은 NATIVE 멤버가 값으로 닿는 레코드를 따라가 강한 참조·WorldOnly
                // 형질 경로를 본다(검증보다 먼저 — WorldOnly 경로가 형질 계산에 들어간다).
                recorder?.Mark("probes");
                List<string> canonicalArguments = [.. arguments.Take(arguments.Count - 1)];
                canonicalArguments.AddRange(clangCl ? ["/w", "/clang:-Xclang", "/clang:-ast-dump-filter=" + CanonicalTypeProbe.Filter] : ["-w", "-Xclang", "-ast-dump-filter=" + CanonicalTypeProbe.Filter]);
                canonicalArguments.Add("-");
                await parser.CanonicalizeAsync(declared, new ClangProbe.Session<string>(options.Inputs.Count,
                    extra => ClangInvocation.RunAsync(new(compiler, canonicalArguments, root, environment, ValidateGeneratedCode(unit + extra), TimeSpan.FromMinutes(2)), clangCl),
                    CanonicalTypeProbe.Read));
                List<string> closureArguments = [.. probeIncludeArguments];
                closureArguments.AddRange(clangCl ? ["/w", "/clang:-Xclang", "/clang:-ast-dump-filter=" + CanonicalTypeProbe.Filter] : ["-w", "-Xclang", "-ast-dump-filter=" + CanonicalTypeProbe.Filter]);
                closureArguments.Add("-");
                await parser.VerifyNativeMembersAsync(declared, new ClangProbe.Session<string>(options.Inputs.Count,
                    extra => ClangInvocation.RunAsync(new(compiler, closureArguments, root, environment, ValidateGeneratedCode(unit + extra), TimeSpan.FromMinutes(2)), clangCl),
                    CanonicalTypeProbe.Read), () => ModulePublicHeaders(options));
                // Binds 미러의 실제 타입 철자는 문자열로 비교하지 않고 같은 번역 단위에 별칭을 붙인 두 번째 Clang 실행으로
                // 정규화한다(Docs/Design/ReflectionFoundations.ko.md 4.6절 Binds). 필드 형식 해석이 그 철자를 쓰므로 검증 전에 한다.
                List<string> bindsArguments = [.. arguments.Take(arguments.Count - 1)];
                bindsArguments.AddRange(clangCl ? ["/clang:-Xclang", "/clang:-ast-dump-filter=rocksBinds_"] : ["-Xclang", "-ast-dump-filter=rocksBinds_"]);
                bindsArguments.Add("-");
                await ResolveBindsAsync(declared, options.Module, options.Inputs.Count,
                    extra => ClangInvocation.RunAsync(new(compiler, bindsArguments, root, environment, ValidateGeneratedCode(unit + extra), TimeSpan.FromMinutes(2)), clangCl));
                // Binds enum 미러는 실제 enum의 열거자 목록(첫 실행의 AST)과 1:1이어야 한다(RMC2401).
                parser.VerifyEnumMirrors(declared.Values);
                // Within="…" 철자도 Binds처럼 별칭을 붙인 Clang 실행으로 정규 이름을 얻는다(리플렉션 B9h2 — Within이 없으면 실행하지 않는다).
                List<string> withinArguments = [.. arguments.Take(arguments.Count - 1)];
                withinArguments.AddRange(clangCl ? ["/w", "/clang:-Xclang", "/clang:-ast-dump-filter=rocksWithin_"] : ["-w", "-Xclang", "-ast-dump-filter=rocksWithin_"]);
                withinArguments.Add("-");
                await ResolveWithinAsync(declared,
                    extra => ClangInvocation.RunAsync(new(compiler, withinArguments, root, environment, ValidateGeneratedCode(unit + extra), TimeSpan.FromMinutes(2)), clangCl));
                // SubobjectClass 교체 형 철자도 같은 방식으로 푼다(Docs/Design/Prefab 16.40절 — 교체가 없으면 실행하지 않는다).
                List<string> subobjectClassArguments = [.. arguments.Take(arguments.Count - 1)];
                subobjectClassArguments.AddRange(clangCl
                    ? ["/w", "/clang:-Xclang", "/clang:-ast-dump-filter=rocksSubobjectClass_"]
                    : ["-w", "-Xclang", "-ast-dump-filter=rocksSubobjectClass_"]);
                subobjectClassArguments.Add("-");
                await ResolveSubobjectClassesAsync(declared,
                    extra => ClangInvocation.RunAsync(new(compiler, subobjectClassArguments, root, environment, ValidateGeneratedCode(unit + extra),
                        TimeSpan.FromMinutes(2)), clangCl));
            }
            // 앞단 비교 자료(Docs/Design/ReflectionHeaderParser.ko.md HP2 — 환경 변수가 있을 때만, 결과에 영향 없음).
            FrontEndModelDump.WriteIfRequested("clang", options, declared);
            schema = SchemaValidator.Validate(declared, imported, options.EngineModule);
            CheckEditorOnlyStructMembers(schema);
        }
        catch (Exception error) when (error is JsonException or KeyNotFoundException or InvalidOperationException or FormatException)
        {
            throw new MetadataException("unsupported Clang AST shape: " + error.Message, "RMC2001",
                "Use the supported Clang/toolchain and metadata subset; add a reviewed parser case before accepting a new AST shape.");
        }

        // Sparks 노출(상속·끊기)과 노출 규칙이다(Docs/Design/SparksBinding.ko.md — descriptor가 실효 노출 flag를 싣는다). AST 모양 예외 변환
        // 밖에서 부른다(이름 테이블 적재 실패가 RMC2001로 바뀌지 않게).
        SparksBinding.Resolve(schema, SparksNames.Load());
        foreach (ClassModel type in schema.Ordered)
        {
            // 의존 모듈이 이미 리플렉션한 이름을 이 모듈이 다시 정의하면(헤더를 include하지 않은 재정의) 한 프로그램에서
            // 두 정의가 되므로 거부한다.
            if (imported.TryGetValue(type.Name, out ClassModel? other))
            {
                throw new MetadataException($"reflected type {type.Name} is declared by this module and by imported module {other.Module}", "RMC2004",
                    "Keep each reflected type in exactly one module; include the owning module's header instead of redeclaring it.").At(type.Site);
            }

            if (!type.Private && schema.Classes.TryGetValue(type.Base, out ClassModel? ownBase) && ownBase.Private)
            {
                throw new MetadataException($"{type.Name}: public reflected type derives from private type {ownBase.Name}", "RMC2006",
                    "Move the base to a public header or make the derived type private.").At(type.Site);
            }

            // public 클래스는 이 모듈의 private interface를 구현할 수 없다(Docs/Design/InterfaceReflection.ko.md IR-D4 — public 헤더가
            // private 헤더를 include해야 상속할 수 있다, 다른 모듈의 파생이 컴파일되지 않는다).
            if (!type.Private && type.Interfaces.FirstOrDefault(name => schema.Classes.TryGetValue(name, out ClassModel? own) && own.Private) is string privateInterface)
            {
                throw new MetadataException($"{type.Name}: public reflected type implements private interface {privateInterface}", "RMC2006",
                    "Move the interface to a public header or make the class private.").At(type.Site);
            }

            // public 타입의 enum·struct 필드는 public 타입이어야 한다. public 집계는 private enum·struct를 등록하지 않고
            // (등록이 NotFound가 된다), public 생성 헤더는 private 생성 헤더를 include할 수 없다. NATIVE 멤버의 직접
            // 타입인 struct도 생성 헤더가 include하므로 같다.
            // 배열 필드의 원소 enum·struct도 같다(대상 종류가 원소 종류다).
            // 이벤트 인자 칸도 같다(파생 모듈이 상속 이벤트의 연산 테이블·인자 schema를 다시 낸다 — EventReflection ED18).
            FieldModel? privateValue = type.Private ? null : type.OwnFields.Concat(type.OwnFields.SelectMany(field => field.EventParameters)).FirstOrDefault(field =>
                (ValueKindTable.Has(field.TargetKind, ValueKindProperty.RequiresTargetId) || field.TargetKind == "InstancedStruct") &&
                field.Reference is not null && schema.Classes.TryGetValue(field.Reference, out ClassModel? target) && target.Private);
            if (privateValue is not null)
            {
                // InstancedStruct<Base>의 Base(리플렉션 B9k)도 struct다.
                string what = privateValue.TargetKind == "InstancedStruct" ? "struct" : privateValue.TargetKind.ToLowerInvariant();
                throw new MetadataException($"{type.Name}::{privateValue.Name}: public reflected type uses private {what} {privateValue.Reference}", "RMC2006",
                    $"Move the {what} to a public header or make the using type private.").At(privateValue.Site);
            }

            NativeMemberModel? privateNative = type.Private ? null : type.NativeMembers.FirstOrDefault(native => native.Struct is not null &&
                schema.Classes.TryGetValue(native.Struct, out ClassModel? target) && target.Private);
            if (privateNative is not null)
            {
                throw new MetadataException($"{type.Name}::{privateNative.Name}: public reflected type holds private struct {privateNative.Struct}", "RMC2006",
                    "Move the struct to a public header or make the using type private.").At(privateNative.Site);
            }
        }

        // ROCKS_NATIVE 멤버의 직접 타입이 Object 파생 클래스를 가리키는지는 같은 번역 단위 끝에 탐침을 붙인 Clang 실행이
        // 판정한다(NativeMemberProbe — Binds 해석처럼 탐침 선언만 덤프한다). 탐침 실행은 경고를 끈다: 경고는 첫 실행과 실제
        // 빌드가 이미 강제하고, 탐침 코드의 경고가 판정을 막지 않게 한다. include는 첫 실행에서 이 모듈 출력 루트를 뺀 순서다.
        // 새 앞단은 이 탐침을 돌리지 않는다(clang 실행 없음 — Docs/Design/ReflectionHeaderParser.ko.md 6.4절의 선언 기반 검사가 HP4에서 대신한다. 그 전까지는
        // 검증 체인의 shadow 빌드가 clang 앞단으로 이 판정을 한다 — 9절 HP5).
        if (!headerFrontEnd)
        {
            recorder?.Mark("probes");
            List<string> probeArguments = [.. probeIncludeArguments];
            probeArguments.AddRange(clangCl ? ["/w", "/clang:-Xclang", "/clang:-ast-dump-filter=rocksProbe_"] : ["-w", "-Xclang", "-ast-dump-filter=rocksProbe_"]);
            probeArguments.Add("-");
            await NativeMemberProbe.VerifyAsync(schema.Ordered, options.Inputs.Count, () => ModulePublicHeaders(options),
                extra => ClangInvocation.RunAsync(new(compiler, probeArguments, root, environment, ValidateGeneratedCode(unit + extra), TimeSpan.FromMinutes(2)), clangCl));
        }

        // 생성물: 입력 헤더마다 생성 헤더(선언·형질·inline Trace)와 생성 소스(본문) 한 쌍, public·private 모듈 생성 헤더(등록 함수
        // 선언), 모듈 생성 소스(등록 함수 정의), descriptor. 생성 소스는 출력 루트의 Source 아래이고 include 루트가 아니다
        // (Docs/Design/ReflectionGeneratedSources.ko.md 5·6.1절).
        List<(string Path, string Text, GeneratedRoot Root)> outputs = [];
        foreach (ModuleInput input in options.Inputs)
        {
            (string header, string source) = CppEmitter.Emit(schema, input, options.Module);
            outputs.Add((options.OutputPath(input), header, input.Private ? GeneratedRoot.Private : GeneratedRoot.Public));
            outputs.Add((options.SourcePath(input), source, GeneratedRoot.Source));
        }

        if (options.Inputs.Any(input => !input.Private))
        {
            outputs.Add((options.AggregatePath(false), CppEmitter.EmitModuleHeader(options.Module, false), GeneratedRoot.Public));
        }

        if (options.Inputs.Any(input => input.Private))
        {
            outputs.Add((options.AggregatePath(true), CppEmitter.EmitModuleHeader(options.Module, true), GeneratedRoot.Private));
        }

        outputs.Add((options.ModuleSourcePath, CppEmitter.EmitModuleSource(options.Module, schema, options.Inputs, importedModules), GeneratedRoot.Source));

        foreach ((string _, string text, GeneratedRoot _) in outputs)
        {
            ValidateGeneratedCode(text);
        }

        // 생성 코드는 서식하지 않는다(Docs/Design/ReflectionHeaderParser.ko.md HPD16 — 생성기의 줄 단위 출력을 그대로 쓴다, UE UHT와 같다).
        UTF8Encoding utf8 = new(false, true);
        List<(string Path, byte[] Bytes, GeneratedRoot Root)> formattedOutputs = [.. outputs.Select(output => (output.Path, utf8.GetBytes(output.Text), output.Root))];

        // C++ 생성/소멸·noexcept·private friend·typed accessor의 실제 제약을 출력 게시 전에 검사한다. 소비자가
        // 생성 헤더를 하나씩 include하므로 헤더마다 따로 컴파일한다. 생성물은 임시 루트에 두고, include 검색 순서에서
        // 출력 루트(Public·Private)가 있던 자리를 그 임시 루트로 바꾼다 — 소비자와 같은 순서로 풀리고 이전 실행의 낡은
        // 게시본을 보지 않는다. 검색 순서에 출력 루트가 없으면(단독 실행) 맨 앞에 둔다.
        // 생성 소스(타입별 본문·등록 함수 정의)는 여기서 컴파일하지 않는다 — 빌드가 그 모듈의 compile action으로 컴파일해 검증한다
        // (병렬이고 내용 key로 캐시된다, Docs/Design/ReflectionGeneratedSources.ko.md 7절). 그래서 빌드 경로의 게시 전 검증은 생성 헤더의
        // 선언·형질·inline Trace까지다. --verify-sources를 주면 빌드 없이 쓰는 호출자(단독 실행·--check·도구 시험)를 위해 생성 소스도 같은
        // 인자로 구문 검사하고, 본문의 계약 위반(생성·소멸 noexcept, 접근 권한, 정적 검사)을 지금까지처럼 RMC3000으로 거부한다.
        // 검증 컴파일은 생성물마다 독립이므로 --jobs 수만큼 함께 돌린다. 실패는 끝난 순서가 아니라 생성물 순서에서 가장 앞선 것을 알린다.
        recorder?.Mark("validate");
        string validationRoot = Path.Combine(Path.GetDirectoryName(options.OutputRoot)!, ".rocks-meta-validation-" + Guid.NewGuid().ToString("N"));
        // 검증 임시 디렉터리(검증용 생성물 사본·check-*.cpp)는 의존 기록에 적지 않는다(Docs/Design/BuildReuse 2.4절).
        recorder?.Exclude(validationRoot);
        string outputPublic = Path.Combine(options.OutputRoot, "Public");
        string outputPrivate = Path.Combine(options.OutputRoot, "Private");
        StringComparer pathComparer = OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;
        // 끝 구분자가 붙은 --include-dir도 같은 디렉터리로 본다(탐침의 출력 루트 제외와 같은 비교).
        List<string> validationIncludes = includes.Select(directory =>
            pathComparer.Equals(Path.TrimEndingDirectorySeparator(directory), outputPublic) ? Path.Combine(validationRoot, "Public")
            : pathComparer.Equals(Path.TrimEndingDirectorySeparator(directory), outputPrivate) ? Path.Combine(validationRoot, "Private")
            : directory).ToList();
        if (!includes.Any(directory => pathComparer.Equals(Path.TrimEndingDirectorySeparator(directory), outputPublic) ||
                pathComparer.Equals(Path.TrimEndingDirectorySeparator(directory), outputPrivate)))
        {
            validationIncludes.InsertRange(0, [Path.Combine(validationRoot, "Public"), Path.Combine(validationRoot, "Private")]);
        }

        AddIncludes(validationArguments, validationIncludes);
        validationArguments.AddRange(clangArguments);
        try
        {
            foreach ((string path, byte[] bytes, GeneratedRoot _) in formattedOutputs)
            {
                string relative = Path.GetRelativePath(options.OutputRoot, path);
                string staged = Path.Combine(validationRoot, relative);
                Directory.CreateDirectory(Path.GetDirectoryName(staged)!);
                File.WriteAllBytes(staged, bytes);
            }

            Directory.CreateDirectory(Path.Combine(validationRoot, "Public"));
            Directory.CreateDirectory(Path.Combine(validationRoot, "Private"));
            List<(string Relative, string Source)> validations = [];
            foreach ((string path, byte[] _, GeneratedRoot outputRoot) in formattedOutputs)
            {
                if (outputRoot == GeneratedRoot.Source)
                {
                    if (options.VerifySources)
                    {
                        // 생성 소스는 임시 루트에 둔 파일을 그대로 컴파일한다(include 루트가 아니라 include로 열 수 없다).
                        string staged = Path.GetRelativePath(options.OutputRoot, path);
                        validations.Add((staged.Replace('\\', '/'), Path.Combine(validationRoot, staged)));
                    }

                    continue;
                }

                // 새 앞단의 빌드 경로(--verify-sources 없음)는 생성 헤더도 검증 컴파일하지 않는다: 생성 소스의 본 컴파일이 자기 생성 헤더를 맨 앞에 include해
                // 같은 계약(헤더 자립성·생성 검사)을 확인한다(Docs/Design/ReflectionHeaderParser.ko.md 2.7절).
                if (headerFrontEnd && !options.VerifySources)
                {
                    continue;
                }

                string relative = Path.GetRelativePath(Path.Combine(options.OutputRoot, outputRoot == GeneratedRoot.Private ? "Private" : "Public"), path).Replace('\\', '/');
                string check = Path.Combine(validationRoot, "check-" + Hashing.Sha256Text(relative)[..16] + ".cpp");
                File.WriteAllText(check, $"#include <{relative}>\n", new UTF8Encoding(false, true));
                validations.Add((relative, check));
            }

            using SemaphoreSlim slots = new(options.VerifyJobs);
            async Task<ProcessResult> Validate(string source)
            {
                await slots.WaitAsync();
                try
                {
                    return await ClangInvocation.RunAsync(new(compiler, [.. validationArguments, source], root, environment, Timeout: TimeSpan.FromMinutes(2)), clangCl);
                }
                finally
                {
                    slots.Release();
                }
            }

            ProcessResult[] validated = await Task.WhenAll(validations.Select(validation => Validate(validation.Source)));
            for (int index = 0; index < validated.Length; ++index)
            {
                if (validated[index].ExitCode != 0 || validated[index].StdErr.Contains("warning:", StringComparison.OrdinalIgnoreCase))
                {
                    throw new MetadataException($"generated metadata contract rejected by Clang ({validations[index].Relative}):\n" + validated[index].StdErr + SourceNotes(schema, validated[index].StdErr), "RMC3000",
                        "Fix constructor/destructor noexcept, CLASS/PROPERTY access and GENERATED_BODY friendship; every generated typed operation must compile before output is accepted.");
                }
            }
        }
        finally
        {
            if (Directory.Exists(validationRoot))
            {
                Directory.Delete(validationRoot, true);
            }
        }

        recorder?.Mark("write");
        byte[] descriptor = ModuleDescriptor.Write(options.Module, schema.Ordered);
        byte[]? bindingSchema = options.BindingSchema is null ? null : SparksBinding.Write(options.Module, schema);
        beforeManifestVerification?.Invoke();
        // 외부 편집은 파일 잠금을 따르지 않을 수 있다. 이 비교는 확인 시점의 변경을 감지하지만
        // 검사 이후 게시 사이에 다른 프로세스가 바꾸는 것까지 OS 원자 CAS로 막지는 않는다.
        VerifyIdentitySnapshot(options.IdentityManifest, identitySnapshot);
        if (options.Check)
        {
            foreach ((string path, byte[] bytes, GeneratedRoot _) in formattedOutputs)
            {
                if (!File.Exists(path) || !File.ReadAllBytes(path).AsSpan().SequenceEqual(bytes))
                {
                    throw new MetadataException($"generated output is stale: {path}", "RMC4000", "Regenerate with the same command without --check, then rebuild.");
                }
            }

            if (!File.Exists(options.Descriptor) || !File.ReadAllBytes(options.Descriptor).AsSpan().SequenceEqual(descriptor))
            {
                throw new MetadataException($"generated descriptor is stale: {options.Descriptor}", "RMC4000", "Regenerate with the same command without --check, then rebuild.");
            }

            if (options.BindingSchema is not null && (!File.Exists(options.BindingSchema) || !File.ReadAllBytes(options.BindingSchema).AsSpan().SequenceEqual(bindingSchema)))
            {
                throw new MetadataException($"generated binding schema is stale: {options.BindingSchema}", "RMC4000", "Regenerate with the same command without --check, then rebuild.");
            }

            HashSet<string> expected = formattedOutputs.Select(output => Path.GetFullPath(output.Path)).ToHashSet(
                OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal);
            // 잉여 파일은 경로 순으로 본다(파일 시스템 열거 순서에 따라 알리는 파일이 달라지지 않게 — 생성 헤더가 그 생성 소스보다 먼저다).
            if (Directory.Exists(options.OutputRoot))
            {
                foreach (string existing in Directory.EnumerateFiles(options.OutputRoot, "*", SearchOption.AllDirectories).Order(StringComparer.Ordinal))
                {
                    if (!expected.Contains(Path.GetFullPath(existing)))
                    {
                        throw new MetadataException($"stale generated file: {existing}", "RMC4000",
                            "Delete the generated file of a header that is no longer an input (a standalone run does not delete outputs; the build's publish step does), then check again.");
                    }
                }
            }
        }

        if (options.IdentityInventory is not null)
        {
            static object Declaration(string kind, string name, string id, SourceSite site)
            {
                if (site.Line < 1 || !File.Exists(site.File))
                {
                    throw new MetadataException($"{name}: identity inventory source location is unknown", "RMC2100",
                        "Declare the type and property directly in a known source file.").At(site);
                }

                return new { kind, name, id, file = CanonicalPath.Resolve(site.File), line = site.Line };
            }

            var declarations = schema.Ordered.SelectMany(type =>
                new[] { Declaration("type", type.Name, type.Id, type.Site) }
                    .Concat(type.OwnFields.Select(field => Declaration(field.Spec.Subobject ? "subobject" : "field", field.Owner + "::" + field.Name, field.Id, field.Site)))
                    .Concat(type.Functions.Select(function => Declaration("function", function.Owner + "::" + function.Name, function.Id, function.Site))))
                .ToArray();
            string json = JsonSerializer.Serialize(new { schema = 1, declarations }, new JsonSerializerOptions { WriteIndented = true, NewLine = "\n" }) + "\n";
            AtomicFile.WriteIfChanged(options.IdentityInventory, new UTF8Encoding(false, true).GetBytes(json));
            // inventory는 임시 결과다. 두 파일 간 게시 경쟁도 다시 검사하되 전체 파일 트랜잭션은
            // 빌드 호출자가 담당한다. 실패한 실행의 inventory를 성공 결과로 사용하지 않는다.
            VerifyIdentitySnapshot(options.IdentityManifest, identitySnapshot);
            if (options.VerifyInventory)
            {
                IdentityInventory.Verify(options.IdentityManifest!, [options.IdentityInventory]);
            }
        }

        if (!options.Check)
        {
            foreach ((string path, byte[] bytes, GeneratedRoot _) in formattedOutputs)
            {
                AtomicFile.WriteIfChanged(path, bytes);
            }

            AtomicFile.WriteIfChanged(options.Descriptor, descriptor);
            if (options.BindingSchema is not null)
            {
                AtomicFile.WriteIfChanged(options.BindingSchema, bindingSchema!);
            }
        }

        Console.WriteLine($"Rocks metadata: module {options.Module}: {schema.Ordered.Count} types; {(options.Check ? "checked" : "generated")}");
    }

    // 첫 Clang 실행의 rocks::Array·rocks::Optional 인스턴스화 실패를 원소·내부 진단으로 바꾼다(Docs/Design/
    // ReflectionFoundations.ko.md 5.6절 MetaCompiler, ReflectionExtensions.ko.md 6·15절). Array<ObjectRef<T>>·Array<참조
    // struct>·Array<ObjectRefArray를 담은 struct>와 Optional<ObjectRef<T>>·Optional<참조 struct>는 멤버 선언에서 컨테이너가
    // 인스턴스화되며 nothrow-move static_assert로 Clang이 먼저 실패한다 — 오류의 주 위치는 Core의 Array.h·Optional.h이고 멤버
    // 선언은 딸린 note에만 나온다. 첫 error가 그 헤더에 있고 그 note 중 이 모듈 입력 헤더 안의 첫 위치를 실패한 AST(오류가 있어도
    // stdout에 나온다)에서 찾았으며, 그 원소·내부(NATIVE는 필드 형식 전체)가 NATIVE 재귀 검사와 같은 규칙으로 강한 참조를 담을
    // 때만 바꾼다: PROPERTY 필드면 Array는 RMC2304(cv 원소면 RMC2000)·Optional은 RMC2306, NATIVE 멤버면 RMC2205, 둘 다
    // 붙었으면 RMC2204다. 그 밖(참조
    // 없는 원소의 이동·소멸 noexcept 위반 등)이나 보조 조회가 어떤 이유로든 실패하면 null이다 — 호출자가 Clang 원문을 담은
    // RMC3000을 낸다(보조 진단이 원래 오류를 가리지 않게). 진단 문구(지역화될 수 있다)는 보지 않고 위치·심각도 형식만 해석한다.
    private static MetadataException? ArrayElementFailure(ProcessResult compiled, IReadOnlyList<ModuleInput> inputs, string root)
    {
        try
        {
            return ConvertArrayElementFailure(compiled, inputs, root);
        }
        catch (Exception error) when (error is not OutOfMemoryException)
        {
            return null;
        }
    }

    private static MetadataException? ConvertArrayElementFailure(ProcessResult compiled, IReadOnlyList<ModuleInput> inputs, string root)
    {
        Dictionary<string, bool> inputCache = new(StringComparer.Ordinal);
        bool IsInput(string path)
        {
            if (!inputCache.TryGetValue(path, out bool found))
            {
                found = File.Exists(path) && inputs.Any(input => CanonicalPath.Equals(input.Path, path));
                inputCache.Add(path, found);
            }

            return found;
        }

        if (ContainerInstantiationSite(compiled.StdErr, root, IsInput) is not (string file, int line, int column, string container))
        {
            return null;
        }

        ClangAstParser.FailedArrayField? found = new ClangAstParser(inputs, null, new Dictionary<string, ClassModel>(StringComparer.Ordinal), _ => null)
            .FindFieldAt(compiled.Utf8StdOut, file, line, column);
        if (found is null)
        {
            return null;
        }

        if (found.Native && found.Property)
        {
            return new MetadataException($"{found.Symbol}: a field is either ROCKS_PROPERTY or ROCKS_NATIVE, not both", "RMC2204",
                "Keep ROCKS_PROPERTY for persistent reflected fields and ROCKS_NATIVE for runtime-only members.").At(found.Site);
        }

        if (found.StrongPath is null)
        {
            return null;
        }

        if (found.Native)
        {
            return new MetadataException($"{found.Symbol}: ROCKS_NATIVE member '{found.Spelling}' holds a strong object reference ({found.StrongPath})", "RMC2205",
                "Native members are not traced; store ObjectRef/RootRef/Object pointers in ROCKS_PROPERTY fields (ObjectRefArray, StructRefArray) or use WeakObjectRef/ObjectHandle.").At(found.Site);
        }

        // OrderedMap·OrderedSet(리플렉션 B9f2)의 키·값·원소가 강한 참조를 담으면 Map·Set 위치 규칙 RMC2305다(강한 참조 값은
        // ObjectRefMap — 리플렉션 B9f4).
        if (container == MapRules.Map)
        {
            return new MetadataException($"{found.Symbol}: '{found.Spelling}' holds a strong object reference ({found.StrongPath}) and cannot be a map key, map value or set element",
                "RMC2305", MapRules.Hint).At(found.Site);
        }

        if (container == OptionalRules.Optional)
        {
            string inner = OptionalRules.Inner(found.Spelling) ?? found.Spelling;
            return new MetadataException($"{found.Symbol}: Optional inner type '{inner}' holds a strong object reference ({found.StrongPath}) and cannot be an Optional inner type",
                "RMC2306", OptionalRules.InnerHint).At(found.Site);
        }

        string element = ArrayRules.Split(found.Spelling) is (_, string arrayElement) ? arrayElement : found.Spelling;
        if (ArrayRules.IsCvQualified(element))
        {
            return new MetadataException($"{found.Symbol}: cv-qualified array element '{element}' is unsupported",
                hint: "Remove const/volatile from the element type; array elements are plain values.").At(found.Site);
        }

        return new MetadataException($"{found.Symbol}: rocks::Array element '{element}' holds a strong object reference ({found.StrongPath}) and cannot be a nothrow-movable array element",
            "RMC2304", ArrayRules.ElementHint).At(found.Site);
    }

    // Clang 진단의 첫 error가 Core Array.h에 있으면 그 error에 딸린 note 중 isInput 파일에 있는 첫 위치를 찾는다(없으면
    // null — Optional.h의 실패도 null이다). 규칙은 ContainerInstantiationSite다.
    internal static (string File, int Line, int Column)? ArrayInstantiationSite(string diagnostics, string root, Func<string, bool> isInput) =>
        ContainerInstantiationSite(diagnostics, root, isInput) is (string file, int line, int column, ArrayRules.Array) ? (file, line, column) : null;

    // Clang 진단의 첫 error가 Core Array.h·Optional.h·OrderedMap.h·OrderedSet.h·OrderedEntryTable.h에 있으면 그 error에 딸린 note
    // 중 isInput 파일에 있는 첫 위치와 컨테이너(ArrayRules.Array·OptionalRules.Optional·MapRules.Map — Map·Set 헤더는 Map)를
    // 찾는다(없으면 null). clang의 `file:line:col: note:`와 clang-cl의 `file(line,col): note:` 형식을 모두 해석하고, 상대 경로는
    // Clang 작업 디렉터리(root) 기준이다. note가 아닌 줄(warning 포함)은 앞 묶음을 끝내고, 첫 error가 그 헤더가 아니면 바꾸지
    // 않는다.
    internal static (string File, int Line, int Column, string Container)? ContainerInstantiationSite(string diagnostics, string root, Func<string, bool> isInput)
    {
        bool arrayError = false;
        string container = "";
        bool sawError = false;
        foreach (string raw in diagnostics.Split('\n'))
        {
            string text = raw.TrimEnd('\r');
            Match match = ClangLocation.Match(text);
            if (!match.Success)
            {
                match = ClangClLocation.Match(text);
            }

            if (!match.Success)
            {
                continue;
            }

            string severity = match.Groups["severity"].Value;
            string file = match.Groups["file"].Value;
            if (severity != "note")
            {
                bool error = severity is "error" or "fatal error";
                if (error && sawError)
                {
                    return null;
                }

                string normalized = file.Replace('\\', '/');
                StringComparison comparison = OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
                container = !error ? ""
                    : normalized.EndsWith("/Core/Optional.h", comparison) ? OptionalRules.Optional
                    : normalized.EndsWith("/Core/Containers/Array.h", comparison) ? ArrayRules.Array
                    : normalized.EndsWith("/Core/Containers/OrderedMap.h", comparison) ||
                      normalized.EndsWith("/Core/Containers/OrderedSet.h", comparison) ||
                      normalized.EndsWith("/Core/Containers/OrderedEntryTable.h", comparison) ? MapRules.Map : "";
                arrayError = container.Length != 0;
                sawError |= error;
                if (error && !arrayError)
                {
                    return null;
                }

                continue;
            }

            if (!arrayError)
            {
                continue;
            }

            string path = Path.IsPathRooted(file) ? file : Path.Combine(root, file);
            if (!int.TryParse(match.Groups["line"].Value, out int line) || !int.TryParse(match.Groups["column"].Value, out int column))
            {
                continue;
            }

            if (isInput(path))
            {
                return (Path.GetFullPath(path), line, column, container);
            }
        }

        return null;
    }

    // NativeMemberProbe도 탐침 실행의 첫 error 줄을 이 두 형식으로 찾는다.
    internal static readonly Regex ClangLocation = new(@"^(?<file>.+?):(?<line>\d+):(?<column>\d+): (?<severity>fatal error|error|warning|note):",
        RegexOptions.CultureInvariant, RegexLimits.MatchTimeout);

    internal static readonly Regex ClangClLocation = new(@"^(?<file>.+?)\((?<line>\d+),(?<column>\d+)\): (?<severity>fatal error|error|warning|note):",
        RegexOptions.CultureInvariant, RegexLimits.MatchTimeout);

    // import descriptor를 읽어 정규 이름 → 타입 모델과, public 타입이 있는 모듈 목록을 만든다. 같은 이름이
    // 두 descriptor에 있으면 RMC2004, 클래스·struct의 타입 도구 이름이 두 import 모듈 사이에서 대소문자 무시로 겹치면
    // RMC2203이다(그 둘을 함께 쓰는 프로그램의 TypeRegistry 등록이 AlreadyExists가 되기 전에 막는다 — Docs/Design/
    // ReflectionExtensions.ko.md 5.2절).
    // usize·isize의 데이터 모델이다: clang-cl이거나 Windows 대상(--target=…windows…)이면 LLP64, 그 밖은 LP64다.
    private static CoreKeywordTable.DataModel DataModelOf(bool clangCl, IEnumerable<string> clangArguments) =>
        clangCl || clangArguments.Any(argument => argument.Contains("windows", StringComparison.OrdinalIgnoreCase) && argument.Contains("target", StringComparison.OrdinalIgnoreCase))
            ? CoreKeywordTable.DataModel.Llp64
            : CoreKeywordTable.DataModel.Lp64;

    internal static (Dictionary<string, ClassModel> Types, List<string> PublicModules) LoadImports(IEnumerable<string> descriptors, string self)
    {
        Dictionary<string, ClassModel> types = new(StringComparer.Ordinal);
        Dictionary<string, ClassModel> toolNames = new(StringComparer.OrdinalIgnoreCase);
        HashSet<string> modules = new(StringComparer.OrdinalIgnoreCase);
        List<string> publicModules = [];
        foreach (string path in descriptors)
        {
            (string module, List<ClassModel> models) = ModuleDescriptor.Read(path);
            // 자기 descriptor를 import하면 집계 헤더가 자기 RegisterModuleTypes를 다시 불러 무한 재귀가 된다.
            if (string.Equals(module, self, StringComparison.OrdinalIgnoreCase))
            {
                throw new MetadataException($"module {self} imports its own descriptor: {path}", "RMC2004", "Import only dependency modules' descriptors.");
            }

            if (!modules.Add(module))
            {
                throw new MetadataException($"module {module} imported twice", "RMC2004", "Pass each dependency descriptor once.");
            }

            foreach (ClassModel model in models)
            {
                if (!types.TryAdd(model.Name, model))
                {
                    throw new MetadataException($"reflected type {model.Name} is declared by two imported modules ({types[model.Name].Module}, {module})", "RMC2004",
                        "Keep each reflected type in exactly one module.");
                }

                if (!model.IsEnum && !toolNames.TryAdd(model.EffectiveToolName, model))
                {
                    ClassModel other = toolNames[model.EffectiveToolName];
                    throw new MetadataException($"type tool name '{model.EffectiveToolName}' of {model.Name} (module {module}) collides with {other.Name} (module {other.Module}) (case-insensitive)", "RMC2203",
                        "Give one of the types a distinct ROCKS_CLASS(Name=\"...\") or ROCKS_STRUCT(Name=\"...\"); a module cannot import two modules whose type tool names collide.");
                }
            }

            if (models.Any(model => !model.Private))
            {
                publicModules.Add(module);
            }
        }

        // import 필드의 enum·struct 대상을 잇고 import struct의 순환(RMC2302)·깊이(RMC2303)·형질을 검사한다.
        SchemaValidator.LinkImported(types);
        return (types, publicModules);
    }

    // Binds 미러의 실제 타입 철자를 Clang 정규 철자로 푼다(ClassModel.Binds). Binds는 CoreTypeBindings 모듈에서만
    // 받는다(RMC2004). 같은 합성 번역 단위 끝에 미러마다 `using rocksBinds_N = <철자>;`와 완전한 class 타입인지 확인하는
    // static_assert를 붙여 Clang을 한 번 더 실행하고(-ast-dump-filter로 그 별칭만 덤프한다) 별칭의 desugar 철자를 쓴다.
    // 이 실행의 오류는 그 미러 선언 위치로 보고한다(RMC3000).
    // ROCKS_CLASS(Within = "…") 철자를 정규 이름으로 푼다(리플렉션 B9h2 — Docs/Design/ReflectionExtensions.ko.md 9.2절): 번역 단위 끝 전역
    // 범위에 클래스마다 `using rocksWithin_N = ::철자;`를 붙인 Clang 실행의 별칭 desugar 철자를 WithinResolved에 둔다. 철자가 타입을
    // 이름하지 않으면 RMC2208이다. Within이 있는 클래스가 없으면 실행하지 않는다.
    private static async Task ResolveWithinAsync(Dictionary<string, ClassModel> declared, Func<string, Task<ProcessResult>> run)
    {
        ClassModel[] classes = declared.Values.Where(model => model.WithinSpelling.Length != 0).OrderBy(model => model.Name, StringComparer.Ordinal).ToArray();
        if (classes.Length == 0)
        {
            return;
        }

        StringBuilder aliases = new();
        for (int index = 0; index < classes.Length; ++index)
        {
            string spelling = classes[index].WithinSpelling.Trim();
            aliases.Append($"using rocksWithin_{index} = {(spelling.StartsWith("::", StringComparison.Ordinal) ? spelling : "::" + spelling)};\n");
        }

        // 별칭의 desugar 철자 대신 정규 형식 래퍼의 템플릿 인자를 읽는다(Docs/Design/ClangVersionSupport.ko.md 4.7절 — 비템플릿 타입을 가리키는
        // 별칭은 Clang 22에서 desugar 철자가 한정되지 않는다).
        aliases.Append(CanonicalTypeProbe.WrapperTemplate("rocksWithin_canon"));
        for (int index = 0; index < classes.Length; ++index)
        {
            aliases.Append(CanonicalTypeProbe.WrapperLine("rocksWithin_canon", index, $"rocksWithin_{index}"));
        }

        ProcessResult result = await run(aliases.ToString());
        if (result.ExitCode != 0)
        {
            Match named = Regex.Match(result.StdErr, @"rocksWithin_(\d+)", RegexOptions.CultureInvariant, RegexLimits.MatchTimeout);
            ClassModel failed = classes[named.Success && int.TryParse(named.Groups[1].Value, out int at) && at < classes.Length ? at : 0];
            throw new MetadataException($"{failed.Name}: Within = \"{failed.WithinSpelling}\" does not name a type visible from the reflected headers:\n" + result.StdErr,
                "RMC2208", "Spell the Within class fully qualified from the global scope and include its header before this class.").At(failed.Site);
        }

        Dictionary<int, string> resolved = CanonicalTypeProbe.Read(result.StdOut) ?? [];
        for (int index = 0; index < classes.Length; ++index)
        {
            if (resolved.TryGetValue(index, out string? canonical))
            {
                classes[index].WithinResolved = ClangAstParser.CleanType(canonical);
            }
        }

        ClassModel? unresolved = classes.FirstOrDefault(model => model.WithinResolved is null);
        if (unresolved is not null)
        {
            throw new MetadataException($"{unresolved.Name}: Clang did not report the Within alias for \"{unresolved.WithinSpelling}\"", "RMC2001",
                "Use the supported Clang/toolchain; add a reviewed parser case before accepting a new AST shape.").At(unresolved.Site);
        }
    }

    // ROCKS_CLASS(SubobjectClass(field = "…")) 교체 형 철자를 정규 이름으로 푼다(Docs/Design/Prefab 16.40절 — Within과 같은 방식): 번역 단위 끝
    // 전역 범위에 교체마다 `using rocksSubobjectClass_N = ::철자;`를 붙인 Clang 실행의 정규 형식 래퍼 인자를 SubobjectClassResolved에 둔다.
    // 철자가 타입을 이름하지 않으면 RMC3002다. 교체가 없으면 실행하지 않는다.
    private static async Task ResolveSubobjectClassesAsync(Dictionary<string, ClassModel> declared, Func<string, Task<ProcessResult>> run)
    {
        (ClassModel Model, SubobjectClassSpec Entry)[] entries = [.. declared.Values.OrderBy(model => model.Name, StringComparer.Ordinal)
            .SelectMany(model => model.SubobjectClassSpellings.Select(entry => (model, entry)))];
        if (entries.Length == 0)
        {
            return;
        }

        StringBuilder aliases = new();
        for (int index = 0; index < entries.Length; ++index)
        {
            string spelling = entries[index].Entry.Spelling;
            aliases.Append($"using rocksSubobjectClass_{index} = {(spelling.StartsWith("::", StringComparison.Ordinal) ? spelling : "::" + spelling)};\n");
        }

        aliases.Append(CanonicalTypeProbe.WrapperTemplate("rocksSubobjectClass_canon"));
        for (int index = 0; index < entries.Length; ++index)
        {
            aliases.Append(CanonicalTypeProbe.WrapperLine("rocksSubobjectClass_canon", index, $"rocksSubobjectClass_{index}"));
        }

        ProcessResult result = await run(aliases.ToString());
        if (result.ExitCode != 0)
        {
            Match named = Regex.Match(result.StdErr, @"rocksSubobjectClass_(\d+)", RegexOptions.CultureInvariant, RegexLimits.MatchTimeout);
            (ClassModel model, SubobjectClassSpec entry) = entries[named.Success && int.TryParse(named.Groups[1].Value, out int at) && at < entries.Length ? at : 0];
            throw new MetadataException($"{model.Name}: SubobjectClass {entry.Field} = \"{entry.Spelling}\" does not name a type visible from the reflected headers:\n" +
                result.StdErr, "RMC3002", "Spell the replacement class fully qualified from the global scope and include its header before this class.").At(model.Site);
        }

        Dictionary<int, string> resolved = CanonicalTypeProbe.Read(result.StdOut) ?? [];
        foreach (ClassModel model in declared.Values.Where(model => model.SubobjectClassSpellings.Count != 0))
        {
            model.SubobjectClassResolved = [];
        }

        for (int index = 0; index < entries.Length; ++index)
        {
            if (!resolved.TryGetValue(index, out string? canonical))
            {
                throw new MetadataException($"{entries[index].Model.Name}: Clang did not report the SubobjectClass alias for \"{entries[index].Entry.Spelling}\"", "RMC2001",
                    "Use the supported Clang/toolchain; add a reviewed parser case before accepting a new AST shape.").At(entries[index].Model.Site);
            }

            // 철자는 리플렉션 클래스의 완전한 이름이어야 한다. header 앞단은 글자만 다듬으므로 C++ 별칭·namespace 별칭을 풀면 두 앞단이
            // 갈린다(Docs/Design/Prefab 16.40.3절 — 개정 173). 그래서 정규 이름이 다듬은 철자와 다르면 여기서도 거부한다. 다듬기는 header
            // 앞단과 같은 함수다(개정 174).
            string cleaned = ClangAstParser.CleanType(canonical);
            string written = HeaderFrontEnd.NormalizeSpelling(entries[index].Entry.Spelling);
            if (!string.Equals(cleaned, written, StringComparison.Ordinal))
            {
                throw new MetadataException($"{entries[index].Model.Name}: SubobjectClass {entries[index].Entry.Field} = \"{entries[index].Entry.Spelling}\" " +
                    $"is an alias of {cleaned}", "RMC3002", $"Spell the reflected class's full name (\"::{cleaned}\") instead of a C++ alias.")
                    .At(entries[index].Model.Site);
            }

            entries[index].Model.SubobjectClassResolved.Add(cleaned);
        }
    }

    // Binds 미러는 CoreTypeBindings 모듈에서만 받는다(RMC2004 — 앞단과 무관한 규칙, 두 앞단 모두 모델을 지은 직후에 본다).
    private static void CheckBindsModule(Dictionary<string, ClassModel> declared, string module)
    {
        ClassModel? mirror = declared.Values.Where(model => model.BindsSpelling.Length != 0).OrderBy(model => model.Name, StringComparer.Ordinal).FirstOrDefault();
        if (mirror is not null && !string.Equals(module, StructRules.BindingModule, StringComparison.Ordinal))
        {
            throw new MetadataException($"{mirror.Name}: Binds is allowed only in module {StructRules.BindingModule} (this module is {module})", "RMC2004",
                $"Use the real type through the {StructRules.BindingModule} module (depend on it) instead of binding it again; two modules binding one type would define its metadata twice.")
                .At(mirror.BindsSite ?? mirror.Site);
        }
    }

    private static async Task ResolveBindsAsync(Dictionary<string, ClassModel> declared, string module, int baseLines, Func<string, Task<ProcessResult>> run)
    {
        ClassModel[] mirrors = declared.Values.Where(model => model.BindsSpelling.Length != 0).OrderBy(model => model.Name, StringComparer.Ordinal).ToArray();
        if (mirrors.Length == 0)
        {
            return;
        }

        // 철자는 번역 단위 끝 전역 범위에서 해석하므로 ::로 시작하지 않으면 붙인다(전역 기준 완전 한정 이름 — 같은 이름의
        // 전역 타입이나 using namespace가 다른 타입을 고르지 않게). 명시 include 다음부터 각 미러가 두 줄을 쓴다.
        StringBuilder aliases = new("#include <Base/TypeTraits.h>\n");
        int aliasBaseLines = baseLines + 1;
        for (int index = 0; index < mirrors.Length; ++index)
        {
            string spelling = mirrors[index].BindsSpelling.StartsWith("::", StringComparison.Ordinal) ? mirrors[index].BindsSpelling : "::" + mirrors[index].BindsSpelling;
            aliases.Append($"using rocksBinds_{index} = {spelling};\n");
            // enum 미러(CurveData CV9)는 enum 타입, struct 미러는 완전한 class 타입을 묶는다.
            aliases.Append(mirrors[index].IsEnum
                ? $"static_assert(::rocks::IsEnumV<rocksBinds_{index}>, \"Binds target of an enum mirror must be an enum type\");\n"
                : $"static_assert(sizeof(rocksBinds_{index}) > 0 && ::rocks::IsClassV<rocksBinds_{index}>, \"Binds target must be a complete class type\");\n");
        }

        // 별칭의 desugar 철자 대신 정규 형식 래퍼의 템플릿 인자를 읽는다(4.7절). 래퍼는 미러 두 줄씩 뒤에 붙여 실패 줄 대응을 바꾸지 않는다.
        aliases.Append(CanonicalTypeProbe.WrapperTemplate("rocksBinds_canon"));
        for (int index = 0; index < mirrors.Length; ++index)
        {
            aliases.Append(CanonicalTypeProbe.WrapperLine("rocksBinds_canon", index, $"rocksBinds_{index}"));
        }

        const string hint = "Spell the real type fully qualified from the global scope as it is declared (e.g. rocks::Vector3<float> or an alias such as rocks::Vec3) and include its header before the mirror declaration.";
        ProcessResult result = await run(aliases.ToString());
        if (result.ExitCode != 0 || result.StdErr.Contains("warning:", StringComparison.OrdinalIgnoreCase))
        {
            // 진단의 <stdin> 줄로 실패한 미러를 찾는다(없으면 진단에 나온 첫 별칭, 그것도 없으면 첫 미러).
            Match line = Regex.Match(result.StdErr, @"<stdin>[:(](\d+)", RegexOptions.CultureInvariant, RegexLimits.MatchTimeout);
            Match named = Regex.Match(result.StdErr, @"rocksBinds_(\d+)", RegexOptions.CultureInvariant, RegexLimits.MatchTimeout);
            int failed = line.Success && int.TryParse(line.Groups[1].Value, out int number) && number > aliasBaseLines ? (number - aliasBaseLines - 1) / 2
                : named.Success && int.TryParse(named.Groups[1].Value, out int alias) ? alias : 0;
            ClassModel mirror = mirrors[failed >= 0 && failed < mirrors.Length ? failed : 0];
            throw new MetadataException($"{mirror.Name}: Binds = \"{mirror.BindsSpelling}\" does not name {(mirror.IsEnum ? "an enum type" : "a complete class type")} visible from the reflected headers:\n" + result.StdErr,
                "RMC3000", hint).At(mirror.BindsSite ?? mirror.Site);
        }

        Dictionary<int, string> resolved = CanonicalTypeProbe.Read(result.StdOut) ?? [];
        for (int index = 0; index < mirrors.Length; ++index)
        {
            if (resolved.TryGetValue(index, out string? canonical))
            {
                mirrors[index].Binds = ClangAstParser.CleanType(canonical);
            }
        }

        ClassModel? unresolved = mirrors.FirstOrDefault(mirror => mirror.Binds.Length == 0);
        if (unresolved is not null)
        {
            throw new MetadataException($"{unresolved.Name}: Clang did not report the Binds alias for \"{unresolved.BindsSpelling}\"", "RMC2001",
                "Use the supported Clang/toolchain; add a reviewed parser case before accepting a new AST shape.").At(unresolved.Site);
        }

        // 정규 철자는 descriptor binds로 그대로 나가고 의존 모듈이 같은 문법으로 읽는다(StructRules.IsBindsSpelling). 그
        // 문법 밖의 정규 철자(음수·문자 템플릿 인자, 포인터 인자 등)는 여기서 거부한다 — 의존 모듈이 모두 RMC1000으로
        // 실패하지 않게. 문법을 넓히지 않는다(descriptor 철자가 생성 C++에 그대로 들어간다).
        ClassModel? outside = mirrors.FirstOrDefault(mirror => !StructRules.IsBindsSpelling(mirror.Binds) || mirror.Binds.StartsWith("::", StringComparison.Ordinal));
        if (outside is not null)
        {
            throw new MetadataException($"{outside.Name}: the canonical spelling '{outside.Binds}' of Binds = \"{outside.BindsSpelling}\" is outside the descriptor binds grammar (qualified names and name/integer template arguments)",
                hint: "Bind a type whose canonical spelling uses only qualified names and non-negative integer or type-name template arguments.").At(outside.BindsSite ?? outside.Site);
        }
    }

    // 탐침이 불완전한 대상을 다시 판정할 때 더하는 이 모듈 자신의 public 헤더다(NativeMemberProbe). public 입력 헤더마다
    // include 루트(입력 경로에서 include 철자를 뺀 곳)를 구해, 철자의 첫 디렉터리 아래 .h를 모두(World/Level.h → <루트>/World
    // 아래 전부), 철자에 디렉터리가 없으면 루트 바로 아래 .h만 고른다(private 헤더는 넣지 않는다). 입력 헤더(이미 번역 단위에
    // 있다), 생성 헤더(출력 루트 아래와 .generated.h), 이 모듈의 생성 헤더 철자를 직접 include하는 헤더는 뺀다 — 탐침은 이
    // 모듈의 출력 루트를 include 검색 순서에서 빼므로 그런 헤더는 어차피 컴파일되지 않는다(간접 include는 탐침이 헤더를 하나씩
    // 컴파일해 걸러 낸다). 경로 순서로 결정적이며 상한은 없다(두 번째 탐침은 불완전한 대상이 있을 때만 돈다).
    private static List<string> ModulePublicHeaders(CompilerOptions options)
    {
        StringComparison comparison = OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
        StringComparer comparer = OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;
        string outputRoot = DirectoryPath.WithTrailingSeparator(options.OutputRoot);
        HashSet<string> inputs = options.Inputs.Select(input => Path.GetFullPath(input.Path)).ToHashSet(comparer);
        HashSet<string> ownGenerated = options.Inputs.Select(input => CompilerOptions.GeneratedSpelling(input.Include))
            .Append(CompilerOptions.AggregateSpelling(options.Module, false)).Append(CompilerOptions.AggregateSpelling(options.Module, true))
            .ToHashSet(comparer);
        HashSet<string> directories = new(comparer);
        SortedSet<string> headers = new(StringComparer.Ordinal);
        foreach (ModuleInput input in options.Inputs.Where(input => !input.Private))
        {
            string path = Path.GetFullPath(input.Path);
            string relative = input.Include.Replace('/', Path.DirectorySeparatorChar);
            if (!path.EndsWith(Path.DirectorySeparatorChar + relative, comparison))
            {
                continue;
            }

            string includeRoot = path[..^relative.Length];
            int slash = input.Include.IndexOf('/');
            string directory = slash < 0 ? includeRoot : Path.Combine(includeRoot, input.Include[..slash]);
            if (!directories.Add(directory))
            {
                continue;
            }

            // 열거 규칙은 빌드의 재확인과 같아야 하므로 RecordedEnumeration을 쓴다(Docs/Design/BuildReuse 2.4절).
            IReadOnlyList<string> found = RecordedEnumeration.Files(directory, "*.h", slash >= 0);
            MetaRunRecorder.Current?.NoteEnumeration(directory, "*.h", slash >= 0, found);
            foreach (string file in found)
            {
                string full = Path.GetFullPath(file);
                if (!full.EndsWith(".h", comparison) || full.EndsWith(".generated.h", comparison) || full.StartsWith(outputRoot, comparison) ||
                    inputs.Contains(full) || full.IndexOfAny(['"', '\r', '\n']) >= 0 || IncludesOwnGeneratedHeader(full, ownGenerated))
                {
                    continue;
                }

                headers.Add(full);
            }
        }

        return [.. headers];
    }

    private static readonly Regex IncludeDirective = new(@"^[ \t]*#[ \t]*include[ \t]*[<""](?<spelling>[^<>""\r\n]+)[>""]",
        RegexOptions.CultureInvariant | RegexOptions.Multiline, RegexLimits.MatchTimeout);

    // 헤더가 이 모듈의 생성 헤더 철자(ownGenerated)를 직접 include하면 참이다. 읽을 수 없는 헤더도 참이다(탐침에 넣지 않는다).
    private static bool IncludesOwnGeneratedHeader(string path, HashSet<string> ownGenerated)
    {
        MetaRunRecorder.Current?.NoteFile(path);
        try
        {
            return IncludeDirective.Matches(File.ReadAllText(path)).Any(match => ownGenerated.Contains(match.Groups["spelling"].Value.Replace('\\', '/')));
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or RegexMatchTimeoutException)
        {
            return true;
        }
    }

    private static byte[] ReadIdentitySnapshot(string path)
    {
        return BoundedFile.Read(path, BoundedFile.MaximumIdentityBytes);
    }

    private static void VerifyIdentitySnapshot(string? path, byte[]? original)
    {
        if (path is null || original is null)
        {
            return;
        }

        if (!original.AsSpan().SequenceEqual(ReadIdentitySnapshot(path)))
        {
            throw new MetadataException($"identity manifest changed during metadata generation: {path}", "RMC2100",
                "Stop concurrent manifest edits and rebuild; no generated output was published.");
        }
    }

    // 타깃 매크로 접두다(Rocks.Build TargetKind.MacroPrefix와 같다).
    private const string TargetMacroPrefix = "ROCKS_WITH_";

    // 메타 컴파일러가 정하는 타깃 매크로 넷이다(Docs/Design/BuildTargets 3.4절 BS2c). 에디터 조합은 에디터 코드·데이터가 있고, 게임 조합은 둘 다
    // 없다. 서버·클라이언트 코드는 둘 다 있다(그 조건 안의 리플렉션 선언은 어휘 스캔이 막는다).
    internal static IEnumerable<string> TargetMacroArguments(bool clangCl, bool editor)
    {
        string prefix = clangCl ? "/D" : "-D";
        string bit = editor ? "1" : "0";
        return [prefix + "ROCKS_WITH_EDITOR=" + bit, prefix + "ROCKS_WITH_EDITOR_DATA=" + bit, prefix + "ROCKS_WITH_SERVER_CODE=1",
            prefix + "ROCKS_WITH_CLIENT_CODE=1"];
    }

    // 에디터 조합 인자를 게임 조합으로 바꾼다(다른 인자는 그대로).
    private static string GameVariantArgument(string argument, bool clangCl)
    {
        string prefix = clangCl ? "/D" : "-D";
        return argument == prefix + "ROCKS_WITH_EDITOR=1" ? prefix + "ROCKS_WITH_EDITOR=0"
            : argument == prefix + "ROCKS_WITH_EDITOR_DATA=1" ? prefix + "ROCKS_WITH_EDITOR_DATA=0"
            : argument;
    }

    // 이 모듈이 선언한 타입의 자기 필드마다 EditorOnly 지정과 #if ROCKS_WITH_EDITOR_DATA 블록 위치가 같아야 한다(RMC2502 — 양방향). Binds 미러는
    // 실제 타입과 1:1이므로 EditorOnly 필드를 둘 수 없다.
    private static void CheckEditorOnlyPlacement(Dictionary<string, ClassModel> declared, ConditionalScan scan)
    {
        foreach (ClassModel type in declared.Values.Where(type => !type.IsEnum).OrderBy(type => type.Name, StringComparer.Ordinal))
        {
            foreach (FieldModel field in type.OwnFields)
            {
                bool inBlock = scan.InEditorDataBlock(field.Site.File, field.Site.Line);
                if (inBlock == field.Spec.EditorOnly && !(field.Spec.EditorOnly && type.BindsSpelling.Length != 0))
                {
                    continue;
                }

                string problem = field.Spec.EditorOnly && type.BindsSpelling.Length != 0 ? "is an EditorOnly field of a Binds mirror"
                    : field.Spec.EditorOnly ? "is EditorOnly but not inside '#if ROCKS_WITH_EDITOR_DATA'"
                    : "is inside '#if ROCKS_WITH_EDITOR_DATA' but not EditorOnly";
                throw new MetadataException($"{type.Name}::{field.Name} {problem}", "RMC2502",
                    "Write editor-only fields as ROCKS_PROPERTY(EditorOnly, ...) directly inside '#if ROCKS_WITH_EDITOR_DATA' ... '#endif', and every " +
                    "other field outside it; a Binds mirror lists the real type's members without EditorOnly (Docs/Design/BuildTargets section 3.4).")
                    .At(field.Site);
            }

            // 생성 setter·getter는 대상 필드와 같은 자리다(EditorOnly 필드면 #if ROCKS_WITH_EDITOR_DATA 블록 안, 아니면 밖 — ChangeNotification
            // CN-D13). 생성 setter 정의도 같은 조건으로 감싼다.
            foreach (AccessorModel accessor in type.Accessors)
            {
                FieldModel? field = type.OwnFields.FirstOrDefault(own => own.Name == accessor.Field);
                if (field is null || scan.InEditorDataBlock(accessor.Site.File, accessor.Site.Line) == field.Spec.EditorOnly)
                {
                    continue;
                }

                string macro = accessor.Setter ? "ROCKS_SETTER" : "ROCKS_GETTER";
                string problem = field.Spec.EditorOnly ? $"targets EditorOnly field '{field.Name}' but is not inside '#if ROCKS_WITH_EDITOR_DATA'"
                    : $"is inside '#if ROCKS_WITH_EDITOR_DATA' but field '{field.Name}' is not EditorOnly";
                throw new MetadataException($"{type.Name}::{accessor.Name} ({macro}) {problem}", "RMC2502",
                    $"Write the {macro} of an EditorOnly field in the same '#if ROCKS_WITH_EDITOR_DATA' block as the field, and every other one outside it.")
                    .At(accessor.Site);
            }

            // 리플렉션 함수도 EditorOnly 지정과 #if ROCKS_WITH_EDITOR 블록 위치가 같아야 한다(RMC2706 — Docs/Design/FunctionReflection.ko.md FD14).
            foreach (FunctionModel function in type.Functions)
            {
                bool inBlock = scan.InEditorBlock(function.Site.File, function.Site.Line);
                if (inBlock == function.Spec.EditorOnly)
                {
                    continue;
                }

                string problem = function.Spec.EditorOnly ? "is EditorOnly but not inside '#if ROCKS_WITH_EDITOR'"
                    : "is inside '#if ROCKS_WITH_EDITOR' but not EditorOnly";
                throw new MetadataException($"{type.Name}::{function.Name} {problem}", "RMC2706",
                    "Write editor-only functions as ROCKS_FUNCTION(EditorOnly, ...) directly inside '#if ROCKS_WITH_EDITOR' ... '#endif', and every " +
                    "other reflected function outside it (Docs/Design/FunctionReflection.ko.md FD14).").At(function.Site);
            }
        }
    }

    // struct의 EditorOnly 멤버는 struct 형질(강한 참조·Registry 컨테이너·Required·InstancedStruct·WorldOnly 소유자)을 더할 수 없다(RMC2504 —
    // Docs/Design/BuildTargets 3.4절 BS2c). 형질은 struct의 등록 형태(trace 유무, 담는 컨테이너 — StructRefArray 등)를 정하는데, 게임 조합에서는
    // 그 멤버가 빠져 Registry가 다시 계산한 형질과 생성 코드의 형질이 갈라진다. 클래스는 형질이 등록 형태를 바꾸지 않으므로 받는다.
    private static void CheckEditorOnlyStructMembers(SchemaModel schema)
    {
        foreach (ClassModel type in schema.Ordered.Where(type => type.IsStruct && !type.Imported))
        {
            foreach (FieldModel field in type.OwnFields.Where(field => field.Spec.EditorOnly))
            {
                ClassModel? target = field.StructTarget && field.Reference is not null ? schema.Find(field.Reference) : null;
                bool adds = field.Spec.Required || field.HoldsInstancedContent ||
                    field.TargetKind == "ObjectReference" || field.KeyKind == "ObjectReference" ||
                    (target is not null && (target.ContainsStrongReference || target.ContainsReferenceArray || target.RequiresWorldOnlyOwner ||
                        CppEmitter.ContainsRequired(schema, target) || CppEmitter.ContainsInstancedStruct(schema, target)));
                if (adds)
                {
                    throw new MetadataException($"{type.Name}::{field.Name}: an EditorOnly struct member cannot hold object references, " +
                        "reference containers, Required values, InstancedStruct values or WorldOnly-owner state", "RMC2504",
                        "Move the member out of '#if ROCKS_WITH_EDITOR_DATA', or keep such values in an EditorOnly class field: the struct's " +
                        "registration traits must be the same with and without editor data (Docs/Design/BuildTargets section 3.4).").At(field.Site);
                }
            }
        }
    }

    // 게임 조합의 결과가 에디터 조합 결과에서 EditorOnly 필드만 뺀 것과 같은지 본다(RMC2503): 타입 집합·종류·base, 나머지 자기 필드의 이름·순서·
    // 형식 철자, enum 열거자 이름·값.
    private static void CompareVariants(Dictionary<string, ClassModel> editor, Dictionary<string, ClassModel> game)
    {
        MetadataException Differs(ClassModel type, string what) => new MetadataException(
            $"{type.Name}: {what} differs between the editor combination and the game combination (ROCKS_WITH_EDITOR=0, ROCKS_WITH_EDITOR_DATA=0)", "RMC2503",
            "Only EditorOnly fields in '#if ROCKS_WITH_EDITOR_DATA' and EditorOnly functions in '#if ROCKS_WITH_EDITOR' may differ; do not change types, " +
            "bases, other fields, function signatures or enumerators with target macros, even through an indirect macro (Docs/Design/BuildTargets section 3.4).").At(type.Site);

        foreach (ClassModel type in editor.Values.OrderBy(type => type.Name, StringComparer.Ordinal))
        {
            if (!game.TryGetValue(type.Name, out ClassModel? other))
            {
                throw Differs(type, "the reflected type set");
            }

            if (type.IsEnum != other.IsEnum || type.IsStruct != other.IsStruct || type.IsInterface != other.IsInterface || type.Base != other.Base)
            {
                throw Differs(type, "the kind or base");
            }

            string[] editorFields = [.. type.OwnFields.Where(field => !field.Spec.EditorOnly).Select(field => field.Name + " " + field.NativeSpelling)];
            string[] gameFields = [.. other.OwnFields.Select(field => field.Name + " " + field.NativeSpelling)];
            if (!editorFields.SequenceEqual(gameFields, StringComparer.Ordinal))
            {
                throw Differs(type, "the field list");
            }

            if (!type.Enumerators.Select(value => (value.Name, value.Value)).SequenceEqual(other.Enumerators.Select(value => (value.Name, value.Value))))
            {
                throw Differs(type, "the enumerator list");
            }

            // 리플렉션 함수는 EditorOnly 함수만 게임 조합에서 빠질 수 있다(이름·static·const·지정자·쓴 형식 철자가 같아야 한다).
            static string FunctionShape(FunctionModel function) =>
                $"{function.Name} {function.IsStatic} {function.IsConst} {function.IsVirtual} {function.IsPureVirtual} {function.IsFinal} {function.Spec.Pure} " +
                $"{function.Spec.ToolName} {function.Spec.ScriptCallable} {function.Spec.ScriptOverridable} {function.Spec.Cheat} {function.Spec.Authority} {function.Spec.Help} " +
                $"{function.Spec.ScriptName} {string.Join(",", function.Spec.ScriptEffects)} {function.Spec.ScriptOneShot} {function.Spec.ScriptStageDeferred} {function.Spec.ScriptNonNull} {string.Join(",", function.Spec.ScriptPerSecond)} " +
                $"{function.Spec.Rpc} " +
                string.Join(",", function.Parameters.Select(slot => slot.Name + ":" + slot.NativeSpelling + (slot.Spec.Net.IsEmpty ? "" : " " + slot.Spec.Net))) + " -> " + (function.Result?.NativeSpelling ?? "void");
            string[] editorFunctions = [.. type.Functions.Where(function => !function.Spec.EditorOnly).Select(FunctionShape)];
            string[] gameFunctions = [.. other.Functions.Select(FunctionShape)];
            if (!editorFunctions.SequenceEqual(gameFunctions, StringComparer.Ordinal))
            {
                throw Differs(type, "the reflected function list");
            }

            if (!type.RpcSenders.Select(sender => (sender.Name, sender.Rpc)).SequenceEqual(other.RpcSenders.Select(sender => (sender.Name, sender.Rpc))))
            {
                throw Differs(type, "the RPC sending function list");
            }
        }

        if (game.Keys.FirstOrDefault(name => !editor.ContainsKey(name)) is { } extra)
        {
            throw Differs(game[extra], "the reflected type set");
        }
    }

    internal static async Task ValidateCompilerArgumentsAsync(IReadOnlyList<string> arguments, bool clangCl,
        string root, IReadOnlyDictionary<string, string?> environment)
    {
        // 허용된 프로필의 의미를 추측해 우회 인자 목록을 계속 추가하지 않는다. 프로필 확장은
        // native compile과 AST의 동등성·회귀 테스트를 함께 검토한 뒤 이 계약에 명시한다.
        // --no-default-config는 그 인자를 받는 컴파일러면 네이티브 toolchain의 CompileArguments 맨 앞에 있다(기본 config 파일 끄기,
        // 접두 없음). 받지 않는 컴파일러면 프로필에 없다.
        var windows = new HashSet<string>(StringComparer.Ordinal)
        {
            "--no-default-config", "/nologo", "/utf-8", "/W4", "/WX", "/GR-", "/EHs-c-", "/Zc:__cplusplus",
            "/clang:-std=c++23", "/clang:-ffp-contract=off", "/MD", "/MDd", "/O2", "/Od", "/Z7",
            "/fsanitize=address"
        };
        var unix = new HashSet<string>(StringComparer.Ordinal)
        {
            "--no-default-config", "-std=c++23", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-fno-rtti",
            "-fno-exceptions", "-ffp-contract=off", "-O2", "-O0", "-g", "-fsanitize=address",
            "-fno-omit-frame-pointer", "-fPIC", "-fvisibility-ms-compat", "-fvisibility-inlines-hidden"
        };
        string? sdk = null;
        var groups = new Dictionary<string, string>(StringComparer.Ordinal);
        void Remember(string group, string argument)
        {
            if (!groups.TryAdd(group, argument))
            {
                throw new MetadataException($"conflicting or duplicate compiler options: {groups[group]} and {argument}",
                    "RMC1000", "Specify each native profile setting and macro once; remove the conflicting option.");
            }
        }

        for (int index = 0; index < arguments.Count; ++index)
        {
            string argument = arguments[index];
            if ((clangCl ? windows : unix).Contains(argument))
            {
                string group = argument switch
                {
                    "/MD" or "/MDd" => "windows-runtime",
                    "/O2" or "/Od" => "windows-optimization",
                    "-O2" or "-O0" => "mac-optimization",
                    _ => "flag:" + argument
                };
                Remember(group, argument);
                continue;
            }
            // Android 교차 빌드 대상(NDK clang)은 검토한 ABI와 API level만 받는다. iOS 교차 빌드 대상(Xcode clang)은 arm64와
            // 최소 배포 버전 17 이상, 기기 또는 시뮬레이터만 받는다(Docs/Design/IosPlatform.ko.md 3절).
            if (!clangCl && argument.StartsWith("--target=", StringComparison.Ordinal))
            {
                if (!System.Text.RegularExpressions.Regex.IsMatch(argument,
                        "^--target=(aarch64|x86_64)-linux-android(2[6-9]|3[0-9])$") &&
                    !System.Text.RegularExpressions.Regex.IsMatch(argument,
                        "^--target=arm64-apple-ios(1[7-9]|[2-9][0-9])\\.[0-9]+(-simulator)?$"))
                {
                    throw InvalidArgument(argument);
                }

                Remember("target", argument);
                continue;
            }

            if (!clangCl && argument == "-isysroot")
            {
                Remember("mac-sysroot", argument);
                if (++index >= arguments.Count)
                {
                    throw InvalidArgument(argument);
                }

                string path = arguments[index];
                if (!Path.IsPathFullyQualified(path) || !Directory.Exists(path) || path.IndexOfAny(['\0', '\r', '\n']) >= 0)
                {
                    throw new MetadataException("invalid macOS SDK sysroot: " + path, "RMC1000",
                        "Pass the existing absolute SDK directory selected by xcrun --show-sdk-path.");
                }

                sdk = CanonicalPath.Resolve(path);
                continue;
            }

            if (!clangCl && argument.StartsWith("-mmacosx-version-min=", StringComparison.Ordinal))
            {
                string version = argument["-mmacosx-version-min=".Length..];
                if (Version.TryParse(version, out var minimum) && minimum.Major >= 13 &&
                    version.All(value => char.IsAsciiDigit(value) || value == '.'))
                {
                    Remember("mac-deployment", argument);
                    continue;
                }

                throw InvalidArgument(argument);
            }

            int prefix = argument.StartsWith("-D", StringComparison.Ordinal) ||
                (clangCl && argument.StartsWith("/D", StringComparison.Ordinal)) ? 2 : 0;
            if (prefix != 0)
            {
                string define = argument[prefix..];
                int equals = define.IndexOf('=');
                string name = equals < 0 ? define : define[..equals];
                if (name.StartsWith(TargetMacroPrefix, StringComparison.Ordinal))
                {
                    throw new MetadataException($"{argument}: the metadata compiler sets the target macros itself", "RMC1000",
                        "Do not pass ROCKS_WITH_* definitions; metadata is generated for the editor combination and compared with the game " +
                        "combination (Docs/Design/BuildTargets section 3.4).");
                }

                if (name.Length != 0 && (char.IsAsciiLetter(name[0]) || name[0] == '_') &&
                    name.All(value => char.IsAsciiLetterOrDigit(value) || value == '_') &&
                    name is not ("_CRT_SECURE_NO_WARNINGS" or "_SCL_SECURE_NO_WARNINGS") &&
                    define.IndexOfAny(['\0', '\r', '\n']) < 0)
                {
                    Remember("define:" + name, argument);
                    continue;
                }
            }

            throw InvalidArgument(argument);
        }

        if (groups.ContainsKey("flag:/fsanitize=address") &&
            groups.TryGetValue("windows-runtime", out string? runtime) && runtime == "/MDd")
        {
            throw new MetadataException("conflicting compiler options: /fsanitize=address and /MDd", "RMC1000",
                "Use the address-sanitizer native profile with /MD instead of /MDd.");
        }

        if (sdk is not null)
        {
            if (!OperatingSystem.IsMacOS())
            {
                throw InvalidArgument("-isysroot");
            }

            // iOS 대상이면 그 SDK(기기 iphoneos, 시뮬레이터 iphonesimulator)를, 아니면 macOS SDK를 묻는다.
            string[] sdkQuery = groups.TryGetValue("target", out string? appleTarget) && appleTarget.Contains("-apple-ios", StringComparison.Ordinal)
                ? ["--sdk", appleTarget.EndsWith("-simulator", StringComparison.Ordinal) ? "iphonesimulator" : "iphoneos", "--show-sdk-path"]
                : ["--show-sdk-path"];
            string xcrun = NativeEnvironment.FindExecutable("xcrun", environment);
            ProcessResult selected = await ProcessRunner.RunAsync(new(xcrun, sdkQuery, root, environment,
                Timeout: TimeSpan.FromSeconds(30)));
            if (selected.ExitCode != 0 || !Directory.Exists(selected.StdOut.Trim()) ||
                !CanonicalPath.Equals(sdk, selected.StdOut.Trim()))
            {
                throw new MetadataException("SDK sysroot does not match the selected Apple SDK: " + sdk,
                    "RMC1000", "Pass the SDK selected by xcrun [--sdk <name>] --show-sdk-path or change the selected Xcode SDK.");
            }
        }
    }

    // 조립된 결과에서 검사하므로 C# 문자열을 나눠 내장 이름을 만들어도 빠져나가지 않는다.
    // 입력 파일의 내용은 여기서 펼치지 않으며 생성기 자신이 만든 C++만 검사한다.
    internal static string ValidateGeneratedCode(string source)
    {
        if (CompilerTypeTraits.FirstGeneratedBuiltinUse(source) is string intrinsic)
        {
            throw new MetadataException($"MetaCompiler emitted a compiler intrinsic directly: {intrinsic}", "RMC3000",
                "Use Base/TypeTraits.h or the appropriate public Rocks helper in the generator.");
        }

        return source;
    }

    private static MetadataException InvalidArgument(string argument) => new(
        "unsupported compiler option override: " + argument, "RMC1000",
        "Use the documented native profile, explicit -D or /D definitions, and --include-dir; unsupported flags require a reviewed profile extension.");

    internal static void ValidateIncludeBinding(string input, string include, IEnumerable<string> directories)
    {
        string? target = directories.Select(directory => Path.GetFullPath(Path.Combine(directory, include))).FirstOrDefault(candidate =>
        {
            bool exists = File.Exists(candidate);
            MetaRunRecorder.Current?.NoteExists(candidate, exists);
            return exists;
        });
        string canonicalInput = CanonicalPath.Resolve(input);
        string? canonicalTarget = target is null ? null : CanonicalPath.Resolve(target);
        if (canonicalTarget is null || !string.Equals(canonicalInput, canonicalTarget,
                OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal))
        {
            throw new MetadataException($"--include resolves to a different header than --input; input={input}; resolved input={canonicalInput}; " +
                $"include target={target ?? "<not found>"}; resolved target={canonicalTarget ?? "<not found>"}", "RMC1000",
                "Pass the same author header through the target's explicit include search order; remove shadowing include directories.");
        }
    }

    private static string SourceNotes(SchemaModel schema, string diagnostic)
    {
        // 이름의 일부 문자열은 별도 타입과 혼동된다. 완전한 qualified 이름만 확정 참조로
        // 표시하고, 짧은 이름만 나온 경우에는 원인이라고 단정하지 않고 후보로 구분한다.
        bool Token(string value) => Regex.IsMatch(diagnostic,
            @"(?<![\p{L}\p{Nd}_:])(?:::)?" + Regex.Escape(value) + @"(?![\p{L}\p{Nd}_])",
            RegexOptions.CultureInvariant, RegexLimits.MatchTimeout);
        StringBuilder notes = new();
        foreach (ClassModel type in schema.Ordered)
        {
            bool qualified = type.Name.Contains("::", StringComparison.Ordinal) && Token(type.Name);
            string shortName = type.Name.Split("::")[^1];
            if (!qualified && !Token(shortName))
            {
                continue;
            }

            string label = type.IsEnum ? "ENUM" : type.IsStruct ? "STRUCT" : type.IsInterface ? "INTERFACE" : "CLASS";
            string description = qualified ? "diagnostic references " + label : "candidate " + label;
            notes.AppendLine($"{type.Site.File}:{type.Site.Line}: note: {description} {type.Name}");
            foreach (FieldModel field in type.Fields)
            {
                if (Token(field.Name))
                {
                    notes.AppendLine($"{field.Site.File}:{field.Site.Line}: note: candidate PROPERTY {field.Owner}::{field.Name}");
                }
            }
        }

        return notes.ToString();
    }

    internal static string? FindRoot()
    {
        for (DirectoryInfo? directory = new(AppContext.BaseDirectory); directory is not null; directory = directory.Parent)
        {
            if (Directory.Exists(Path.Combine(directory.FullName, "Core", "Source", "Runtime")) &&
                Directory.Exists(Path.Combine(directory.FullName, "Programs")))
            {
                return directory.FullName;
            }
        }

        return null; // SDK 배포에서는 명시 include 경로와 함께 저장소 밖에서도 실행할 수 있다.
    }
}

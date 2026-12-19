using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// meta 시험 중 ROCKS_INTERFACE(Docs/Design/InterfaceReflection.ko.md IF1a — IR-D1·IR-D2·IR-D3·IR-D9·IR-D10·IR-D13)다: interface 타입의
// descriptor 항목(kind·flags·base·toolName)과 생성 코드 컴파일(데이터 멤버 없음 static_assert 포함), 거부 사례마다 RMC33xx·RMC2211·마커
// 규칙. 이 시험이 헤더 파서 전환(ReflectionHeaderParser HP5)의 계약이다(IR-D13).
internal static partial class MetaTests
{
    private const string InterfacePreamble =
        "#include <Meta/Annotations.h>\n#include <Object/ObjectRefs.h>\n#include <Object/Object.h>\nnamespace probe {\n";

    private const string UseInterface =
        "ROCKS_INTERFACE(NativeOnly)\nclass IUse {\nROCKS_GENERATED_BODY()\npublic:\nvirtual void Use() noexcept = 0;\nprotected:\n~IUse() = default;\n};\n";

    // IUse를 물려받는 IReuse다.
    private const string ReuseSource =
        "ROCKS_INTERFACE(NativeOnly)\nclass IReuse : public IUse {\nROCKS_GENERATED_BODY()\npublic:\nvirtual int Count() const noexcept { return 0; }\n" +
        "protected:\n~IReuse() = default;\n};\n";

    // 구현 표 양성 원본(IUse 뒤): 조상 interface를 가진 IReuse와 표지 IMark를 구현하는 Impl, Impl을 물려받고 ITag를 더하는 Impl2, 순수 가상이
    // 남은 Abstract 지정 Partial이다.
    private const string ImplementationSource = ReuseSource +
        "ROCKS_INTERFACE()\nstruct IMark {\nROCKS_GENERATED_BODY()\n};\n" +
        "ROCKS_INTERFACE()\nstruct ITag {\nROCKS_GENERATED_BODY()\n};\n" +
        "ROCKS_CLASS()\nclass Impl : public rocks::Object, public IReuse, public IMark {\nROCKS_GENERATED_BODY()\npublic:\nvoid Use() noexcept override {}\n};\n" +
        "ROCKS_CLASS()\nclass Impl2 : public Impl, public ITag {\nROCKS_GENERATED_BODY()\n};\n" +
        "ROCKS_CLASS(Abstract)\nclass Partial : public rocks::Object, public IUse {\nROCKS_GENERATED_BODY()\n};\n";

    // 리플렉션 함수를 가진 interface다(IF1c — 순수 가상 Score, 기본 본문 Pure const Peek).
    private const string ScoreSource =
        "ROCKS_INTERFACE()\nclass IScore {\nROCKS_GENERATED_BODY()\npublic:\nROCKS_FUNCTION() virtual rocks::int32 Score(rocks::int32 bonus) noexcept = 0;\n" +
        "ROCKS_FUNCTION(Pure) virtual rocks::int32 Peek() const noexcept { return 0; }\nprotected:\n~IScore() = default;\n};\n";

    // IUse 뒤에 body를 둔 원본이다.
    private static string InterfaceSource(string body) => InterfacePreamble + UseInterface + body + "}\n";

    private static void RegisterInterfaces(MetaContext context)
    {
        var (suite, options, actualEnvironment, generator, compiler) = context;
        suite.Add("Meta.InterfaceTypes", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(InterfaceSource(
                "ROCKS_INTERFACE(Name = \"Reusable\")\nclass IReuse : public IUse {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "virtual int Count() const noexcept { return 0; }\nprotected:\n~IReuse() = default;\n};\n" +
                "ROCKS_INTERFACE()\nstruct IMark {\nROCKS_GENERATED_BODY()\n};\n" +
                "ROCKS_INTERFACE(EditorOnly)\nstruct Impl {\nROCKS_GENERATED_BODY()\n};\n" +
                "ROCKS_INTERFACE()\nstruct Holder2 : public Impl {\nROCKS_GENERATED_BODY()\n};\n"));
            using (JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(probe.Descriptor)))
            {
                JsonElement use = DescriptorType(descriptor, "probe::IUse");
                Verify.Equal("interface", use.GetProperty("kind").GetString(), "interface kind");
                Verify.That(Strings(use.GetProperty("flags")).SequenceEqual(["NativeOnly"]), "NativeOnly flag");
                Verify.Equal("", use.GetProperty("base").GetString(), "no base");
                Verify.Equal("IUse", use.GetProperty("toolName").GetString(), "default tool name");
                JsonElement reuse = DescriptorType(descriptor, "probe::IReuse");
                Verify.Equal("probe::IUse", reuse.GetProperty("base").GetString(), "base interface");
                Verify.Equal("Reusable", reuse.GetProperty("toolName").GetString(), "Name");
                // NativeOnly·EditorOnly는 base interface에서 상속된다(IR-D2 — 등록이 빠진 상속을 거부한다).
                Verify.That(Strings(reuse.GetProperty("flags")).SequenceEqual(["NativeOnly"]), "NativeOnly inherited");
                Verify.That(Strings(DescriptorType(descriptor, "probe::Holder2").GetProperty("flags")).SequenceEqual(["EditorOnly"]), "EditorOnly inherited");
                JsonElement mark = DescriptorType(descriptor, "probe::IMark");
                Verify.That(Strings(mark.GetProperty("flags")).Length == 0, "marker interface without NativeOnly");
                Verify.That(!mark.TryGetProperty("fields", out _), "no fields key");
            }

            ProcessResult compiled = await probe.CompileGeneratedAsync();
            Verify.Equal(0, compiled.ExitCode, "generated code compiles: " + compiled.StdOut + compiled.StdErr);
        });

        // base 모양(RMC3301): base 둘, virtual base, interface가 아닌 base(리플렉션 클래스).
        AddRejectGroup(context, "Meta.InterfaceBases", [
            InterfaceSource("ROCKS_INTERFACE(NativeOnly)\nclass IReuse : public IUse, public IUse2 {\nROCKS_GENERATED_BODY()\n};\n")
                .Replace("namespace probe {\n", "namespace probe {\nstruct IUse2 {};\n", StringComparison.Ordinal),
            InterfaceSource("ROCKS_INTERFACE(NativeOnly)\nclass IReuse : public virtual IUse {\nROCKS_GENERATED_BODY()\n};\n"),
            InterfaceSource("ROCKS_CLASS()\nclass Impl : public rocks::Object {\nROCKS_GENERATED_BODY()\n};\n" +
                "ROCKS_INTERFACE()\nclass IReuse : public Impl {\nROCKS_GENERATED_BODY()\n};\n")],
            "RMC3301", "");
        // 데이터 멤버(RMC3302): 일반 데이터 멤버, ROCKS_PROPERTY, ROCKS_NATIVE.
        AddRejectGroup(context, "Meta.InterfaceDataMembers", [
            InterfaceSource("ROCKS_INTERFACE()\nclass IMark {\nROCKS_GENERATED_BODY()\nint count = 0;\n};\n"),
            InterfaceSource("ROCKS_INTERFACE()\nclass IMark {\nROCKS_GENERATED_BODY()\npublic:\nROCKS_PROPERTY() rocks::int32 count = 0;\n};\n"),
            InterfaceSource("ROCKS_INTERFACE()\nclass IMark {\nROCKS_GENERATED_BODY()\npublic:\nROCKS_NATIVE() rocks::int32 count = 0;\n};\n")],
            "RMC3302", "");
        // interface의 ROCKS_FUNCTION은 IF1c다(RMC3303).
        // interface 함수 형식(RMC3303 — IF1c): virtual이 아님, public이 아님, Notify, 계산 속성 접근자, EditorOnly가 아닌 interface의 EditorOnly
        // 함수(상속한 EditorOnly는 받는다 — 양성 시험).
        AddRejectGroup(context, "Meta.InterfaceFunctions", [
            InterfaceSource("ROCKS_INTERFACE()\nclass IMark {\nROCKS_GENERATED_BODY()\npublic:\nROCKS_FUNCTION() void Ping() noexcept {}\n};\n"),
            InterfaceSource("ROCKS_INTERFACE()\nclass IMark {\nROCKS_GENERATED_BODY()\nprotected:\nROCKS_FUNCTION() virtual void Ping() noexcept {}\n~IMark() = default;\n};\n"),
            InterfaceSource("ROCKS_INTERFACE()\nclass IMark {\nROCKS_GENERATED_BODY()\npublic:\nROCKS_FUNCTION(Pure, Notify) virtual rocks::int32 Ping() const noexcept { return 0; }\n" +
                "protected:\n~IMark() = default;\n};\n"),
            InterfaceSource("ROCKS_INTERFACE()\nclass IMark {\nROCKS_GENERATED_BODY()\npublic:\n#if ROCKS_WITH_EDITOR\nROCKS_FUNCTION(EditorOnly) virtual void Ping() noexcept {}\n#endif\n" +
                "protected:\n~IMark() = default;\n};\n")],
            "RMC3303", "");
        // base interface의 함수를 다시 리플렉션할 수 없다(클래스 기반 사슬과 같은 RMC2703).
        AddRejectGroup(context, "Meta.InterfaceFunctionChain", [
            InterfaceSource(ScoreSource + "ROCKS_INTERFACE()\nclass IScore2 : public IScore {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "ROCKS_FUNCTION() virtual rocks::int32 Score(rocks::int32 bonus) noexcept override { return bonus; }\nprotected:\n~IScore2() = default;\n};\n")],
            "RMC2703", "");
        // interface 함수와 구현 override(IF1c — 8절): interface schema·descriptor functions, 클래스의 리플렉션 override와 상속 interface의 slot,
        // 생성 코드 컴파일(thunk·SameMemberSignatureV static_assert).
        suite.Add("Meta.InterfaceFunctionImplementations", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(InterfaceSource(ScoreSource +
                "ROCKS_INTERFACE()\nclass IScore2 : public IScore {\nROCKS_GENERATED_BODY()\npublic:\nROCKS_FUNCTION(Pure) virtual rocks::int32 Rank() const noexcept = 0;\n" +
                "protected:\n~IScore2() = default;\n};\n" +
                "ROCKS_CLASS()\nclass Impl : public rocks::Object, public IScore2 {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "ROCKS_FUNCTION() rocks::int32 Score(rocks::int32 bonus) noexcept override { return bonus; }\n" +
                "rocks::int32 Rank() const noexcept override { return 1; }\n};\n" +
                "ROCKS_CLASS()\nclass Impl2 : public Impl {\nROCKS_GENERATED_BODY()\npublic:\nROCKS_FUNCTION(Pure) rocks::int32 Rank() const noexcept override { return 2; }\n};\n"));
            using (JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(probe.Descriptor)))
            {
                JsonElement score = DescriptorType(descriptor, "probe::IScore");
                Verify.That(score.GetProperty("functions").EnumerateArray().Select(function => function.GetProperty("name").GetString()).SequenceEqual(["Score", "Peek"]),
                    "interface functions in declaration order");
                Verify.That(Strings(DescriptorType(descriptor, "probe::Impl2").GetProperty("interfaces")).SequenceEqual(["probe::IScore", "probe::IScore2"]), "inherited table");
            }

            ProcessResult compiled = await probe.CompileGeneratedAsync();
            Verify.Equal(0, compiled.ExitCode, "generated code compiles: " + compiled.StdOut + compiled.StdErr);
        });
        // 구현 interface 함수와 이름이 같은 클래스 함수(RMC3311): C++ 이름이 다름(Name으로 같은 이름), override가 Name으로 이름을 바꿈.
        AddRejectGroup(context, "Meta.InterfaceOverrideNames", [
            InterfaceSource(ScoreSource + "ROCKS_CLASS()\nclass Impl : public rocks::Object, public IScore {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "rocks::int32 Score(rocks::int32 bonus) noexcept override { return bonus; }\n" +
                "ROCKS_FUNCTION(Name = \"Score\") rocks::int32 Other() noexcept { return 0; }\n};\n"),
            InterfaceSource(ScoreSource + "ROCKS_CLASS()\nclass Impl : public rocks::Object, public IScore {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "ROCKS_FUNCTION(Name = \"Renamed\") rocks::int32 Score(rocks::int32 bonus) noexcept override { return bonus; }\n};\n"),
            // interface를 구현하지 않는 기반 클래스의 같은 이름 리플렉션 함수는 override가 아니다(이름 조회를 가로챈다).
            InterfaceSource(ScoreSource + "ROCKS_CLASS()\nclass Impl : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "ROCKS_FUNCTION() rocks::int32 Score(rocks::int32 bonus) noexcept { return bonus; }\n};\n" +
                "ROCKS_CLASS()\nclass Impl2 : public Impl, public IScore {\nROCKS_GENERATED_BODY()\n};\n")],
            "RMC3311", "");
        // 구현 override의 시그니처가 다름(const 빠짐): clang 앞단은 -Werror,-Woverloaded-virtual로 먼저 거부한다(RMC3000 — 반환·noexcept가
        // 다르면 C++ 오류). 생성 static_assert RMC3311은 clang 진단이 없는 앞단(헤더 파서 — IR-D13)의 안전망이다.
        AddRejectGroup(context, "Meta.InterfaceOverrideSignature", [
            InterfaceSource(ScoreSource + "ROCKS_CLASS()\nclass Impl : public rocks::Object, public IScore {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "rocks::int32 Score(rocks::int32 bonus) noexcept override { return bonus; }\n" +
                "ROCKS_FUNCTION(Pure) rocks::int32 Peek() noexcept { return 1; }\n};\n")],
            "RMC3000", "hides overloaded virtual");
        // 구현한 interface들의 함수 이름이 겹침(RMC3312).
        AddRejectGroup(context, "Meta.InterfaceFunctionNameClash", [
            InterfaceSource("ROCKS_INTERFACE()\nclass IMark {\nROCKS_GENERATED_BODY()\npublic:\nROCKS_FUNCTION() virtual void Ping() noexcept {}\nprotected:\n~IMark() = default;\n};\n" +
                "ROCKS_INTERFACE()\nclass IPong {\nROCKS_GENERATED_BODY()\npublic:\nROCKS_FUNCTION() virtual void Ping() noexcept {}\nprotected:\n~IPong() = default;\n};\n" +
                "ROCKS_CLASS()\nclass Impl : public rocks::Object, public IMark, public IPong {\nROCKS_GENERATED_BODY()\n};\n")],
            "RMC3312", "");
        // 리플렉션하지 않은 순수 가상이 있으면 NativeOnly가 필요하다(RMC3304).
        AddRejectGroup(context, "Meta.InterfaceNativeOnly", [
            InterfacePreamble + "ROCKS_INTERFACE()\nclass IUse {\nROCKS_GENERATED_BODY()\npublic:\nvirtual void Use() noexcept = 0;\nprotected:\n~IUse() = default;\n};\n}\n"],
            "RMC3304", "NativeOnly");
        // interface는 데이터 base·참조 대상이 될 수 없다(RMC3305 — 구현 base 목록은 IF1b).
        AddRejectGroup(context, "Meta.InterfaceAsClassBase", [
            InterfaceSource("ROCKS_CLASS()\nclass Impl : public IUse {\nROCKS_GENERATED_BODY()\npublic:\nvoid Use() noexcept override {}\n};\n"),
            InterfaceSource("ROCKS_CLASS()\nclass Holder2 : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\nROCKS_PROPERTY() rocks::ObjectRef<IUse> target;\n};\n"),
            InterfaceSource("ROCKS_INTERFACE()\nstruct IMark {\nROCKS_GENERATED_BODY()\n};\nROCKS_STRUCT()\nstruct Holder2 : public IMark {\nROCKS_GENERATED_BODY()\n};\n")],
            "RMC3305", "interface");
        // 소멸자(RMC3306): public 소멸자, virtual 소멸자, 가상 함수가 있는데 소멸자 선언이 없음.
        AddRejectGroup(context, "Meta.InterfaceDestructors", [
            InterfaceSource("ROCKS_INTERFACE()\nstruct IMark {\nROCKS_GENERATED_BODY()\n~IMark() = default;\n};\n"),
            InterfaceSource("ROCKS_INTERFACE()\nclass IMark {\nROCKS_GENERATED_BODY()\nprotected:\nvirtual ~IMark() = default;\n};\n"),
            InterfaceSource("ROCKS_INTERFACE()\nclass IMark {\nROCKS_GENERATED_BODY()\npublic:\nvirtual int Count() const noexcept { return 0; }\n};\n")],
            "RMC3306", "destructor");
        // 리플렉션하지 않은 C++ base는 interface base가 아니다(이름 해석 — 헤더 파서와 같은 코드).
        AddRejectGroup(context, "Meta.InterfaceUnreflectedBase", [
            InterfacePreamble + "struct Plain {};\nROCKS_INTERFACE()\nstruct IMark : public Plain {\nROCKS_GENERATED_BODY()\n};\n}\n"],
            "RMC2003", "");
        // ROCKS_GENERATED_BODY 표지(RMC2211 — 빌드가 켜는 --require-generated-body일 때, 클래스·struct와 같다).
        suite.Add("Meta.InterfaceGeneratedBody", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(InterfacePreamble + "ROCKS_INTERFACE()\nstruct IMark {\n};\n}\n", extra: ["--require-generated-body"],
                expectedCode: "RMC2211", reason: "ROCKS_GENERATED_BODY");
        });
        // 클래스의 interface 구현 표(IF1b — IR-D4·IR-D9): 펼친 표(조상 interface를 뿌리부터, base 클래스 표 뒤에 자기 항목), Abstract 지정
        // 클래스의 남은 순수 가상, 생성 코드 컴파일(InterfaceThisOffset·RMC3310 static_assert 포함).
        suite.Add("Meta.InterfaceImplementations", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(InterfaceSource(ImplementationSource));
            using (JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(probe.Descriptor)))
            {
                Verify.That(Strings(DescriptorType(descriptor, "probe::Impl").GetProperty("interfaces")).SequenceEqual(["probe::IUse", "probe::IReuse", "probe::IMark"]),
                    "flattened table with the ancestor interface first");
                Verify.That(Strings(DescriptorType(descriptor, "probe::Impl2").GetProperty("interfaces")).SequenceEqual(["probe::IUse", "probe::IReuse", "probe::IMark", "probe::ITag"]),
                    "base class table first");
                Verify.That(Strings(DescriptorType(descriptor, "probe::Partial").GetProperty("interfaces")).SequenceEqual(["probe::IUse"]), "Abstract implementer");
                Verify.That(!DescriptorType(descriptor, "probe::IMark").TryGetProperty("interfaces", out _), "interfaces is a class key");
            }

            ProcessResult compiled = await probe.CompileGeneratedAsync();
            Verify.Equal(0, compiled.ExitCode, "generated code compiles: " + compiled.StdOut + compiled.StdErr);
        });
        // 구현 base 모양(RMC3307): 리플렉션 interface가 아닌 뒤 base(struct), private·virtual 구현 base.
        AddRejectGroup(context, "Meta.InterfaceImplementationBases", [
            InterfaceSource("ROCKS_STRUCT()\nstruct Point {\nROCKS_GENERATED_BODY()\n};\n" +
                "ROCKS_CLASS()\nclass Impl : public rocks::Object, public Point {\nROCKS_GENERATED_BODY()\n};\n"),
            InterfaceSource("ROCKS_INTERFACE()\nstruct IMark {\nROCKS_GENERATED_BODY()\n};\n" +
                "ROCKS_CLASS()\nclass Impl : public rocks::Object, private IMark {\nROCKS_GENERATED_BODY()\n};\n"),
            InterfaceSource("ROCKS_INTERFACE()\nstruct IMark {\nROCKS_GENERATED_BODY()\n};\n" +
                "ROCKS_CLASS()\nclass Impl : public rocks::Object, public virtual IMark {\nROCKS_GENERATED_BODY()\n};\n")],
            "RMC3307", "");
        // 같은 interface 두 번: interface 상속으로 이미 포함, base 클래스가 이미 구현. C++에서 하위 객체가 둘이라 clang 앞단은
        // -Werror,-Winaccessible-base로 먼저 거부한다(RMC3000). RMC3308은 clang 진단이 없는 앞단(헤더 파서 — IR-D13)의 같은 판정이다.
        AddRejectGroup(context, "Meta.InterfaceImplementedTwice", [
            InterfaceSource(ReuseSource + "ROCKS_CLASS()\nclass Impl : public rocks::Object, public IReuse, public IUse {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "void Use() noexcept override {}\n};\n"),
            InterfaceSource("ROCKS_INTERFACE()\nstruct IMark {\nROCKS_GENERATED_BODY()\n};\n" +
                "ROCKS_CLASS()\nclass Impl : public rocks::Object, public IMark {\nROCKS_GENERATED_BODY()\n};\n" +
                "ROCKS_CLASS()\nclass Impl2 : public Impl, public IMark {\nROCKS_GENERATED_BODY()\n};\n")],
            "RMC3000", "ambiguity");
        // EditorOnly가 아닌 클래스가 EditorOnly interface를 구현(RMC3309).
        AddRejectGroup(context, "Meta.InterfaceEditorOnlyImplementation", [
            InterfaceSource("ROCKS_INTERFACE(EditorOnly)\nstruct IEd {\nROCKS_GENERATED_BODY()\n};\n" +
                "ROCKS_CLASS()\nclass Impl : public rocks::Object, public IEd {\nROCKS_GENERATED_BODY()\n};\n")],
            "RMC3309", "EditorOnly");
        // 누락 구현(RMC3310 — 생성 static_assert): interface 함수를 구현하지 않음, 자기 순수 가상이 남음(Abstract 지정 없음), base 클래스가
        // 구현한 표만 물려받은 파생에 자기 순수 가상이 남음. 모두 해석
        // 단계는 통과하고(clang 앞단은 Abstract를 추론한다) 메타 컴파일러의 생성 코드 검증 컴파일이 RMC3310 문구로 거부한다(RMC3000 진단 안).
        AddRejectGroup(context, "Meta.InterfaceMissingImplementation", [
            InterfaceSource("ROCKS_CLASS()\nclass Impl : public rocks::Object, public IUse {\nROCKS_GENERATED_BODY()\n};\n"),
            InterfaceSource("ROCKS_INTERFACE()\nstruct IMark {\nROCKS_GENERATED_BODY()\n};\n" +
                "ROCKS_CLASS()\nclass Impl : public rocks::Object, public IMark {\nROCKS_GENERATED_BODY()\npublic:\nvirtual void Tick() noexcept = 0;\n};\n"),
            InterfaceSource("ROCKS_INTERFACE()\nstruct IMark {\nROCKS_GENERATED_BODY()\n};\n" +
                "ROCKS_CLASS()\nclass Impl : public rocks::Object, public IMark {\nROCKS_GENERATED_BODY()\n};\n" +
                "ROCKS_CLASS()\nclass Impl2 : public Impl {\nROCKS_GENERATED_BODY()\npublic:\nvirtual void Tick() noexcept = 0;\n};\n")],
            "RMC3000", "RMC3310");
        // interface의 Sparks binding(IF2 — 10절): 노출 지정·상속·NotScriptType, schema kind·base·functions·scriptImplementable, 클래스
        // `interfaces` 최소 집합(비노출 interface의 노출 조상·비노출 기반 클래스가 구현한 노출 interface·노출 base가 이미 닿는 것 제외).
        suite.Add("Meta.InterfaceSparksBinding", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(InterfacePreamble +
                "ROCKS_INTERFACE(ScriptType)\nclass IScore {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "ROCKS_FUNCTION(ScriptCallable) virtual rocks::int32 Score(rocks::int32 bonus) noexcept = 0;\nprotected:\n~IScore() = default;\n};\n" +
                "ROCKS_INTERFACE(NotScriptType)\nclass IScore2 : public IScore {\nROCKS_GENERATED_BODY()\nprotected:\n~IScore2() = default;\n};\n" +
                "ROCKS_INTERFACE(ScriptType)\nclass IRank {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "ROCKS_FUNCTION(ScriptCallable, Pure) virtual rocks::int32 Rank() const noexcept = 0;\nprotected:\n~IRank() = default;\n};\n" +
                "ROCKS_INTERFACE(ScriptType, NativeOnly)\nclass INative {\nROCKS_GENERATED_BODY()\npublic:\nvirtual void Hide() noexcept = 0;\n" +
                "protected:\n~INative() = default;\n};\n" +
                "ROCKS_INTERFACE(ScriptType)\nclass IPick {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "ROCKS_FUNCTION(ScriptCallable) virtual void Pick(rocks::ObjectHandle item) noexcept { (void)item; }\nprotected:\n~IPick() = default;\n};\n" +
                "ROCKS_CLASS(ScriptType)\nclass Impl : public rocks::Object, public IScore2 {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "rocks::int32 Score(rocks::int32 bonus) noexcept override { return bonus; }\n};\n" +
                "ROCKS_CLASS()\nclass Impl2 : public Impl, public IRank, public INative {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "rocks::int32 Rank() const noexcept override { return 1; }\nvoid Hide() noexcept override {}\n};\n" +
                "ROCKS_CLASS(NotScriptType)\nclass Concealed : public rocks::Object, public IScore {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "rocks::int32 Score(rocks::int32 bonus) noexcept override { return bonus; }\n};\n" +
                "ROCKS_CLASS(ScriptType)\nclass Shown : public Concealed {\nROCKS_GENERATED_BODY()\n};\n}\n");
            using JsonDocument schema = JsonDocument.Parse(File.ReadAllBytes(probe.BindingSchema));
            JsonElement score = BindingType(schema, "IScore");
            Verify.Equal("interface", score.GetProperty("kind").GetString(), "interface kind");
            Verify.That(!score.TryGetProperty("scriptImplementable", out _), "implementable by default");
            Verify.That(score.GetProperty("functions").EnumerateArray().Any(), "ScriptCallable interface function");
            Verify.Equal(false, BindingType(schema, "INative").GetProperty("scriptImplementable").GetBoolean(), "NativeOnly interface");
            // ObjectHandle 인자는 `Object?`라 Sparks가 구현할 수 있다(SparksBinding 개정 16 — ScriptRuntime 49장 ob-D2).
            JsonElement pick = BindingType(schema, "IPick");
            Verify.That(!pick.TryGetProperty("scriptImplementable", out _), "an ObjectHandle argument keeps the interface implementable");
            Verify.Equal("Object?", pick.GetProperty("functions")[0].GetProperty("parameters")[0].GetProperty("type").GetString(), "ObjectHandle is Object?");
            Verify.That(!schema.RootElement.GetProperty("types").EnumerateArray().Any(type => type.GetProperty("name").GetString() == "IScore2"),
                "NotScriptType interface is hidden");
            string[] Implemented(string name) => BindingType(schema, name).TryGetProperty("interfaces", out JsonElement list)
                ? list.EnumerateArray().Select(item => item.GetString() ?? "").ToArray() : [];
            Verify.That(Implemented("Impl").SequenceEqual(["IScore"]), "exposed ancestor of a hidden interface");
            Verify.That(Implemented("Impl2").SequenceEqual(["IRank", "INative"]), "exposed base covers its interfaces");
            Verify.That(Implemented("Shown").SequenceEqual(["IScore"]), "hidden base class does not hide its interfaces");
        });
        // Sparks class가 구현할 수 있는 노출 interface는 사슬의 모든 리플렉션 함수가 ScriptCallable이다(RMC2610 — base interface 함수 포함).
        AddRejectGroup(context, "Meta.InterfaceSparksImplementable", [
            InterfaceSource("ROCKS_INTERFACE(ScriptType)\nclass IMark {\nROCKS_GENERATED_BODY()\npublic:\nROCKS_FUNCTION() virtual void Ping() noexcept {}\n" +
                "protected:\n~IMark() = default;\n};\n"),
            InterfaceSource(ScoreSource + "ROCKS_INTERFACE(ScriptType)\nclass IScore2 : public IScore {\nROCKS_GENERATED_BODY()\nprotected:\n~IScore2() = default;\n};\n"),
            // 사슬의 interface도 노출이어야 한다(비노출 base가 schema `base`를 끊는다).
            InterfaceSource("ROCKS_INTERFACE(NotScriptType)\nstruct IMark {\nROCKS_GENERATED_BODY()\n};\n" +
                "ROCKS_INTERFACE(ScriptType)\nstruct ITag : public IMark {\nROCKS_GENERATED_BODY()\n};\n")],
            "RMC2610", "");
        // EditorOnly interface는 노출할 수 없다(클래스와 같은 RMC2607).
        AddRejectGroup(context, "Meta.InterfaceSparksEditorOnly", [
            InterfacePreamble + "ROCKS_INTERFACE(ScriptType, EditorOnly)\nstruct IEd {\nROCKS_GENERATED_BODY()\n};\n}\n"],
            "RMC2607", "");
        // 지정자·마커: 모르는 지정자, ROCKS_CLASS와 겹친 마커.
        AddRejectGroup(context, "Meta.InterfaceSpecifiers", [
            InterfacePreamble + "ROCKS_INTERFACE(Abstract)\nstruct IMark {\nROCKS_GENERATED_BODY()\n};\n}\n",
            InterfacePreamble + "ROCKS_INTERFACE()\nROCKS_CLASS()\nstruct IMark {\nROCKS_GENERATED_BODY()\n};\n}\n",
            InterfacePreamble + "ROCKS_INTERFACE()\ntemplate <class T>\nstruct IMark {\nROCKS_GENERATED_BODY()\n};\n}\n"],
            "RMC2000", "");
    }
}

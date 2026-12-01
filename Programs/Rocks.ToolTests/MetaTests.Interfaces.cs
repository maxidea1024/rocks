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
        AddRejectGroup(context, "Meta.InterfaceFunctions", [
            InterfaceSource("ROCKS_INTERFACE()\nclass IMark {\nROCKS_GENERATED_BODY()\npublic:\nROCKS_FUNCTION() virtual void Ping() noexcept {}\n};\n")],
            "RMC3303", "IF1c");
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
        // 지정자·마커: 모르는 지정자, ROCKS_CLASS와 겹친 마커.
        AddRejectGroup(context, "Meta.InterfaceSpecifiers", [
            InterfacePreamble + "ROCKS_INTERFACE(Abstract)\nstruct IMark {\nROCKS_GENERATED_BODY()\n};\n}\n",
            InterfacePreamble + "ROCKS_INTERFACE()\nROCKS_CLASS()\nstruct IMark {\nROCKS_GENERATED_BODY()\n};\n}\n",
            InterfacePreamble + "ROCKS_INTERFACE()\ntemplate <class T>\nstruct IMark {\nROCKS_GENERATED_BODY()\n};\n}\n"],
            "RMC2000", "");
    }
}

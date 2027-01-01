using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// meta 시험 중 선언 subobject(ROCKS_PROPERTY(Subobject·Root·AttachParent)·ROCKS_CLASS(SubobjectList·SubobjectRoot·SubobjectAttach)·
// InitSubobjectDefaults — Docs/Design/Prefab 10.2절)다: descriptor schema 10의 subobjects(펼친 표·소유 구조 지정자), 생성 schema·연산표, 생성
// 코드 컴파일, 거부 사례(RMC3001 지정자 조합, RMC3002 소유·타입·상속 규칙, RMC3003 hook 모양, RMC2100 field ↔ subobject kind 변경).
internal static partial class MetaTests
{
    private const string SubobjectPreamble = "#include <Meta/Annotations.h>\n#include <Object/ObjectRefs.h>\n#include <Object/Object.h>\n" +
        "#include <Core/Text/String.h>\n#include <Core/Result.h>\n#include <Object/ObjectRefArray.h>\nnamespace rocks {\nclass SubobjectDefaultsContext;\n}\nnamespace probe {\n" +
        "ROCKS_CLASS()\nclass Part : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\nROCKS_PROPERTY() rocks::int32 count = 0;\n};\n" +
        "ROCKS_CLASS(SubobjectAttach = \"parent\")\nclass ScenePart : public Part {\nROCKS_GENERATED_BODY()\npublic:\n" +
        "ROCKS_PROPERTY() rocks::WeakObjectRef<ScenePart> parent;\n};\n";

    // 소유 클래스 Owner(소유 목록 parts, root 필드 root)의 원본이다. members는 Owner 안(protected 구역), extra는 Owner 뒤에 둔다.
    private static string SubobjectOwner(string members, string extra = "", string ownerSpecifiers = "SubobjectList = \"parts\", SubobjectRoot = \"root\"") =>
        SubobjectPreamble + $"ROCKS_CLASS({ownerSpecifiers})\nclass Owner : public rocks::Object {{\nROCKS_GENERATED_BODY()\npublic:\n" +
        "explicit Owner(rocks::Allocator& allocator) noexcept : parts(allocator) {}\nROCKS_PROPERTY() rocks::ObjectRefArray<Part> parts;\n" +
        "ROCKS_PROPERTY() rocks::ObjectRef<ScenePart> root;\nprotected:\n" + members + "\n};\n" + extra + "}\n";

    private static void RegisterSubobjects(MetaContext context)
    {
        var (suite, options, actualEnvironment, generator, compiler) = context;
        suite.Add("Meta.SubobjectTable", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(SubobjectOwner(
                "ROCKS_PROPERTY(Subobject, AttachParent = \"body\") rocks::ObjectRef<ScenePart> arm;\n" +
                "ROCKS_PROPERTY(Subobject, Root) rocks::ObjectRef<ScenePart> body;\n" +
                "ROCKS_PROPERTY(Subobject) rocks::ObjectRef<Part> plain;\n" +
                "public:\nstatic rocks::Result<void> InitSubobjectDefaults(rocks::SubobjectDefaultsContext&) noexcept { return rocks::Result<void>::Success(); }",
                "ROCKS_CLASS()\nclass Sub : public Owner {\nROCKS_GENERATED_BODY()\npublic:\nusing Owner::Owner;\nprotected:\n" +
                "ROCKS_PROPERTY(Subobject, Name = \"Hand\") rocks::ObjectRef<ScenePart> hand_;\n};\n"));
            using (JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(probe.Descriptor)))
            {
                Verify.Equal(Rocks.MetaCompiler.ModuleDescriptor.DescriptorSchema, descriptor.RootElement.GetProperty("schema").GetInt32(), "descriptor schema");
                JsonElement owner = DescriptorType(descriptor, "probe::Owner").GetProperty("subobjects");
                Verify.That(owner.GetProperty("list").ValueKind == JsonValueKind.String && owner.GetProperty("root").ValueKind == JsonValueKind.String &&
                    owner.GetProperty("attach").ValueKind == JsonValueKind.Null, "owner structure specifiers");
                string Entries(JsonElement subobjects) => string.Join(";", subobjects.GetProperty("entries").EnumerateArray().Select(entry =>
                    $"{entry.GetProperty("toolName").GetString()}:{entry.GetProperty("attachParent").GetInt32()}:{entry.GetProperty("root").GetBoolean()}"));
                // 자기 Root가 맨 앞, 나머지는 선언 순서다. arm은 body에, plain은 부착 지정자가 없는 타입이라 붙지 않는다.
                Verify.Equal("body:-1:True;arm:0:False;plain:-1:False", Entries(owner), "owner table");
                JsonElement sub = DescriptorType(descriptor, "probe::Sub").GetProperty("subobjects");
                Verify.Equal("body:-1:True;arm:0:False;plain:-1:False;Hand:0:False", Entries(sub), "derived table keeps the base prefix");
                Verify.Equal(owner.GetProperty("list").GetString(), sub.GetProperty("list").GetString(), "list specifier inherited");
                JsonElement scene = DescriptorType(descriptor, "probe::ScenePart").GetProperty("subobjects");
                Verify.That(scene.GetProperty("attach").ValueKind == JsonValueKind.String, "attach specifier");
            }

            string generated = Compact(probe.GeneratedText());
            Verify.That(generated.Contains("staticconstSubobjectSchemasubobjects[]", StringComparison.Ordinal), "schema table:\n" + generated);
            Verify.That(generated.Contains("static_cast<uint32>(SubobjectFlags::Root)", StringComparison.Ordinal), "root flag");
            Verify.That(generated.Contains("ops.initSubobjectDefaults=&::probe::Owner::InitSubobjectDefaults;", StringComparison.Ordinal), "owner hook");
            Verify.That(generated.Contains("Span<constRuntimeSubobjectOps>(subobjects,4)", StringComparison.Ordinal), "derived ops table");
            ProcessResult compiled = await probe.CompileGeneratedAsync();
            Verify.Equal(0, compiled.ExitCode, "generated code compiles: " + compiled.StdOut + compiled.StdErr);
        });

        // 소유 목록과 root 필드가 rocks::Object면 어느 클래스든 선언할 수 있다. Object는 클래스 표에 없는 base다.
        suite.Add("Meta.SubobjectListOfObjects", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(SubobjectOwner(
                "ROCKS_PROPERTY(Subobject, Root) rocks::ObjectRef<ScenePart> body;\nROCKS_PROPERTY(Subobject) rocks::ObjectRef<Part> plain;")
                .Replace("rocks::ObjectRefArray<Part> parts", "rocks::ObjectRefArray<rocks::Object> parts", StringComparison.Ordinal)
                .Replace("rocks::ObjectRef<ScenePart> root", "rocks::ObjectRef<rocks::Object> root", StringComparison.Ordinal));
            using (JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(probe.Descriptor)))
            {
                JsonElement entries = DescriptorType(descriptor, "probe::Owner").GetProperty("subobjects").GetProperty("entries");
                Verify.Equal(2, entries.GetArrayLength(), "owner table");
            }

            ProcessResult compiled = await probe.CompileGeneratedAsync();
            Verify.Equal(0, compiled.ExitCode, "generated code compiles: " + compiled.StdOut + compiled.StdErr);
        });

        // 지정자 조합(RMC3001): Subobject 없는 Root·AttachParent, Root와 AttachParent 함께, 저장·통지 지정자와 함께, 잘못된 클래스 지정자 값.
        AddRejectGroup(context, "Meta.SubobjectSpecifiers", [
            SubobjectOwner("ROCKS_PROPERTY(Root) rocks::ObjectRef<ScenePart> body;"),
            SubobjectOwner("ROCKS_PROPERTY(AttachParent = \"x\") rocks::ObjectRef<ScenePart> body;"),
            SubobjectOwner("ROCKS_PROPERTY(Subobject, Root, AttachParent = \"x\") rocks::ObjectRef<ScenePart> body;"),
            SubobjectOwner("ROCKS_PROPERTY(Subobject, Transient) rocks::ObjectRef<ScenePart> body;"),
            SubobjectOwner("ROCKS_PROPERTY(Subobject, Notify) rocks::ObjectRef<ScenePart> body;"),
            SubobjectOwner("", ownerSpecifiers: "SubobjectList = \"not a name\"")],
            "RMC3001", "Subobject");
        // 소유·타입·상속 규칙(RMC3002).
        AddRejectGroup(context, "Meta.SubobjectRules", [
            // 소유 목록 지정자가 없다.
            SubobjectOwner("ROCKS_PROPERTY(Subobject) rocks::ObjectRef<ScenePart> body;", ownerSpecifiers: ""),
            // private 필드.
            SubobjectOwner("private:\nROCKS_PROPERTY(Subobject) rocks::ObjectRef<ScenePart> body;"),
            // ObjectRef가 아니다.
            SubobjectOwner("ROCKS_PROPERTY(Subobject) rocks::int32 body = 0;"),
            // 목록 원소 타입의 파생이 아니다.
            SubobjectOwner("ROCKS_PROPERTY(Subobject) rocks::ObjectRef<Owner> body;"),
            // Root 둘(상속 포함).
            SubobjectOwner("ROCKS_PROPERTY(Subobject, Root) rocks::ObjectRef<ScenePart> body;",
                "ROCKS_CLASS()\nclass Sub : public Owner {\nROCKS_GENERATED_BODY()\npublic:\nusing Owner::Owner;\nprotected:\n" +
                "ROCKS_PROPERTY(Subobject, Root) rocks::ObjectRef<ScenePart> hand;\n};\n"),
            // 없는 AttachParent.
            SubobjectOwner("ROCKS_PROPERTY(Subobject, AttachParent = \"missing\") rocks::ObjectRef<ScenePart> body;"),
            // 부착 지정자가 없는 타입을 AttachParent로.
            SubobjectOwner("ROCKS_PROPERTY(Subobject) rocks::ObjectRef<Part> plain;\nROCKS_PROPERTY(Subobject, AttachParent = \"plain\") rocks::ObjectRef<ScenePart> body;"),
            // 상속한 소유 목록 지정자를 다시 쓴다.
            SubobjectOwner("", "ROCKS_CLASS(SubobjectList = \"parts\")\nclass Sub : public Owner {\nROCKS_GENERATED_BODY()\npublic:\nusing Owner::Owner;\n};\n"),
            // 이름이 글자·숫자로 시작하지 않는다.
            SubobjectOwner("ROCKS_PROPERTY(Subobject, Name = \"_body\") rocks::ObjectRef<ScenePart> body;"),
            // 장치 예약어 이름.
            SubobjectOwner("ROCKS_PROPERTY(Subobject, Name = \"com0\") rocks::ObjectRef<ScenePart> body;"),
            // EditorOnly 타입.
            SubobjectOwner("ROCKS_PROPERTY(Subobject) rocks::ObjectRef<EdPart> body;").Replace("ROCKS_CLASS(SubobjectList",
                "ROCKS_CLASS(EditorOnly)\nclass EdPart : public Part {\nROCKS_GENERATED_BODY()\n};\nROCKS_CLASS(SubobjectList", StringComparison.Ordinal),
            // Abstract 타입.
            SubobjectOwner("ROCKS_PROPERTY(Subobject) rocks::ObjectRef<AbsPart> body;").Replace("ROCKS_CLASS(SubobjectList",
                "ROCKS_CLASS(Abstract)\nclass AbsPart : public Part {\nROCKS_GENERATED_BODY()\npublic:\nvirtual void Tick() noexcept = 0;\n};\nROCKS_CLASS(SubobjectList",
                StringComparison.Ordinal),
            // Root 타입이 root 필드 타입의 파생이 아니다.
            SubobjectOwner("ROCKS_PROPERTY(Subobject, Root) rocks::ObjectRef<Part> body;"),
            // SubobjectRoot 필드 자신을 Subobject로.
            SubobjectOwner("ROCKS_PROPERTY(Subobject) rocks::ObjectRef<ScenePart> body;",
                ownerSpecifiers: "SubobjectList = \"parts\", SubobjectRoot = \"body\""),
            // 부착 부모 타입이 부착 필드 타입(WeakObjectRef<ScenePart>)의 파생이 아니다.
            SubobjectOwner("ROCKS_PROPERTY(Subobject) rocks::ObjectRef<OtherPart> other;\nROCKS_PROPERTY(Subobject, AttachParent = \"other\") rocks::ObjectRef<ScenePart> body;")
                .Replace("ROCKS_CLASS(SubobjectList", "ROCKS_CLASS(SubobjectAttach = \"link\")\nclass OtherPart : public Part {\nROCKS_GENERATED_BODY()\npublic:\n" +
                    "ROCKS_PROPERTY() rocks::WeakObjectRef<OtherPart> link;\n};\nROCKS_CLASS(SubobjectList", StringComparison.Ordinal),
            // 소유 구조 지정자는 자기 필드만 가리킨다(base 필드 불가).
            SubobjectOwner("", "ROCKS_CLASS()\nclass ListBase : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "explicit ListBase(rocks::Allocator& allocator) noexcept : items(allocator) {}\nROCKS_PROPERTY() rocks::ObjectRefArray<Part> items;\n};\n" +
                "ROCKS_CLASS(SubobjectList = \"items\")\nclass ListHolder : public ListBase {\nROCKS_GENERATED_BODY()\npublic:\nusing ListBase::ListBase;\n};\n"),
            // 소유 구조 지정자가 EditorOnly 필드를 가리킨다.
            SubobjectOwner(EditorDataOpen + "ROCKS_PROPERTY(EditorOnly) rocks::ObjectRef<ScenePart> edRoot;\n#endif",
                ownerSpecifiers: "SubobjectList = \"parts\", SubobjectRoot = \"edRoot\"")],
            "RMC3002", "ubobject");
        // hook 모양(RMC3003): 비정적, 매개변수 형식이 다름.
        AddRejectGroup(context, "Meta.SubobjectDefaultsHook", [
            SubobjectOwner("public:\nrocks::Result<void> InitSubobjectDefaults(rocks::SubobjectDefaultsContext&) noexcept { return rocks::Result<void>::Success(); }"),
            SubobjectOwner("public:\nstatic rocks::Result<void> InitSubobjectDefaults(rocks::int32) noexcept { return rocks::Result<void>::Success(); }")],
            "RMC3003", "InitSubobjectDefaults");
        // field로 등록된 이름을 Subobject로 바꾸면 ID를 조용히 새로 받지 않는다(RMC2100).
        AddRejectGroup(context, "Meta.SubobjectIdentityKind", [
            SubobjectOwner("ROCKS_PROPERTY(Subobject) rocks::ObjectRef<ScenePart> legacy;")],
            "RMC2100", "Subobject");
        RegisterSubobjectClasses(context);
    }

    // 상속 subobject 형 교체(ROCKS_CLASS(SubobjectClass(…)) — Docs/Design/Prefab 16.40절 PF1f1)의 원본이다. Owner 표는 body(Root)·arm(body에
    // 부착)·plain이다. 교체 형 FancyPart·FancierPart는 그 형을 쓰는 Swap·Swap2 **뒤에** 선언해 같은 모듈 등록 순서(교체 형 먼저)를 본다.
    private const string SubobjectClassMembers = "ROCKS_PROPERTY(Subobject, Root) rocks::ObjectRef<ScenePart> body;\n" +
        "ROCKS_PROPERTY(Subobject, AttachParent = \"body\") rocks::ObjectRef<ScenePart> arm;\nROCKS_PROPERTY(Subobject) rocks::ObjectRef<Part> plain;";

    private static string SubobjectClassDerived(string name, string baseName, string specifiers, string members = "") =>
        $"ROCKS_CLASS({specifiers})\nclass {name} : public {baseName} {{\nROCKS_GENERATED_BODY()\npublic:\nusing {baseName}::{baseName};\n{members}}};\n";

    private static string SubobjectClassSource(string swapSpecifiers, string extra = "", string swap2Specifiers = "") =>
        SubobjectOwner(SubobjectClassMembers,
            SubobjectClassDerived("Swap", "Owner", swapSpecifiers) +
            (swap2Specifiers.Length == 0 ? "" : SubobjectClassDerived("Swap2", "Swap", swap2Specifiers)) +
            "ROCKS_CLASS()\nclass FancyPart : public ScenePart {\nROCKS_GENERATED_BODY()\npublic:\nROCKS_PROPERTY() rocks::int32 shine = 0;\n};\n" +
            "ROCKS_CLASS()\nclass FancierPart : public FancyPart {\nROCKS_GENERATED_BODY()\n};\n" +
            "ROCKS_CLASS()\nclass PlainPlus : public Part {\nROCKS_GENERATED_BODY()\n};\n" + extra);

    private static void RegisterSubobjectClasses(MetaContext context)
    {
        var (suite, options, actualEnvironment, generator, compiler) = context;
        suite.Add("Meta.SubobjectClass", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            // Swap은 Root 항목 body와 일반 항목 plain(앞 `::` 없는 철자)을 바꾸고, Swap2는 body를 한 번 더 단조 교체한다.
            await probe.GenerateAsync(SubobjectClassSource("SubobjectClass(plain = \"probe::PlainPlus\", body = \"::probe::FancyPart\")",
                swap2Specifiers: "SubobjectClass(body = \"::probe::FancierPart\")"));
            using (JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(probe.Descriptor)))
            {
                string Entries(string type) => string.Join(";", DescriptorType(descriptor, type).GetProperty("subobjects").GetProperty("entries").EnumerateArray()
                    .Select(entry => $"{entry.GetProperty("toolName").GetString()}:{entry.GetProperty("type").GetString()}:{entry.GetProperty("attachParent").GetInt32()}:" +
                        $"{entry.GetProperty("root").GetBoolean()}:{entry.GetProperty("owner").GetString()}"));
                // 표 모양(순서·부착·Root·선언 클래스)은 base 그대로이고 형 칸만 바뀐다.
                Verify.Equal("body:probe::ScenePart:-1:True:probe::Owner;arm:probe::ScenePart:0:False:probe::Owner;plain:probe::Part:-1:False:probe::Owner",
                    Entries("probe::Owner"), "owner table");
                Verify.Equal("body:probe::FancyPart:-1:True:probe::Owner;arm:probe::ScenePart:0:False:probe::Owner;plain:probe::PlainPlus:-1:False:probe::Owner",
                    Entries("probe::Swap"), "replaced table");
                Verify.Equal("body:probe::FancierPart:-1:True:probe::Owner;arm:probe::ScenePart:0:False:probe::Owner;plain:probe::PlainPlus:-1:False:probe::Owner",
                    Entries("probe::Swap2"), "re-replaced table keeps the inherited replacement");
                JsonElement swapBody = DescriptorType(descriptor, "probe::Swap").GetProperty("subobjects").GetProperty("entries")[0];
                Verify.Equal(DescriptorType(descriptor, "probe::FancyPart").GetProperty("id").GetString(), swapBody.GetProperty("typeId").GetString(), "replacement type id");
                Verify.Equal(DescriptorType(descriptor, "probe::Owner").GetProperty("subobjects").GetProperty("entries")[0].GetProperty("id").GetString(),
                    swapBody.GetProperty("id").GetString(), "subobject id is unchanged");
            }

            string generated = Compact(probe.GeneratedText());
            foreach (string expected in new[]
            {
                "static_assert(IsBaseOfV<::probe::ScenePart, ::probe::FancyPart> && !IsSameV<::probe::ScenePart, ::probe::FancyPart>",
                "static_assert(IsBaseOfV<::probe::Part, ::probe::PlainPlus> && !IsSameV<::probe::Part, ::probe::PlainPlus>",
                "static_assert(IsBaseOfV<::probe::ScenePart, ::probe::FancierPart> && !IsSameV<::probe::ScenePart, ::probe::FancierPart>"
            })
            {
                Verify.That(generated.Contains(Compact(expected), StringComparison.Ordinal), "generated replacement check missing: " + expected + "\n" + generated);
            }

            string aggregate = Compact(File.ReadAllText(probe.ModuleSource));
            int Registered(string name) => aggregate.IndexOf($"GeneratedType<::probe::{name}>::Schema()", StringComparison.Ordinal);
            Verify.That(Registered("Owner") >= 0 && Registered("FancyPart") < Registered("Swap") && Registered("PlainPlus") < Registered("Swap") &&
                Registered("FancierPart") < Registered("Swap2") && Registered("Swap") < Registered("Swap2"),
                "replacement types are registered before the classes that use them:\n" + aggregate);
            ProcessResult compiled = await probe.CompileGeneratedAsync();
            Verify.Equal(0, compiled.ExitCode, "generated code compiles: " + compiled.StdOut + compiled.StdErr);
        });

        // 교체 규칙(RMC3002): 상속하지 않은 키, 자기 subobject 키, 파생이 아닌 형(형제·base 방향), 같은 형, Abstract·EditorOnly 형, 단조가
        // 아닌 재교체, 풀리지 않는 철자, 리플렉션되지 않은 C++ 형.
        const string otherScene = "ROCKS_CLASS()\nclass OtherScene : public ScenePart {\nROCKS_GENERATED_BODY()\n};\n";
        AddRejectGroup(context, "Meta.SubobjectClassRules", [
            SubobjectClassSource("SubobjectClass(missing = \"::probe::FancyPart\")"),
            SubobjectClassSource("SubobjectClass(plain = \"::probe::PlainPlus\")",
                SubobjectClassDerived("Sub", "Owner", "SubobjectClass(hand = \"::probe::FancyPart\")",
                    "protected:\nROCKS_PROPERTY(Subobject) rocks::ObjectRef<ScenePart> hand;\n")),
            SubobjectClassSource("SubobjectClass(plain = \"::probe::ScenePart\", body = \"::probe::Part\")"),
            SubobjectClassSource("SubobjectClass(body = \"::probe::PlainPlus\")"),
            SubobjectClassSource("SubobjectClass(body = \"::probe::ScenePart\")"),
            SubobjectClassSource("SubobjectClass(body = \"::probe::AbsScene\")",
                "ROCKS_CLASS(Abstract)\nclass AbsScene : public ScenePart {\nROCKS_GENERATED_BODY()\npublic:\nvirtual void Tick() noexcept = 0;\n};\n"),
            SubobjectClassSource("SubobjectClass(body = \"::probe::EdScene\")", "ROCKS_CLASS(EditorOnly)\nclass EdScene : public ScenePart {\nROCKS_GENERATED_BODY()\n};\n"),
            SubobjectClassSource("SubobjectClass(body = \"::probe::FancyPart\")", otherScene, swap2Specifiers: "SubobjectClass(body = \"::probe::OtherScene\")"),
            SubobjectClassSource("SubobjectClass(body = \"::probe::Nope\")"),
            SubobjectClassSource("SubobjectClass(body = \"::probe::Unreflected\")", "struct Unreflected : ScenePart {\nusing ScenePart::ScenePart;\n};\n"),
            // 교체하는 클래스 자신, 리플렉션 struct·enum, C++ 별칭 철자(두 앞단 모두 거부 — 16.40.3).
            SubobjectClassSource("SubobjectClass(body = \"::probe::Swap\")"),
            SubobjectClassSource("SubobjectClass(body = \"::probe::Blob\")", "ROCKS_STRUCT()\nstruct Blob {\nROCKS_GENERATED_BODY()\nROCKS_PROPERTY() rocks::int32 value = 0;\n};\n"),
            SubobjectClassSource("SubobjectClass(body = \"::probe::Tint\")", "ROCKS_ENUM()\nenum class Tint : rocks::uint8 { Dark = 0 };\n"),
            SubobjectClassSource("SubobjectClass(body = \"::probe::FancyAlias\")", "using FancyAlias = FancyPart;\n")],
            "RMC3002", "SubobjectClass");
        // 묶음 안 키 중복은 지정자 Parse의 일반 오류다.
        AddRejectGroup(context, "Meta.SubobjectClassDuplicateKey", [
            SubobjectClassSource("SubobjectClass(body = \"::probe::FancyPart\", body = \"::probe::FancierPart\")")],
            "RMC2000", "duplicate specifier");
        // 지정자 모양(RMC3001): 빈 묶음, 문자열이 아닌 값.
        AddRejectGroup(context, "Meta.SubobjectClassSpecifier", [
            SubobjectClassSource("SubobjectClass()"),
            SubobjectClassSource("SubobjectClass(body = 3)")],
            "RMC3001", "SubobjectClass");
    }
}

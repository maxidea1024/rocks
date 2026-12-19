using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// meta 시험 중 binding 용도 지정자(ROCKS_PROPERTY(BindInput)·BindOutput·BindContext·BindOptional — Docs/Design/StateTree/07-PropertyBinding.ko.md
// 7.3절)다: 생성 schema의 FieldFlags(16384·32768·65536·131072), descriptor schema 23의 flag, 클래스 필드·struct 멤버 모두 받음, 생성 코드 컴파일,
// 거부 사례(RMC2214 — 용도 둘 이상·BindOptional 단독·EditorOnly 필드, RMC2805 — 이벤트 필드).
internal static partial class MetaTests
{
    private const string BindUsagePreamble = "#include <Meta/Annotations.h>\n#include <Object/Object.h>\n#include <Object/Event.h>\nnamespace probe {\n";

    // binding 멤버를 둔 struct Slots와 클래스 Holder의 원본이다.
    private static string BindUsageValue(string structMembers, string classMembers = "") =>
        BindUsagePreamble + "ROCKS_STRUCT()\nstruct Slots {\nROCKS_GENERATED_BODY()\n" + structMembers + "\n};\n" +
        "ROCKS_CLASS()\nclass Holder : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\n" +
        "explicit Holder(rocks::Allocator&) noexcept {}\nROCKS_PROPERTY() rocks::int32 plain = 0;\n" + classMembers + "\n};\n}\n";

    private static void RegisterBindUsage(MetaContext context)
    {
        var (suite, options, actualEnvironment, generator, compiler) = context;
        suite.Add("Meta.BindingSpecifiers", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(BindUsageValue(
                "ROCKS_PROPERTY(BindInput) rocks::int32 input = 0;\n" +
                "ROCKS_PROPERTY(BindOutput) float output = 0.0f;\n" +
                "ROCKS_PROPERTY(BindContext) rocks::int32 context = 0;\n" +
                "ROCKS_PROPERTY(BindInput, BindOptional, SaveGame) rocks::int32 optional = 0;",
                "ROCKS_PROPERTY(BindOutput) rocks::int32 result = 0;"));
            using (JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(probe.Descriptor)))
            {
                Verify.Equal(Rocks.MetaCompiler.ModuleDescriptor.DescriptorSchema, descriptor.RootElement.GetProperty("schema").GetInt32(), "descriptor schema");
                JsonElement slots = DescriptorType(descriptor, "probe::Slots");
                JsonElement holder = DescriptorType(descriptor, "probe::Holder");
                JsonElement Field(JsonElement type, string name) =>
                    type.GetProperty("fields").EnumerateArray().Single(field => field.GetProperty("name").GetString() == name);
                Verify.That(Strings(Field(slots, "input").GetProperty("flags")).SequenceEqual(["BindInput"]), "BindInput flag");
                Verify.That(Strings(Field(slots, "output").GetProperty("flags")).SequenceEqual(["BindOutput"]), "BindOutput flag");
                Verify.That(Strings(Field(slots, "context").GetProperty("flags")).SequenceEqual(["BindContext"]), "BindContext flag");
                Verify.That(Strings(Field(slots, "optional").GetProperty("flags")).SequenceEqual(["SaveGame", "BindInput", "BindOptional"]),
                    "BindOptional after BindInput and other flags");
                Verify.That(Strings(Field(holder, "result").GetProperty("flags")).SequenceEqual(["BindOutput"]), "class field BindOutput");
                Verify.That(Strings(Field(holder, "plain").GetProperty("flags")).Length == 0, "plain field");
            }

            // 생성 schema의 flag 값: 16384·32768·65536, BindInput + BindOptional + SaveGame = 16384 + 131072 + 64 = 147520.
            string generated = Compact(probe.GeneratedText());
            Verify.That(generated.Contains("FieldKind::Value,16384u", StringComparison.Ordinal), "BindInput 16384:\n" + generated);
            Verify.That(generated.Contains("FieldKind::Value,32768u", StringComparison.Ordinal), "BindOutput 32768");
            Verify.That(generated.Contains("FieldKind::Value,65536u", StringComparison.Ordinal), "BindContext 65536");
            Verify.That(generated.Contains("FieldKind::Value,147520u", StringComparison.Ordinal), "BindInput|BindOptional|SaveGame 147520");
            ProcessResult compiled = await probe.CompileGeneratedAsync();
            Verify.Equal(0, compiled.ExitCode, "generated code compiles: " + compiled.StdOut + compiled.StdErr);
        });

        // 용도 둘 이상, BindOptional 단독(또는 다른 용도와), EditorOnly 필드(struct 멤버·클래스 필드).
        AddRejectGroup(context, "Meta.BindingUsageCombinations", [
            BindUsageValue("ROCKS_PROPERTY(BindInput, BindOutput) rocks::int32 value = 0;"),
            BindUsageValue("ROCKS_PROPERTY(BindInput, BindContext) rocks::int32 value = 0;"),
            BindUsageValue("ROCKS_PROPERTY(BindOutput, BindContext) rocks::int32 value = 0;"),
            BindUsageValue("ROCKS_PROPERTY() rocks::int32 value = 0;", "ROCKS_PROPERTY(BindInput, BindOutput, BindContext) rocks::int32 value = 0;"),
            BindUsageValue("ROCKS_PROPERTY(BindOptional) rocks::int32 value = 0;"),
            BindUsageValue("ROCKS_PROPERTY(BindOutput, BindOptional) rocks::int32 value = 0;"),
            BindUsageValue(EditorDataOpen + "ROCKS_PROPERTY(EditorOnly, BindInput) rocks::int32 value = 0;\n#endif"),
            BindUsageValue("ROCKS_PROPERTY() rocks::int32 value = 0;", EditorDataOpen + "ROCKS_PROPERTY(EditorOnly, BindContext) rocks::int32 value = 0;\n#endif")],
            "RMC2214", "Bind");

        // 이벤트 필드는 값이 아니어서 binding 대상이 아니다.
        AddRejectGroup(context, "Meta.BindingOnEvent", [
            BindUsagePreamble + "ROCKS_CLASS()\nclass Holder : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "explicit Holder(rocks::Allocator& allocator) noexcept : changed(allocator) {}\nROCKS_PROPERTY(BindOutput) rocks::Event<> changed;\n};\n}\n"],
            "RMC2805", "binding specifiers");
    }
}

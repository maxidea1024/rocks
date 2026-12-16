using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// meta 시험 중 리플렉션 B9n PropertyBag PROPERTY 시험이다(Docs/Design/ReflectionExtensions.ko.md 28절).
internal static partial class MetaTests
{
    private const string PropertyBagPreamble = "#include <Core/Containers/Array.h>\n#include <Core/Containers/OrderedMap.h>\n" +
        "#include <Core/Containers/OrderedSet.h>\n#include <Core/Optional.h>\n#include <Object/PropertyBag.h>\n" + Preamble;

    // rocks::PropertyBag 클래스 필드·Array 원소·정적 배열 원소·Map 값·struct 멤버가 descriptor(value {PropertyBag}, 대상 type 없음)와
    // 생성 코드(스키마 {PropertyBag, 0}, read·write 없는 aggregate 함수표와 경로 thunk, struct 형질 ContainsInstancedStruct)에 닿고
    // 생성 헤더가 컴파일된다.
    private static void RegisterPropertyBags(MetaContext context)
    {
        var (suite, options, actualEnvironment, generator, compiler) = context;
        suite.Add("Meta.PropertyBagFieldsReachDescriptorAndGeneratedCode", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            string source = PropertyBagPreamble +
                "ROCKS_STRUCT()\nstruct Host {\nROCKS_PROPERTY() rocks::PropertyBag row;\nROCKS_PROPERTY() rocks::int32 count = 0;\n};\n" +
                "ROCKS_STRUCT()\nstruct Plain {\nROCKS_PROPERTY() rocks::int32 count = 0;\n};\n" +
                "ROCKS_CLASS()\nstruct Value : public rocks::Object {\n" +
                "explicit Value(rocks::Allocator& allocator) noexcept : rows(allocator), table(allocator) {}\n" +
                "ROCKS_PROPERTY() rocks::PropertyBag row;\nROCKS_PROPERTY() rocks::Array<rocks::PropertyBag> rows;\n" +
                "ROCKS_PROPERTY() rocks::PropertyBag fixed[2];\n" +
                "ROCKS_PROPERTY() rocks::OrderedMap<rocks::uint32, rocks::PropertyBag> table;\nROCKS_PROPERTY() Host host;\n};\n}\n";
            await probe.GenerateAsync(source);
            using System.Text.Json.JsonDocument descriptor = System.Text.Json.JsonDocument.Parse(File.ReadAllBytes(probe.Descriptor));
            System.Text.Json.JsonElement Field(string type, string name) => descriptor.RootElement.GetProperty("types").EnumerateArray()
                .Single(item => item.GetProperty("name").GetString() == type).GetProperty("fields").EnumerateArray()
                .Single(field => field.GetProperty("name").GetString() == name);
            System.Text.Json.JsonElement row = Field("probe::Value", "row");
            Verify.Equal("PropertyBag", row.GetProperty("value").GetProperty("kind").GetString(), "bag field kind");
            Verify.That(!row.GetProperty("value").TryGetProperty("type", out _), "PropertyBag has no target type slot");
            Verify.Equal("Value", row.GetProperty("fieldKind").GetString(), "a property bag is a value field");
            Verify.Equal("PropertyBag", Field("probe::Value", "rows").GetProperty("element").GetProperty("kind").GetString(), "array element");
            Verify.Equal("PropertyBag", Field("probe::Value", "fixed").GetProperty("element").GetProperty("kind").GetString(), "static array element");
            Verify.Equal("PropertyBag", Field("probe::Value", "table").GetProperty("element").GetProperty("kind").GetString(), "map value");
            Verify.Equal("PropertyBag", Field("probe::Host", "row").GetProperty("value").GetProperty("kind").GetString(), "struct member");
            string generated = Compact(probe.GeneratedText());
            Verify.Contains("{ValueKind::PropertyBag,Guid{}}", generated, "generated bag schema");
            Verify.Contains("PathClassField<::probe::Value,::rocks::ValueKind::PropertyBag>(cursor,&::probe::Value::row)", generated,
                "a PropertyBag field has a path thunk");
            Verify.Contains("PathStructMember<::probe::Host,&::probe::Host::row,ValueKind::PropertyBag>", generated, "struct member path thunk");
            Verify.That(!generated.Contains("ReadGeneratedField<::probe::Value>(registry,access,object,&::probe::Value::row", StringComparison.Ordinal),
                "a PropertyBag field is not read through FieldValue");
            int host = generated.IndexOf("structGeneratedType<::probe::Host>", StringComparison.Ordinal);
            int plain = generated.IndexOf("structGeneratedType<::probe::Plain>", StringComparison.Ordinal);
            Verify.That(host >= 0 && plain >= 0, "generated struct specializations");
            Verify.Contains("staticconstexprboolContainsInstancedStruct=true;", generated[host..], "Host holds a PropertyBag");
            Verify.Contains("staticconstexprboolContainsInstancedStruct=false;", generated[plain..], "Plain holds no PropertyBag");
            ProcessResult compiled = await probe.CompileGeneratedAsync();
            Verify.Equal(0, compiled.ExitCode, "generated bag header compiles: " + compiled.StdOut + compiled.StdErr);
        });
        // Required는 PropertyBag 자리(필드·원소)에 쓸 수 없다(성질 표 AcceptsRequired — RMC2202).
        AddRejectGroup(context, "Meta.PropertyBagRejectsRequired", [
            Declaration("ROCKS_PROPERTY(Required) rocks::PropertyBag row;").Replace(Preamble, PropertyBagPreamble, StringComparison.Ordinal),
            Declaration("ROCKS_PROPERTY(Required) rocks::Array<rocks::PropertyBag> rows;",
                extra: "explicit Value(rocks::Allocator& allocator) noexcept : rows(allocator) {}").Replace(Preamble, PropertyBagPreamble, StringComparison.Ordinal)],
            "RMC2202", "Required");
        // Optional 내부(RMC2306)·Set 원소·Map 키(RMC2305)는 PropertyBag 자리가 아니다.
        AddRejectGroup(context, "Meta.PropertyBagOptionalInnerIsRejected", [
            Declaration("ROCKS_PROPERTY() rocks::Optional<rocks::PropertyBag> row;").Replace(Preamble, PropertyBagPreamble, StringComparison.Ordinal)],
            "RMC2306", "PropertyBag cannot be an Optional inner type");
        AddRejectGroup(context, "Meta.PropertyBagKeyPositionsAreRejected", [
            Declaration("ROCKS_PROPERTY() rocks::OrderedSet<rocks::PropertyBag> rows;",
                extra: "explicit Value(rocks::Allocator& allocator) noexcept : rows(allocator) {}").Replace(Preamble, PropertyBagPreamble, StringComparison.Ordinal),
            Declaration("ROCKS_PROPERTY() rocks::OrderedMap<rocks::PropertyBag, rocks::int32> rows;",
                extra: "explicit Value(rocks::Allocator& allocator) noexcept : rows(allocator) {}").Replace(Preamble, PropertyBagPreamble, StringComparison.Ordinal)],
            "RMC2305", "PropertyBag cannot be a");
    }
}

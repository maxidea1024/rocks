using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// meta 시험 중 Sparks binding schema의 계산 속성(Docs/Design/SparksBinding.ko.md EI1d B30–B38) 시험이다: ScriptGetter·ScriptSetter 접근자
// 쌍의 `fields` 항목(리플렉션 필드 뒤 getter 선언 순서, key 순서, readWrite·읽기 전용, Notify getter의 changed, 접근자는 functions에 없음),
// descriptor schema 11의 flag·scriptName, ScriptNonNull getter의 `?` 없는 타입(개정 14), 거부 사례마다 RMC2603–RMC2609.
internal static partial class MetaTests
{
    private const string LevelGetter = "ROCKS_FUNCTION(Pure, ScriptGetter = \"Level\") rocks::int32 GetLevel() const noexcept;\n";

    private const string LevelSetter = "ROCKS_FUNCTION(ScriptSetter = \"Level\") rocks::Result<void> SetLevel(rocks::int32 value) noexcept;\n";

    // 노출 기반 Thing(members)과 그 파생 Child(childMembers)를 둔 원본이다.
    private static string ComputedChild(string members, string childMembers) =>
        BindingPreamble + "ROCKS_CLASS(ScriptExtensible)\nstruct Thing : public rocks::Object {\n" + members + "\n};\n" +
        "ROCKS_CLASS()\nstruct Child : public Thing {\n" + childMembers + "\n};\n}\n";

    private static void RegisterSparksComputed(MetaContext context)
    {
        var (suite, options, actualEnvironment, generator, compiler) = context;
        suite.Add("Meta.SparksBindingComputed", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(SparksFunctionThing(
                LevelGetter +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::int32 score = 0;\n" +
                "ROCKS_PROPERTY() rocks::int32 level = 0;\nROCKS_PROPERTY() rocks::int32 secret = 0;\n" +
                "ROCKS_FUNCTION(Pure, Notify, ScriptGetter = \"Title\") rocks::String GetTitle() const noexcept;\n" +
                "ROCKS_FUNCTION(ScriptSetter = \"Title\") void SetTitle(const rocks::String& value) noexcept;\n" +
                LevelSetter +
                "ROCKS_FUNCTION(Pure, ScriptGetter = \"Owner\") rocks::WeakObjectRef<Thing> GetOwner() const noexcept;\n" +
                "ROCKS_FUNCTION(Pure, ScriptGetter = \"Root\", ScriptNonNull) rocks::WeakObjectRef<Thing> GetRoot() const noexcept;\n" +
                "ROCKS_FUNCTION(ScriptCallable) void Jump() noexcept;"));
            using (JsonDocument schema = JsonDocument.Parse(File.ReadAllBytes(probe.BindingSchema)))
            {
                JsonElement thing = BindingType(schema, "Thing");
                JsonElement[] fields = [.. thing.GetProperty("fields").EnumerateArray()];
                using JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(probe.Descriptor));
                JsonElement[] functions = [.. DescriptorType(descriptor, "probe::Thing").GetProperty("functions").EnumerateArray()];
                string Id(string name) => functions.Single(function => function.GetProperty("name").GetString() == name).GetProperty("id").GetString()!;
                string Shape(JsonElement field) => Compact(string.Join(",", field.EnumerateObject().Select(property => property.Name + "=" + property.Value.GetRawText())));
                string[] shapes = [.. fields.Select(Shape)];
                string score = fields[0].GetProperty("id").GetString()!;
                string[] expected =
                [
                    $"name=\"Score\",id=\"{score}\",type=\"int32\"",
                    $"name=\"Level\",type=\"int32\",access=\"readWrite\",computed=true,getter=\"{Id("GetLevel")}\",setter=\"{Id("SetLevel")}\"",
                    $"name=\"Title\",type=\"string\",access=\"readWrite\",computed=true,getter=\"{Id("GetTitle")}\",setter=\"{Id("SetTitle")}\",changed=true",
                    $"name=\"Owner\",type=\"Thing?\",computed=true,getter=\"{Id("GetOwner")}\"",
                    $"name=\"Root\",type=\"Thing\",computed=true,getter=\"{Id("GetRoot")}\""
                ];
                Verify.That(shapes.SequenceEqual(expected.Select(Compact)), "fields:\n" + string.Join("\n", shapes));
                string[] exposed = [.. thing.GetProperty("functions").EnumerateArray().Select(function => function.GetProperty("name").GetString() ?? "")];
                // 계산 속성 Level의 뒤에 있는 필드 level은 보이는 이름과 겹치므로 숨은 이름이 아니다(13절 B40).
                Verify.That(BindingHiddenNames(thing).SequenceEqual(["secret"]), "hidden names: " + string.Join(",", BindingHiddenNames(thing)));
                Verify.That(exposed.SequenceEqual(["Jump"]), "accessors are not functions: " + string.Join(",", exposed));

                JsonElement Function(string name) => functions.Single(function => function.GetProperty("name").GetString() == name);
                Verify.Equal("Level", Function("SetLevel").GetProperty("scriptName").GetString(), "setter scriptName is the property");
                Verify.That(Strings(Function("GetTitle").GetProperty("flags")).SequenceEqual(["Const", "Pure", "Notify", "ScriptGetter"]), "getter flags");
                Verify.That(Strings(Function("SetLevel").GetProperty("flags")).SequenceEqual(["ReturnsResult", "ScriptSetter"]), "setter flags");
            }

            // setter만 공개 전 객체에 바로 부르는 thunk가 있다(선언 subobject의 생성 인자).
            string generated = Compact(probe.GeneratedText());
            Verify.That(generated.Contains("RocksInvokeUnpublished_SetLevel(::rocks::Object&self,void*frame)noexcept;", StringComparison.Ordinal),
                "unpublished setter thunk");
            Verify.That(!generated.Contains("RocksInvokeUnpublished_GetLevel", StringComparison.Ordinal), "getters have no unpublished thunk");
            Verify.That(!generated.Contains("RocksInvokeUnpublished_Jump", StringComparison.Ordinal), "other functions have no unpublished thunk");

            ProcessResult compiled = await probe.CompileGeneratedAsync();
            Verify.Equal(0, compiled.ExitCode, "generated code compiles: " + compiled.StdOut + compiled.StdErr);
        });

        // 지정자 조합(RMC2603): 함수 노출과 함께, 부속 지정자, getter와 setter 함께, 객체 참조가 아닌 ScriptNonNull getter, ScriptNonNull setter.
        AddRejectGroup(context, "Meta.SparksComputedSpecifiers", [
            SparksFunctionThing("ROCKS_FUNCTION(Pure, ScriptCallable, ScriptGetter = \"Level\") rocks::int32 GetLevel() const noexcept;"),
            SparksFunctionThing("ROCKS_FUNCTION(Pure, ScriptName = \"Lv\", ScriptGetter = \"Level\") rocks::int32 GetLevel() const noexcept;"),
            SparksFunctionThing("ROCKS_FUNCTION(ScriptGetter = \"Level\", ScriptSetter = \"Level\") void SetLevel(rocks::int32 value) noexcept;"),
            SparksFunctionThing("ROCKS_FUNCTION(Pure, ScriptGetter = \"Level\", ScriptNonNull) rocks::int32 GetLevel() const noexcept;"),
            SparksFunctionThing(LevelGetter + "ROCKS_FUNCTION(ScriptSetter = \"Level\", ScriptNonNull) rocks::Result<void> SetLevel(rocks::int32 value) noexcept;")],
            "RMC2603", "");
        // 속성 이름 형식(RMC2604).
        AddRejectGroup(context, "Meta.SparksComputedNames", [
            SparksFunctionThing("ROCKS_FUNCTION(Pure, ScriptGetter = \"level\") rocks::int32 GetLevel() const noexcept;"),
            SparksFunctionThing("ROCKS_FUNCTION(Pure, ScriptGetter = \"TryLevel\") rocks::int32 GetLevel() const noexcept;"),
            SparksFunctionThing("ROCKS_FUNCTION(Pure, ScriptGetter = \"Lev_el\") rocks::int32 GetLevel() const noexcept;"),
            SparksFunctionThing("ROCKS_FUNCTION(Pure, ScriptGetter = \"\") rocks::int32 GetLevel() const noexcept;")],
            "RMC2604", "");
        // 한 이름 공간(RMC2605): 필드·함수와 겹침, 쓰기 가능한 속성의 SetX 함수, 기반의 같은 이름 필드, 파생 override의 재지정.
        AddRejectGroup(context, "Meta.SparksComputedNameCollisions", [
            SparksFunctionThing("ROCKS_PROPERTY(ScriptReadOnly) rocks::int32 level = 0;\n" + LevelGetter),
            SparksFunctionThing("ROCKS_FUNCTION(ScriptCallable, ScriptName = \"Level\") void Jump() noexcept;\n" + LevelGetter),
            SparksFunctionThing(LevelGetter + LevelSetter + "ROCKS_FUNCTION(ScriptCallable, ScriptName = \"SetLevel\") void Jump() noexcept;"),
            ComputedChild("ROCKS_PROPERTY(ScriptReadOnly) rocks::int32 level = 0;", LevelGetter),
            ComputedChild(LevelGetter, "ROCKS_FUNCTION(Pure, ScriptGetter = \"Level\") rocks::int32 Peek() const noexcept;")],
            "RMC2605", "Level");
        // 언어 이름(RMC2606): 예약 이름, hook 이름.
        AddRejectGroup(context, "Meta.SparksComputedReservedNames", [
            SparksFunctionThing("ROCKS_FUNCTION(Pure, ScriptGetter = \"World\") rocks::int32 GetLevel() const noexcept;"),
            SparksFunctionThing("ROCKS_FUNCTION(Pure, ScriptGetter = \"Update\") rocks::int32 GetLevel() const noexcept;")],
            "RMC2606", "");
        AddRejectGroup(context, "Meta.SparksComputedEditorOnly", [
            SparksFunctionThing("#if ROCKS_WITH_EDITOR\nROCKS_FUNCTION(Pure, EditorOnly, ScriptGetter = \"Level\") rocks::int32 GetLevel() const noexcept;\n#endif")],
            "RMC2607", "EditorOnly");
        AddRejectGroup(context, "Meta.SparksComputedOnHiddenType", [
            BindingPreamble + "ROCKS_CLASS()\nstruct Plain : public rocks::Object {\nROCKS_FUNCTION(Pure, ScriptGetter = \"Level\") rocks::int32 GetLevel() const noexcept;\n};\n}\n"],
            "RMC2608", "not a Sparks type");
        // 접근자 모양과 짝(RMC2609).
        AddRejectGroup(context, "Meta.SparksComputedShapes", [
            SparksFunctionThing("ROCKS_FUNCTION(ScriptGetter = \"Level\") rocks::int32 GetLevel() const noexcept;"),
            SparksFunctionThing("ROCKS_FUNCTION(Pure, ScriptGetter = \"Level\") rocks::int32 GetLevel(rocks::int32 at) const noexcept;"),
            SparksFunctionThing("ROCKS_FUNCTION(Pure, ScriptGetter = \"Level\") static rocks::int32 GetLevel() noexcept;"),
            SparksFunctionThing("ROCKS_FUNCTION(Pure, ScriptGetter = \"Level\") rocks::Result<rocks::int32> TryLevel() const noexcept;"),
            SparksFunctionThing(LevelGetter + "ROCKS_FUNCTION(ScriptSetter = \"Level\") void SetLevel(rocks::int32 value) const noexcept;"),
            SparksFunctionThing(LevelGetter + "ROCKS_FUNCTION(Pure, ScriptSetter = \"Level\") rocks::int32 SetLevel(rocks::int32 value) noexcept;"),
            SparksFunctionThing(LevelGetter + "ROCKS_FUNCTION(ScriptSetter = \"Level\") void SetLevel(rocks::int32 value, rocks::int32 more) noexcept;"),
            SparksFunctionThing(LevelGetter + "ROCKS_FUNCTION(ScriptSetter = \"Level\") rocks::int32 SetLevel(rocks::int32 value) noexcept;"),
            SparksFunctionThing(LevelGetter + "ROCKS_FUNCTION(ScriptSetter = \"Level\") void SetLevel(rocks::int64 value) noexcept;"),
            SparksFunctionThing(LevelSetter),
            SparksFunctionThing(LevelGetter + "ROCKS_FUNCTION(Pure, ScriptGetter = \"Level\") rocks::int32 Peek() const noexcept;"),
            SparksFunctionThing(LevelGetter + LevelSetter + "ROCKS_FUNCTION(ScriptSetter = \"Level\") void Poke(rocks::int32 value) noexcept;"),
            ComputedChild(LevelGetter, LevelSetter),
            SparksFunctionThing("ROCKS_FUNCTION(Pure, ScriptGetter = \"Level\", ScriptNonNull) rocks::WeakObjectRef<Thing> GetLevel() const noexcept;\n" +
                "ROCKS_FUNCTION(ScriptSetter = \"Level\") void SetLevel(rocks::WeakObjectRef<Thing> value) noexcept;")],
            "RMC2609", "Level");
    }
}

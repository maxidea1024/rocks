using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// meta 시험 중 Sparks binding schema 생성(Docs/Design/SparksBinding.ko.md EI1a) 시험이다: 노출 지정자의 상속·끊기, schema 종류·base·
// 필드 타입 표기(B4 표), 이름(B5), descriptor schema 4의 노출 flag(B2), 오류 코드 RMC2601–RMC2608(B10).
internal static partial class MetaTests
{
    // Sparks binding 원본의 머리다. rocks::Asset은 AssetRuntime 타입이지만 probe는 Core만 include하므로 같은 이름의 최소 선언을 둔다
    // (asset 종류 판정은 기반 사슬의 rocks::Asset 이름으로 한다 — B3).
    private const string BindingPreamble = "#include <Meta/Annotations.h>\n#include <Object/ObjectRefs.h>\n#include <Object/Object.h>\n" +
        "#include <Object/ObjectRefArray.h>\n#include <Object/SoftObjectRef.h>\n#include <Object/ClassRef.h>\n#include <Core/Text/String.h>\n" +
        "#include <Core/Text/Name.h>\n#include <Core/Containers/Array.h>\n#include <Core/Containers/OrderedMap.h>\n#include <Core/Containers/OrderedSet.h>\n" +
        "#include <Core/Optional.h>\n#include <Core/Guid.h>\n" +
        "namespace rocks {\nROCKS_CLASS()\nclass Asset : public Object {};\n}\nnamespace probe {\n";

    // 태그 저장 값 struct의 최소 선언이다(Tags 모듈 Tag.h와 같은 이름·모양 — probe는 Core만 include한다).
    private const string TagPreamble = "}\nnamespace rocks::tags {\nROCKS_STRUCT(Atomic)\nstruct Tag {\nROCKS_PROPERTY() rocks::Guid id {};\n};\n" +
        "ROCKS_STRUCT()\nstruct TagSet {\nexplicit TagSet(rocks::Allocator& a) noexcept : tags(a) {}\nROCKS_PROPERTY() rocks::Array<Tag> tags;\n};\n}\n" +
        "namespace probe {\n";

    // 노출 클래스 Thing(확장 가능) 하나와 members를 둔 원본이다.
    private static string BindingThing(string members, string extra = "") =>
        BindingPreamble + "ROCKS_CLASS()\nstruct Plain : public rocks::Object {};\nROCKS_ENUM()\nenum class Secret : rocks::uint8 { A };\n" + extra +
        "ROCKS_CLASS(ScriptExtensible)\nstruct Thing : public rocks::Object {\n" + members + "\n};\n}\n";

    private static JsonElement BindingType(JsonDocument schema, string name) =>
        schema.RootElement.GetProperty("types").EnumerateArray().Single(type => type.GetProperty("name").GetString() == name);

    // 필드 이름 → (type, access 또는 "")이다(선언 순서).
    private static (string Name, string Type, string Access)[] BindingFields(JsonElement type) =>
        type.TryGetProperty("fields", out JsonElement fields)
            ? fields.EnumerateArray().Select(field => (field.GetProperty("name").GetString() ?? "", field.GetProperty("type").GetString() ?? "",
                field.TryGetProperty("access", out JsonElement access) ? access.GetString() ?? "" : "")).ToArray()
            : [];

    private static string[] DescriptorFlags(JsonDocument descriptor, string name) =>
        descriptor.RootElement.GetProperty("types").EnumerateArray().Single(type => type.GetProperty("name").GetString() == name)
            .GetProperty("flags").EnumerateArray().Select(flag => flag.GetString() ?? "").ToArray();

    // 타입의 `hiddenNames`다(없으면 빈 배열).
    private static string[] BindingHiddenNames(JsonElement type) =>
        type.TryGetProperty("hiddenNames", out JsonElement names) ? [.. names.EnumerateArray().Select(name => name.GetString() ?? "")] : [];

    private static void RegisterSparksBinding(MetaContext context)
    {
        var (suite, options, actualEnvironment, generator, compiler) = context;
        // 노출 지정자가 schema에 닿는다: 클래스·struct는 상속되고 NotScriptType·NotScriptExtensible이 끊으며, enum은 자기 것만, EditorOnly
        // 파생은 빠진다. 타입은 이름 byte 순, 필드는 자기 필드만 선언 순서, 표기는 B4 표대로다.
        suite.Add("Meta.SparksBindingSchemaFromSpecifiers", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(BindingPreamble +
                "ROCKS_ENUM(ScriptType)\nenum class Mood : rocks::uint8 { Calm, Angry, Count ROCKS_ENUMERATOR(Hidden) };\n" +
                "ROCKS_ENUM()\nenum class Secret : rocks::uint8 { A };\n" +
                "ROCKS_STRUCT(ScriptType)\nstruct Base {\nROCKS_PROPERTY(ScriptReadOnly) rocks::int32 count = 0;\nROCKS_PROPERTY() rocks::int32 hidden = 0;\n};\n" +
                "ROCKS_STRUCT()\nstruct Leaf : public Base {\nROCKS_PROPERTY(ScriptWritable) float weight = 0;\n};\n" +
                "ROCKS_STRUCT(ScriptType)\nstruct Order {\nROCKS_PROPERTY(ScriptWritable) rocks::int32 amount = 1;\nROCKS_PROPERTY() rocks::int32 hidden = 0;\n};\n" +
                "ROCKS_STRUCT()\nstruct Rush : public Order {\nROCKS_PROPERTY(ScriptWritable) float hurry = 0;\n};\n" +
                "ROCKS_STRUCT(ScriptType)\nstruct Ticket {\nROCKS_PROPERTY() rocks::int32 number = 0;\n};\n" +
                "ROCKS_STRUCT(NotScriptType)\nstruct Cut : public Base {\nROCKS_PROPERTY() rocks::int32 extra = 0;\n};\n" +
                "ROCKS_CLASS(ScriptType)\nstruct Sound : public rocks::Asset {\n" +
                "explicit Sound(rocks::Allocator& a) noexcept : variant(a) {}\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::SoftObjectRef<Sound> variant;\n};\n" +
                "ROCKS_CLASS(ScriptExtensible, ScriptWorldAccess)\nstruct Thing : public rocks::Object {\n" +
                "explicit Thing(rocks::Allocator& a) noexcept : label_(a), sound(a), others(a), names(a), scores(a), tags(a), byMood(a), sounds(a), leaves(a) {}\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) bool alive_ = true;\n" +
                "ROCKS_PROPERTY(ScriptWritable) rocks::int64 score = 0;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly, ScriptName = \"Title\") rocks::String label_;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) Mood mood = Mood::Calm;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::ObjectRef<Thing> next;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::ObjectRef<rocks::Object> anything;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::WeakObjectRef<Thing> owner;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::SoftObjectRef<Sound> sound;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::ObjectRefArray<Thing> others;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::Array<rocks::String> names;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::OrderedMap<rocks::String, rocks::int32> scores;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::OrderedSet<rocks::int32> tags;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::Optional<rocks::int32> limit;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) Leaf leaf;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) double ratio = 0;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::int8 tiny = 0;\nROCKS_PROPERTY(ScriptReadOnly) rocks::int16 small = 0;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::uint16 wide = 0;\nROCKS_PROPERTY(ScriptReadOnly) rocks::uint32 big = 0;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::uint64 huge = 0;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::OrderedMap<Mood, rocks::String> byMood;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::Array<rocks::SoftObjectRef<Sound>> sounds;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::Optional<Mood> maybeMood;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::OrderedMap<rocks::String, Leaf> leaves;\n" +
                "ROCKS_PROPERTY() rocks::int32 secret = 0;\n};\n" +
                "ROCKS_CLASS()\nstruct Child : public Thing {\nusing Thing::Thing;\nROCKS_PROPERTY(ScriptReadOnly) rocks::uint8 level = 0;\n};\n" +
                "ROCKS_CLASS(NotScriptExtensible)\nstruct Sealed : public Thing {\nusing Thing::Thing;\n};\n" +
                "ROCKS_CLASS(NotScriptType)\nstruct Internal : public Thing {\nusing Thing::Thing;\n};\n" +
                "ROCKS_CLASS(ScriptType)\nstruct Again : public Internal {\nusing Internal::Internal;\n};\n" +
                "ROCKS_CLASS()\nstruct Plain : public rocks::Object {};\n" +
                "ROCKS_CLASS(EditorOnly)\nstruct Tool : public Thing {\nusing Thing::Thing;\n};\n" +
                "ROCKS_CLASS(EditorOnly, ScriptExtensible)\nstruct Brush : public Thing {\nusing Thing::Thing;\n" +
                "ROCKS_PROPERTY(ScriptWritable) rocks::int32 size = 0;\n};\n" +
                "ROCKS_CLASS(EditorOnly)\nstruct Stamp : public Brush {\nusing Brush::Brush;\n};\n}\n");
            string text = File.ReadAllText(probe.BindingSchema);
            Verify.That(text.EndsWith("}\n", StringComparison.Ordinal) && !text.Contains('\r') && !text.Contains("\\u003C", StringComparison.Ordinal),
                "LF, one final newline, unescaped type notation");
            Verify.Contains("\n  \"types\": [\n    {\n      \"name\": \"Again\",", text, "two-space indentation and the first type");
            using JsonDocument schema = JsonDocument.Parse(text);
            Verify.Equal(1, schema.RootElement.GetProperty("format").GetInt32(), "format");
            Verify.Equal("Rocks", schema.RootElement.GetProperty("package").GetString(), "package");
            Verify.Equal("Probe", schema.RootElement.GetProperty("module").GetString(), "module");
            string[] names = schema.RootElement.GetProperty("types").EnumerateArray().Select(type => type.GetProperty("name").GetString() ?? "").ToArray();
            Verify.That(names.SequenceEqual(["Again", "Base", "Brush", "Child", "Leaf", "Mood", "Order", "Rush", "Sealed", "Sound", "Thing", "Ticket"]),
                "exposed types by name (Asset, Cut, Internal, Plain, Secret and the EditorOnly Tool and Stamp are hidden): " + string.Join(",", names));

            JsonElement brush = BindingType(schema, "Brush");
            Verify.Equal("Thing", brush.GetProperty("base").GetString(), "EditorOnly base");
            Verify.That(brush.GetProperty("scriptExtensible").GetBoolean(), "an EditorOnly class can be extended");
            Verify.That(BindingFields(brush).SequenceEqual([("Size", "int32", "readWrite")]), "fields of an EditorOnly class");

            JsonElement thing = BindingType(schema, "Thing");
            Verify.Equal("object", thing.GetProperty("kind").GetString(), "object kind");
            Verify.That(!thing.TryGetProperty("base", out _), "rocks::Object is not a Sparks base");
            Verify.That(thing.GetProperty("scriptExtensible").GetBoolean(), "extensible");
            Verify.That(thing.GetProperty("worldAccess").GetBoolean(), "world access");
            Verify.That(BindingFields(thing).SequenceEqual([("Alive", "bool", ""), ("Score", "int64", "readWrite"), ("Title", "string", ""),
                ("Mood", "Mood", ""), ("Next", "Thing?", ""), ("Anything", "Object?", ""), ("Owner", "Thing?", ""), ("Sound", "Soft<Sound>?", ""), ("Others", "Array<Thing>", ""),
                ("Names", "Array<string>", ""), ("Scores", "Map<string, int32>", ""), ("Tags", "Set<int32>", ""), ("Limit", "int32?", ""),
                ("Leaf", "Leaf", ""), ("Ratio", "float64", ""), ("Tiny", "int8", ""), ("Small", "int16", ""), ("Wide", "uint16", ""),
                ("Big", "uint32", ""), ("Huge", "uint64", ""), ("ByMood", "Map<Mood, string>", ""), ("Sounds", "Array<Soft<Sound>>", ""),
                ("MaybeMood", "Mood?", ""), ("Leaves", "Map<string, Leaf>", "")]), "Thing fields: " + string.Join(",", BindingFields(thing)));
            using (JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(probe.Descriptor)))
            {
                JsonElement field = descriptor.RootElement.GetProperty("types").EnumerateArray().Single(type => type.GetProperty("name").GetString() == "probe::Thing")
                    .GetProperty("fields").EnumerateArray().Single(item => item.GetProperty("name").GetString() == "label_");
                Verify.That(field.GetProperty("flags").EnumerateArray().Select(flag => flag.GetString()).SequenceEqual(["ScriptReadOnly"]), "field script flag");
                Verify.Equal("Title", field.GetProperty("scriptName").GetString(), "descriptor scriptName");
                Verify.That(DescriptorFlags(descriptor, "probe::Thing").SequenceEqual(["ScriptType", "ScriptExtensible"]), "Thing flags");
                Verify.That(DescriptorFlags(descriptor, "probe::Child").SequenceEqual(["ScriptType", "ScriptExtensible"]), "inherited flags");
                Verify.That(DescriptorFlags(descriptor, "probe::Sealed").SequenceEqual(["ScriptType"]), "NotScriptExtensible stops extension");
                Verify.That(DescriptorFlags(descriptor, "probe::Internal").SequenceEqual(["ScriptExtensible"]),
                    "NotScriptType stops exposure; extension keeps flowing (UE Blueprintable)");
                Verify.That(DescriptorFlags(descriptor, "probe::Tool").SequenceEqual(["EditorOnly"]), "EditorOnly types are not exposed by inheritance");
                Verify.That(DescriptorFlags(descriptor, "probe::Brush").SequenceEqual(["EditorOnly", "ScriptType", "ScriptExtensible"]),
                    "an EditorOnly class that declares ScriptExtensible is exposed");
                Verify.That(DescriptorFlags(descriptor, "probe::Stamp").SequenceEqual(["EditorOnly"]), "exposure of an EditorOnly class is not inherited");
                Verify.That(DescriptorFlags(descriptor, "probe::Leaf").SequenceEqual(["ScriptType"]), "struct exposure is inherited");
                Verify.That(DescriptorFlags(descriptor, "probe::Cut").Length == 0, "NotScriptType on a struct");
                Verify.That(DescriptorFlags(descriptor, "probe::Mood").SequenceEqual(["ScriptType"]), "enum flag");
                Verify.That(DescriptorFlags(descriptor, "probe::Secret").Length == 0, "hidden enum");
            }

            // 숨은 이름(13절 B40): 노출하지 않은 `secret`과 ScriptName이 다른 이름을 준 필드의 도구 이름이다. 끝이 `_`인 이름(alive_·label_)은
            // Sparks 이름과 겹칠 수 없어 없다. 기반 Internal이 노출되지 않은 Again은 사슬이 끊겨 기반의 이름을 모두 싣는다.
            Verify.That(BindingHiddenNames(thing).SequenceEqual(["secret"]), "Thing hidden names: " + string.Join(",", BindingHiddenNames(thing)));
            string[] cut = BindingHiddenNames(BindingType(schema, "Again"));
            Verify.That(cut.Contains("secret") && cut.Contains("score") && cut.Contains("mood") && !cut.Any(name => name.Contains('_')),
                "a cut chain carries every base name: " + string.Join(",", cut));
            Verify.That(cut.SequenceEqual(cut.Order(StringComparer.Ordinal)), "sorted by byte");
            Verify.That(!BindingType(schema, "Base").TryGetProperty("hiddenNames", out _), "structs have no hidden names");
            Verify.That(!BindingType(schema, "Child").TryGetProperty("hiddenNames", out _), "no key when nothing is hidden");

            JsonElement child = BindingType(schema, "Child");
            Verify.Equal("Thing", child.GetProperty("base").GetString(), "exposed base");
            Verify.That(child.GetProperty("scriptExtensible").GetBoolean(), "inherited extensible");
            Verify.That(!child.TryGetProperty("worldAccess", out _), "world access is written on the declaring class only");
            Verify.That(BindingFields(child).SequenceEqual([("Level", "uint8", "")]), "own fields only");
            JsonElement sealedType = BindingType(schema, "Sealed");
            Verify.That(!sealedType.TryGetProperty("scriptExtensible", out _) && sealedType.GetProperty("base").GetString() == "Thing", "sealed");
            JsonElement again = BindingType(schema, "Again");
            Verify.That(!again.TryGetProperty("base", out _), "the exposure chain is cut below NotScriptType");
            Verify.That(again.GetProperty("scriptExtensible").GetBoolean(), "extension is inherited through a NotScriptType class (UE Blueprintable)");
            JsonElement sound = BindingType(schema, "Sound");
            Verify.Equal("asset", sound.GetProperty("kind").GetString(), "asset kind from the rocks::Asset chain");
            Verify.That(!sound.TryGetProperty("base", out _), "rocks::Asset is not a Sparks base");
            JsonElement baseStruct = BindingType(schema, "Base");
            Verify.Equal("struct", baseStruct.GetProperty("kind").GetString(), "struct kind");
            Verify.That(!baseStruct.GetProperty("constructible").GetBoolean(), "a struct with a read only field is not constructible");
            Verify.That(!BindingType(schema, "Leaf").GetProperty("constructible").GetBoolean(), "a read only field of the base counts");
            Verify.That(!BindingType(schema, "Ticket").GetProperty("constructible").GetBoolean(), "a struct without exposed fields is not constructible");
            Verify.That(BindingType(schema, "Order").GetProperty("constructible").GetBoolean(), "a struct with only writable fields is constructible");
            Verify.That(BindingType(schema, "Rush").GetProperty("constructible").GetBoolean(), "so is one that adds a writable field to it");
            Verify.That(BindingFields(baseStruct).SequenceEqual([("Count", "int32", "")]), "struct fields");
            JsonElement leaf = BindingType(schema, "Leaf");
            Verify.Equal("Base", leaf.GetProperty("base").GetString(), "struct base");
            Verify.That(BindingFields(leaf).SequenceEqual([("Weight", "float32", "readWrite")]), "struct own fields");
            JsonElement mood = BindingType(schema, "Mood");
            Verify.Equal("enum", mood.GetProperty("kind").GetString(), "enum kind");
            Verify.That(mood.GetProperty("cases").EnumerateArray().Select(item => item.GetString()).SequenceEqual(["Calm", "Angry"]), "hidden case removed");
            Verify.Equal(mood.GetProperty("id").GetString(), JsonDocument.Parse(File.ReadAllBytes(probe.Descriptor)).RootElement.GetProperty("types")
                .EnumerateArray().Single(type => type.GetProperty("name").GetString() == "probe::Mood").GetProperty("id").GetString(), "TypeId");
        });

        // --check는 binding schema도 대조한다(다르면 RMC4000이고 파일을 고치지 않는다).
        suite.Add("Meta.SparksBindingSchemaIsChecked", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            string source = BindingThing("ROCKS_PROPERTY(ScriptReadOnly) rocks::int32 count = 0;");
            await probe.GenerateAsync(source);
            await probe.GenerateAsync(source, extra: ["--check"]);
            File.WriteAllText(probe.BindingSchema, "stale\n");
            await probe.GenerateAsync(source, extra: ["--check"], expectedCode: "RMC4000", reason: "binding schema is stale");
            Verify.Equal("stale\n", File.ReadAllText(probe.BindingSchema), "stale check overwrote the binding schema");
        });

        // Notify인 스크립트 노출 필드만 `changed: true`다(SL 10.2 — Docs/Design/ChangeNotification.ko.md CN-D22, CN4): 읽기·쓰기 노출 둘 다(bitfield 포함 — 경로 쓰기 통지),
        // Notify 아닌 노출 필드는 생략(기본 false), 노출 안 된 Notify 필드는 schema에 없다. 파생은 자기 필드만 싣는다.
        suite.Add("Meta.SparksBindingChangedFields", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(BindingPreamble +
                "ROCKS_CLASS(ScriptExtensible)\nclass Thing : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "ROCKS_PROPERTY(ScriptReadOnly, Notify) rocks::int32 health = 0;\n" +
                "ROCKS_PROPERTY(ScriptWritable, Notify) float speed = 0;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::int32 plain = 0;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly, Notify) rocks::uint8 flag : 1 = 0;\n" +
                "ROCKS_PROPERTY(Notify) rocks::int32 hidden = 0;\n};\n" +
                "ROCKS_CLASS()\nclass Child : public Thing {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "ROCKS_PROPERTY(ScriptReadOnly, Notify) rocks::int32 level = 0;\n};\n}\n");
            using JsonDocument schema = JsonDocument.Parse(File.ReadAllText(probe.BindingSchema));
            static (string Name, bool Changed)[] Changed(JsonElement type) =>
                type.GetProperty("fields").EnumerateArray().Select(field => (field.GetProperty("name").GetString() ?? "",
                    field.TryGetProperty("changed", out JsonElement changed) && changed.GetBoolean())).ToArray();
            (string, bool)[] thing = Changed(BindingType(schema, "Thing"));
            Verify.That(thing.SequenceEqual([("Health", true), ("Speed", true), ("Plain", false), ("Flag", true)]), "Thing changed flags: " + string.Join(",", thing));
            (string, bool)[] child = Changed(BindingType(schema, "Child"));
            Verify.That(child.SequenceEqual([("Level", true)]), "Child changed flags: " + string.Join(",", child));
            Verify.That(!File.ReadAllText(probe.BindingSchema).Contains("\"changed\": false", StringComparison.Ordinal), "false is omitted");
        });

        // 노출 타입이 없는 모듈도 빈 types를 쓴다(빌드 출력 목록이 지정자에 따라 바뀌지 않게 — B2).
        suite.Add("Meta.SparksBindingSchemaForModuleWithoutExposedTypes", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(Preamble + "ROCKS_CLASS()\nstruct Value : public rocks::Object {\nROCKS_PROPERTY() rocks::int32 count = 0;\n};\n}\n");
            Verify.Equal("{\n  \"format\": 1,\n  \"package\": \"Rocks\",\n  \"module\": \"Probe\",\n  \"types\": []\n}\n", File.ReadAllText(probe.BindingSchema),
                "empty binding schema");
        });

        // 수학 미러(CoreTypeBindings)는 Sparks 내장·prelude 타입으로 보인다(B4). 미러 자신에 ScriptType은 RMC2607이다.
        suite.Add("Meta.SparksBindingMathMirrors", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler, BindsModule);
            await probe.GenerateAsync(BindsPreamble +
                "ROCKS_STRUCT(Binds = \"rocks::Vector3<double>\")\nstruct Vec3d {\nROCKS_PROPERTY() double x = 0;\nROCKS_PROPERTY() double y = 0;\nROCKS_PROPERTY() double z = 0;\n};\n" +
                "ROCKS_CLASS(ScriptType)\nstruct Value : public rocks::Object {\nROCKS_PROPERTY(ScriptReadOnly) rocks::Vector3<double> where;\n};\n}\n");
            using JsonDocument schema = JsonDocument.Parse(File.ReadAllBytes(probe.BindingSchema));
            Verify.That(BindingFields(BindingType(schema, "Value")).SequenceEqual([("Where", "vec3", "")]), "Vector3<double> is vec3");
            Verify.That(schema.RootElement.GetProperty("types").GetArrayLength() == 1, "the mirror itself is not a Sparks type");
            await probe.RejectAsync(BindsPreamble +
                "ROCKS_STRUCT(Binds = \"rocks::Vector3<double>\", ScriptType)\nstruct Vec3d {\nROCKS_PROPERTY() double x = 0;\nROCKS_PROPERTY() double y = 0;\nROCKS_PROPERTY() double z = 0;\n};\n}\n",
                "RMC2607", "mirror");
        });

        // 태그 저장 값(rocks::tags::Tag·TagSet)은 ScriptType 없이 언어 타입 `Tag?`·`Tag`·`TagSet`으로 보인다(B4 태그 행 — ScriptRuntime 18장
        // 22.5절 a2-D1). 노출할 수 없는 조합은 RMC2601이다(태그 Set 원소·Map 키는 리플렉션이 먼저 막는다 — RMC2305).
        suite.Add("Meta.SparksBindingTags", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(BindingThing(
                "explicit Thing(rocks::Allocator& a) noexcept : traits(a), markers(a), byName(a) {}\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::tags::Tag marker;\n" +
                "ROCKS_PROPERTY(ScriptWritable) rocks::tags::TagSet traits;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::Array<rocks::tags::Tag> markers;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::OrderedMap<rocks::String, rocks::tags::Tag> byName;\n" +
                "ROCKS_FUNCTION(ScriptCallable) rocks::tags::Tag Pick(const rocks::tags::TagSet& from) noexcept;", TagPreamble));
            using JsonDocument schema = JsonDocument.Parse(File.ReadAllBytes(probe.BindingSchema));
            Verify.That(BindingFields(BindingType(schema, "Thing")).SequenceEqual([("Marker", "Tag?", ""), ("Traits", "TagSet", "readWrite"),
                ("Markers", "Array<Tag>", ""), ("ByName", "Map<string, Tag>", "")]), "tags map to the language types");
            Verify.That(schema.RootElement.GetProperty("types").EnumerateArray().All(type => type.GetProperty("name").GetString() == "Thing"),
                "the tag structs themselves are not Sparks types");
            JsonElement pick = BindingType(schema, "Thing").GetProperty("functions").EnumerateArray().Single();
            Verify.Equal("Tag?", pick.GetProperty("returns").GetString(), "a Tag result is Tag?");
            Verify.Equal("TagSet", pick.GetProperty("parameters")[0].GetProperty("type").GetString(), "a TagSet parameter is TagSet");
        });
        AddRejectGroup(context, "Meta.SparksBindingRejectsTagCombinations", [
            BindingThing("ROCKS_PROPERTY(ScriptReadOnly) rocks::Optional<rocks::tags::Tag> maybe;", TagPreamble),
            BindingThing("ROCKS_PROPERTY(ScriptReadOnly) rocks::Optional<rocks::tags::TagSet> maybe;", TagPreamble),
            BindingThing("explicit Thing(rocks::Allocator& a) noexcept : sets(a) {}\nROCKS_PROPERTY(ScriptReadOnly) rocks::Array<rocks::tags::TagSet> sets;",
                TagPreamble),
            BindingThing("explicit Thing(rocks::Allocator& a) noexcept : sets(a) {}\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::OrderedMap<rocks::int32, rocks::tags::TagSet> sets;", TagPreamble),
            BindingThing("ROCKS_FUNCTION(ScriptCallable) rocks::Result<rocks::tags::TagSet> TryAct() noexcept;", TagPreamble),
            BindingThing("ROCKS_FUNCTION(ScriptCallable) rocks::Result<rocks::tags::Tag> TryAct() noexcept;", TagPreamble),
            BindingThing("ROCKS_FUNCTION(ScriptCallable) rocks::Array<rocks::tags::Tag> Act() noexcept;", TagPreamble),
            BindingThing("ROCKS_FUNCTION(ScriptCallable) void Act(const rocks::Array<rocks::tags::Tag>& marks) noexcept;", TagPreamble)],
            "RMC2601", "cannot be shown to Sparks");

        // 클래스 참조(B4 개정 12·13 — ScriptRuntime 23장 27.9절 g4c1-D2·27.11절 g4d-D4): 최상위 `Class<T>?`(필드·struct 멤버), 타입 인자 안
        // `Class<T>`(Array 원소·Set 원소·Map 키·값), 값 매개변수(첫 자리가 아닌 ClassRef)와 반환. 노출하지 않은 Base는 RMC2602(ClassRef<rocks::Object>는
        // 리플렉션이 먼저 막는다 — RMC2003)다.
        suite.Add("Meta.SparksBindingClassRefs", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(BindingThing(
                "explicit Thing(rocks::Allocator& a) noexcept : kinds(a), byId(a), sets(a), counts(a) {}\n" +
                "ROCKS_PROPERTY(ScriptWritable) rocks::ClassRef<Thing> kind;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::Array<rocks::ClassRef<Thing>> kinds;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::OrderedMap<rocks::int32, rocks::ClassRef<Thing>> byId;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::OrderedSet<rocks::ClassRef<Thing>> sets;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) rocks::OrderedMap<rocks::ClassRef<Thing>, rocks::int32> counts;\n" +
                "ROCKS_PROPERTY(ScriptReadOnly) Rack rack;\n" +
                "ROCKS_FUNCTION(ScriptCallable) rocks::ClassRef<Thing> Pick(rocks::int32 at, rocks::ClassRef<Thing> preferred) noexcept;",
                "ROCKS_CLASS(ScriptType)\nstruct Gun : public rocks::Object {};\n" +
                "ROCKS_STRUCT(ScriptType)\nstruct Rack {\nROCKS_PROPERTY(ScriptReadOnly) rocks::ClassRef<Gun> kind;\n};\n"));
            using JsonDocument schema = JsonDocument.Parse(File.ReadAllBytes(probe.BindingSchema));
            Verify.That(BindingFields(BindingType(schema, "Thing")).SequenceEqual([("Kind", "Class<Thing>?", "readWrite"),
                ("Kinds", "Array<Class<Thing>>", ""), ("ById", "Map<int32, Class<Thing>>", ""), ("Sets", "Set<Class<Thing>>", ""),
                ("Counts", "Map<Class<Thing>, int32>", ""), ("Rack", "Rack", "")]), "class references map to Class<T>");
            Verify.That(BindingFields(BindingType(schema, "Rack")).SequenceEqual([("Kind", "Class<Gun>?", "")]), "a struct ClassRef member is Class<T>?");
            JsonElement pick = BindingType(schema, "Thing").GetProperty("functions").EnumerateArray().Single();
            Verify.Equal("Class<Thing>?", pick.GetProperty("returns").GetString(), "a ClassRef result is Class<T>?");
            Verify.Equal("Class<Thing>?", pick.GetProperty("parameters")[1].GetProperty("type").GetString(), "a value ClassRef parameter");
            Verify.That(!pick.TryGetProperty("typeParameters", out _), "a ClassRef after the first parameter is a value, not a type argument");
        });
        AddRejectGroup(context, "Meta.SparksBindingRejectsClassRefTargets", [
            BindingThing("ROCKS_PROPERTY(ScriptReadOnly) rocks::ClassRef<Plain> plain;")],
            "RMC2602", "not");

        // RMC2601: Sparks에 대응 타입이 없는 필드(Name·Guid 계열·중첩 Optional은 리플렉션에 없다)다.
        AddRejectGroup(context, "Meta.SparksBindingRejectsUnsupportedFieldTypes", [
            BindingThing("ROCKS_PROPERTY(ScriptReadOnly) rocks::Name label;"),
            BindingThing("ROCKS_PROPERTY(ScriptReadOnly) rocks::Guid key;"),
            BindingThing("ROCKS_PROPERTY(ScriptReadOnly) rocks::int32 grid[3] = {};")],
            "RMC2601", "cannot be shown to Sparks");
        // RMC2602: 노출하지 않은 대상 타입(클래스·enum)과 asset이 아닌 Soft 대상이다(rocks::Object 대상은 개정 16부터 `Object?` —
        // ScriptRuntime 49장 ob-D2, 위 Anything).
        AddRejectGroup(context, "Meta.SparksBindingRejectsHiddenTargets", [
            BindingThing("ROCKS_PROPERTY(ScriptReadOnly) rocks::ObjectRef<Plain> plain;"),
            BindingThing("ROCKS_PROPERTY(ScriptReadOnly) Secret secret = Secret::A;"),
            BindingThing("explicit Thing(rocks::Allocator& a) noexcept : self(a) {}\nROCKS_PROPERTY(ScriptReadOnly) rocks::SoftObjectRef<Thing> self;")],
            "RMC2602", "not");
        // RMC2603: 함께 쓸 수 없는 노출 지정자다.
        AddRejectGroup(context, "Meta.SparksBindingRejectsConflictingSpecifiers", [
            BindingThing("ROCKS_PROPERTY(ScriptReadOnly, ScriptWritable) rocks::int32 count = 0;"),
            BindingThing("ROCKS_PROPERTY(ReadOnly, ScriptWritable) rocks::int32 count = 0;"),
            BindingThing("ROCKS_PROPERTY(ScriptName = \"Total\") rocks::int32 count = 0;"),
            BindingThing("", "ROCKS_CLASS(ScriptType, NotScriptType)\nstruct Both : public rocks::Object {};\n"),
            BindingThing("", "ROCKS_CLASS(ScriptExtensible, NotScriptExtensible)\nstruct Both : public rocks::Object {};\n"),
            BindingThing("", "ROCKS_CLASS(ScriptExtensible, NotScriptType)\nstruct Both : public rocks::Object {};\n"),
            BindingThing("", "ROCKS_CLASS(ScriptWorldAccess, NotScriptType)\nstruct Both : public rocks::Object {};\n")],
            "RMC2603", "");
        // RMC2604: Sparks 이름 형식(필드의 `_`·ScriptName·enum case·점이 든 타입 도구 이름)이다.
        AddRejectGroup(context, "Meta.SparksBindingRejectsBadNames", [
            BindingThing("ROCKS_PROPERTY(ScriptReadOnly) rocks::int32 max_count = 0;"),
            BindingThing("ROCKS_PROPERTY(ScriptReadOnly, ScriptName = \"total\") rocks::int32 count = 0;"),
            BindingThing("", "ROCKS_ENUM(ScriptType)\nenum class Mode : rocks::uint8 { first };\n"),
            BindingThing("", "ROCKS_CLASS(ScriptType, Name = \"Weapons.Sword\")\nstruct Sword : public rocks::Object {};\n")],
            "RMC2604", "");
        // RMC2605: 보이는 사슬 안의 Sparks 필드 이름 겹침이다.
        AddRejectGroup(context, "Meta.SparksBindingRejectsDuplicateNames", [
            BindingPreamble + "ROCKS_CLASS(ScriptType)\nstruct Thing : public rocks::Object {\nROCKS_PROPERTY(ScriptReadOnly) rocks::int32 score = 0;\n};\n" +
                "ROCKS_CLASS()\nstruct Child : public Thing {\nROCKS_PROPERTY(ScriptReadOnly, ScriptName = \"Score\") rocks::int32 other = 0;\n};\n}\n",
            BindingThing("ROCKS_PROPERTY(ScriptReadOnly) rocks::int32 total = 0;\nROCKS_PROPERTY(ScriptReadOnly, ScriptName = \"Total\") rocks::int32 sum = 0;")],
            "RMC2605", "Sparks member name");
        // RMC2606: 언어 소유 타입 이름(rocks::Asset의 Asset 포함)과 object 필드의 hook 계열 이름(hook·On + hook·Unity 이름)이다.
        AddRejectGroup(context, "Meta.SparksBindingRejectsLanguageNames", [
            BindingThing("ROCKS_PROPERTY(ScriptReadOnly) bool tick = false;"),
            BindingThing("ROCKS_PROPERTY(ScriptReadOnly) bool onStart = false;"),
            BindingThing("ROCKS_PROPERTY(ScriptReadOnly) bool update = false;"),
            BindingThing("", "ROCKS_CLASS(ScriptType, Name = \"Text\")\nstruct Label : public rocks::Object {};\n"),
            BindingPreamble.Replace("ROCKS_CLASS()\nclass Asset", "ROCKS_CLASS(ScriptType)\nclass Asset", StringComparison.Ordinal) + "}\n"],
            "RMC2606", "");
        // RMC2607: 쿠킹에서 빠지거나 Sparks 값이 될 수 없는 타입·필드(EditorOnly·Flags enum·보이는 case 없음)다. EditorOnly 클래스의 노출
        // 필드도 RMC2607이다(RMC2608의 "ScriptType을 붙인다"는 안내가 맞지 않는다).
        AddRejectGroup(context, "Meta.SparksBindingRejectsUnexposableTypes", [
            BindingPreamble + "ROCKS_CLASS(EditorOnly)\nstruct Tool : public rocks::Object {\nROCKS_PROPERTY(ScriptReadOnly) rocks::int32 count = 0;\n};\n}\n",
            BindingThing("", "ROCKS_CLASS(EditorOnly, ScriptType)\nstruct Tool : public rocks::Object {};\n"),
            BindingThing("", "ROCKS_CLASS(EditorOnly, ScriptWorldAccess)\nstruct Tool : public rocks::Object {};\n"),
            BindingThing("", "ROCKS_CLASS(ScriptType, ScriptWorldAccess)\nstruct Sheet : public rocks::Asset {};\n"),
            BindingThing("#if ROCKS_WITH_EDITOR_DATA\nROCKS_PROPERTY(EditorOnly, ScriptReadOnly) rocks::int32 note = 0;\n#endif"),
            BindingThing("", "ROCKS_ENUM(Flags, ScriptType)\nenum class Bits : rocks::uint8 { A = 1, B = 2 };\n"),
            BindingThing("", "ROCKS_ENUM(ScriptType)\nenum class Empty : rocks::uint8 { Count ROCKS_ENUMERATOR(Hidden) };\n")],
            "RMC2607", "");
        // RMC2608: 노출하지 않은 타입의 노출 필드다.
        AddRejectGroup(context, "Meta.SparksBindingRejectsFieldOnHiddenType", [
            BindingPreamble + "ROCKS_CLASS()\nstruct Plain : public rocks::Object {\nROCKS_PROPERTY(ScriptReadOnly) rocks::int32 count = 0;\n};\n}\n",
            BindingPreamble + "ROCKS_STRUCT()\nstruct Point {\nROCKS_PROPERTY(ScriptReadOnly) rocks::int32 x = 0;\n};\n}\n",
            BindingThing("", "ROCKS_CLASS(ScriptWorldAccess)\nstruct Lone : public rocks::Object {};\n")],
            "RMC2608", "not a Sparks type");
    }
}

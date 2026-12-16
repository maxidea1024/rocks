using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// meta 시험 중 Sparks 재정의 가능 C++ 함수(ROCKS_FUNCTION(ScriptOverridable) — Docs/Design/ScriptRuntime/40-EI10-Plan.ko.md e10-D1·33.6절 a-D1–a-D8·
// 33.7절) 시험이다: descriptor schema 21의 flag·interfaceFunction(IR-D14), binding schema의 overridable·abstract·const·interface와 dispatch id,
// 대리 클래스 ScriptProxy<X>를 만드는 클래스(사슬에 재정의 가능 함수가 있는 실효 확장·final 아닌 클래스)와 생성 코드 컴파일(editor·game),
// 거부 사례마다 RMC2710–RMC2714·RMC2716·RMC2717. 두 front end(clang·header)가 같은 결과를 내야 한다.
internal static partial class MetaTests
{
    // 리플렉션 함수가 없는 가상 Refresh를 둔 뿌리 Root다(재정의 가능 함수는 override 하나로도 가상이다).
    private const string OverrideRoot =
        "ROCKS_CLASS()\nclass Root : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\nvirtual void Refresh() noexcept {}\n};\n";

    // 리플렉션 함수 Score를 가진 interface다.
    private const string OverrideInterface =
        "ROCKS_INTERFACE()\nclass IScore {\nROCKS_GENERATED_BODY()\npublic:\nROCKS_FUNCTION() virtual rocks::int32 Score(rocks::int32 bonus) noexcept = 0;\n" +
        "protected:\n~IScore() = default;\n};\n";

    // 재정의 가능 함수 Ping(int32)를 가진 확장 클래스 Thing(Root 파생, IScore 구현) 뒤에 after를 둔 원본이다.
    private static string OverrideThing(string members, string after = "") =>
        BindingPreamble + OverrideRoot + OverrideInterface +
        "ROCKS_CLASS(ScriptExtensible)\nclass Thing : public Root, public IScore {\nROCKS_GENERATED_BODY()\npublic:\n" +
        "ROCKS_FUNCTION(ScriptOverridable) virtual void Ping(rocks::int32 value) noexcept;\n" +
        "ROCKS_FUNCTION() rocks::int32 Score(rocks::int32 bonus) noexcept override { return bonus; }\n" + members + "\n};\n" + after + "}\n";

    // 확장 클래스 하나(members)만 둔 원본이다.
    private static string OverrideOnly(string specifiers, string members, string after = "") =>
        BindingPreamble + "ROCKS_CLASS(" + specifiers + ")\nclass Thing : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\n" + members + "\n};\n" +
        after + "}\n";

    private static void RegisterScriptOverrides(MetaContext context)
    {
        var (suite, options, actualEnvironment, generator, compiler) = context;
        suite.Add("Meta.ScriptOverridables", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(BindingPreamble + OverrideRoot + OverrideInterface +
                "ROCKS_CLASS(ScriptExtensible)\nclass Thing : public Root, public IScore {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "ROCKS_FUNCTION(ScriptOverridable) virtual void Ping(rocks::int32 value) noexcept;\n" +
                "ROCKS_FUNCTION(ScriptOverridable) virtual rocks::Result<rocks::int32> Check(const rocks::String& text) const noexcept;\n" +
                "ROCKS_FUNCTION(ScriptOverridable) rocks::int32 Score(rocks::int32 bonus) noexcept override { return bonus; }\n" +
                "ROCKS_FUNCTION(ScriptOverridable) void Refresh() noexcept override {}\n" +
                "ROCKS_FUNCTION(ScriptCallable) void Jump() noexcept;\n" +
                "ROCKS_FUNCTION() virtual void Quiet() noexcept {}\n" +
                "private:\nROCKS_FUNCTION(ScriptOverridable, ScriptName = \"Secretly\") virtual void Hidden() noexcept {}\n};\n" +
                "ROCKS_CLASS(Abstract, ScriptExtensible)\nclass Shape : public Thing {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "ROCKS_FUNCTION(ScriptOverridable) virtual void Signal(rocks::int32 value) noexcept = 0;\n" +
                "ROCKS_FUNCTION(ScriptOverridable) virtual rocks::Result<rocks::int32> Evaluate(rocks::int32 value) noexcept = 0;\n" +
                "protected:\nShape() noexcept = default;\n};\n" +
                "ROCKS_CLASS()\nclass Child : public Thing {\nROCKS_GENERATED_BODY()\npublic:\nvoid Ping(rocks::int32 value) noexcept override;\n" +
                "void Quiet() noexcept final {}\n};\n" +
                "ROCKS_CLASS(NotScriptExtensible)\nclass Sealed final : public Thing {\nROCKS_GENERATED_BODY()\n};\n" +
                "ROCKS_CLASS(ScriptExtensible)\nclass Bare : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "ROCKS_FUNCTION(ScriptCallable) void Jump() noexcept;\n};\n}\n");

            string scoreId;
            using (JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(probe.Descriptor)))
            {
                JsonElement Function(string type, string name) => DescriptorType(descriptor, type).GetProperty("functions").EnumerateArray()
                    .Single(function => function.GetProperty("name").GetString() == name);
                string[] Flags(string type, string name) => Strings(Function(type, name).GetProperty("flags"));
                scoreId = Function("probe::IScore", "Score").GetProperty("id").GetString()!;
                Verify.That(Flags("probe::Thing", "Ping").SequenceEqual(["ScriptOverridable"]), "Ping flags: " + string.Join(",", Flags("probe::Thing", "Ping")));
                Verify.That(Flags("probe::Thing", "Check").SequenceEqual(["Const", "ReturnsResult", "ScriptOverridable"]), "Check flags");
                Verify.That(Flags("probe::Shape", "Signal").SequenceEqual(["ScriptOverridable", "ScriptAbstract"]), "Signal flags");
                Verify.That(Flags("probe::Shape", "Evaluate").SequenceEqual(["ReturnsResult", "ScriptOverridable", "ScriptAbstract"]), "Evaluate flags");
                Verify.That(Flags("probe::Thing", "Quiet").Length == 0, "a virtual function without ScriptOverridable");
                Verify.Equal("Secretly", Function("probe::Thing", "Hidden").GetProperty("scriptName").GetString(), "ScriptName on an overridable function");

                // IR-D14: interface 함수의 재정의는 interface 함수 ID와 interface 정규 이름을 싣고, 그 밖의 함수는 빈 문자열이다.
                Verify.Equal(scoreId, Function("probe::Thing", "Score").GetProperty("interfaceFunction").GetString(), "interfaceFunction");
                Verify.Equal("probe::IScore", Function("probe::Thing", "Score").GetProperty("interface").GetString(), "interface");
                Verify.That(Function("probe::Thing", "Score").GetProperty("id").GetString() != scoreId, "the class function keeps its own ID");
                Verify.Equal("", Function("probe::Thing", "Ping").GetProperty("interfaceFunction").GetString(), "no interfaceFunction");
                Verify.Equal("", Function("probe::Thing", "Ping").GetProperty("interface").GetString(), "no interface");
            }

            using (JsonDocument schema = JsonDocument.Parse(File.ReadAllBytes(probe.BindingSchema)))
            {
                JsonElement[] functions = [.. BindingType(schema, "Thing").GetProperty("functions").EnumerateArray()];
                string Shape(JsonElement function) => Compact(string.Join(",", function.EnumerateObject().Where(property => property.Name != "id")
                    .Select(property => property.Name + "=" + property.Value.GetRawText())));
                string[] shapes = [.. functions.Select(Shape)];
                string[] expected =
                [
                    "name=\"Ping\",overridable=true,parameters=[{\"name\":\"value\",\"type\":\"int32\"}]",
                    "name=\"Check\",overridable=true,const=true,parameters=[{\"name\":\"text\",\"type\":\"string\"}],returns=\"Result<int32>\"",
                    "name=\"Score\",overridable=true,interface=\"IScore\",parameters=[{\"name\":\"bonus\",\"type\":\"int32\"}],returns=\"int32\"",
                    "name=\"Refresh\",overridable=true",
                    "name=\"Jump\"",
                    "name=\"Secretly\",overridable=true"
                ];
                Verify.That(shapes.SequenceEqual(expected.Select(Compact)), "functions:\n" + string.Join("\n", shapes));
                Verify.Equal(scoreId, functions[2].GetProperty("id").GetString(), "dispatch id of an interface override is the interface function ID");

                JsonElement[] shape = [.. BindingType(schema, "Shape").GetProperty("functions").EnumerateArray()];
                Verify.That(shape.Select(Shape).SequenceEqual(new[]
                {
                    "name=\"Signal\",overridable=true,abstract=true,parameters=[{\"name\":\"value\",\"type\":\"int32\"}]",
                    "name=\"Evaluate\",overridable=true,abstract=true,parameters=[{\"name\":\"value\",\"type\":\"int32\"}],returns=\"Result<int32>\""
                }.Select(Compact)), "abstract functions:\n" + string.Join("\n", shape.Select(Shape)));
            }

            // 대리는 사슬에 재정의 가능 함수가 있는 확장·final 아닌 클래스만 갖는다(Sealed는 final, Bare는 재정의 가능 함수가 없다).
            string generated = Compact(probe.GeneratedText());
            foreach (string proxied in new[] { "Thing", "Shape", "Child" })
            {
                Verify.That(generated.Contains(Compact($"class ScriptProxy<::probe::{proxied}> final"), StringComparison.Ordinal), "proxy for " + proxied);
            }

            foreach (string plain in new[] { "Sealed", "Bare", "Root" })
            {
                Verify.That(!generated.Contains(Compact($"ScriptProxy<::probe::{plain}>"), StringComparison.Ordinal), "no proxy for " + plain);
            }

            ProcessResult editor = await probe.CompileGeneratedAsync();
            Verify.Equal(0, editor.ExitCode, "generated code compiles (editor): " + editor.StdOut + editor.StdErr);
            ProcessResult game = await probe.CompileGeneratedAsync(editor: false);
            Verify.Equal(0, game.ExitCode, "generated code compiles (game): " + game.StdOut + game.StdErr);
        });

        AddRejectGroup(context, "Meta.ScriptOverridableNotVirtual",
        [
            OverrideOnly("ScriptExtensible", "ROCKS_FUNCTION(ScriptOverridable) void Ping() noexcept {}"),
            OverrideThing("ROCKS_FUNCTION(ScriptOverridable) void Refresh() noexcept final {}")
        ], "RMC2710", "must be virtual and not final");

        AddRejectGroup(context, "Meta.ScriptOverridableClass",
        [
            OverrideOnly("", "ROCKS_FUNCTION(ScriptOverridable) virtual void Ping() noexcept {}"),
            BindingPreamble + OverrideRoot + "ROCKS_CLASS(ScriptExtensible)\nclass Thing final : public Root {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "ROCKS_FUNCTION(ScriptOverridable) void Refresh() noexcept override {}\n};\n}\n"
        ], "RMC2711", "so Sparks classes cannot override the function");

        AddRejectGroup(context, "Meta.ScriptOverridableFinalClass",
            [OverrideThing("", "ROCKS_CLASS()\nclass Leaf final : public Thing {\nROCKS_GENERATED_BODY()\n};\n")],
            "RMC2711", "the final class is ScriptExtensible and inherits the ScriptOverridable function");

        AddRejectGroup(context, "Meta.ScriptOverridableAbstractClass",
            [OverrideOnly("ScriptExtensible", "ROCKS_FUNCTION(ScriptOverridable) virtual void Signal() noexcept = 0;")],
            "RMC2712", "needs ROCKS_CLASS(Abstract)");

        AddRejectGroup(context, "Meta.ScriptOverridableAbstractResult",
            [OverrideOnly("Abstract, ScriptExtensible", "ROCKS_FUNCTION(ScriptOverridable) virtual rocks::int32 Evaluate() noexcept = 0;")],
            "RMC2712", "returns void or Result<T>");

        AddRejectGroup(context, "Meta.ScriptOverridableStatic",
            [OverrideOnly("ScriptExtensible", "ROCKS_FUNCTION(ScriptOverridable) static void Make() noexcept;")],
            "RMC2713", "a static function cannot be ScriptOverridable");

        foreach ((string conflict, string member) in new[]
        {
            ("EditorOnly", "#if ROCKS_WITH_EDITOR\nROCKS_FUNCTION(ScriptOverridable, EditorOnly) virtual void Ping() noexcept {}\n#endif"),
            ("Pure", "ROCKS_FUNCTION(ScriptOverridable, Pure) virtual rocks::int32 Peek() const noexcept { return 0; }"),
            ("Notify", "ROCKS_FUNCTION(ScriptOverridable, Pure, Notify) virtual rocks::int32 Peek() const noexcept { return 0; }"),
            ("ScriptGetter", "ROCKS_FUNCTION(ScriptOverridable, ScriptGetter = \"Level\") virtual rocks::int32 GetLevel() const noexcept { return 0; }"),
            ("ScriptSetter", "ROCKS_FUNCTION(ScriptOverridable, ScriptSetter = \"Level\") virtual void SetLevel(rocks::int32 value) noexcept;"),
            ("ScriptCallable", "ROCKS_FUNCTION(ScriptOverridable, ScriptCallable) virtual void Ping() noexcept {}")
        })
        {
            // Notify는 Pure 다음에 본다(첫 금지 지정자를 알린다).
            string reported = conflict == "Notify" ? "Pure" : conflict;
            AddRejectGroup(context, "Meta.ScriptOverridableWith" + conflict, [OverrideOnly("ScriptExtensible", member)],
                "RMC2713", "ScriptOverridable cannot be combined with " + reported);
        }

        AddRejectGroup(context, "Meta.ScriptOverridableInterface",
        [
            BindingPreamble + "ROCKS_INTERFACE()\nclass IUse {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "ROCKS_FUNCTION(ScriptOverridable) virtual void Use() noexcept = 0;\nprotected:\n~IUse() = default;\n};\n}\n"
        ], "RMC2714", "an interface function cannot be ScriptOverridable");

        AddRejectGroup(context, "Meta.ScriptOverridableFinalReimplementation",
        [
            OverrideThing("", "ROCKS_CLASS()\nclass Child : public Thing {\nROCKS_GENERATED_BODY()\npublic:\nvoid Ping(rocks::int32 value) noexcept final;\n};\n"),
            OverrideThing("", "ROCKS_CLASS()\nclass Child : public Thing {\nROCKS_GENERATED_BODY()\n};\n" +
                "ROCKS_CLASS()\nclass Grandchild : public Child {\nROCKS_GENERATED_BODY()\npublic:\nvoid Ping(rocks::int32 value) noexcept override final;\n};\n")
        ], "RMC2716", "re-implements the ScriptOverridable function probe::Thing::Ping as final");

        AddRejectGroup(context, "Meta.ScriptOverridablePureImplementation",
        [
            OverrideOnly("Abstract, ScriptExtensible", "ROCKS_FUNCTION(ScriptOverridable) virtual void Signal() noexcept = 0;\nprotected:\nThing() noexcept = default;",
                "ROCKS_CLASS()\nclass Square : public Thing {\nROCKS_GENERATED_BODY()\npublic:\nvoid Signal() noexcept override {}\n};\n")
        ], "RMC2716", "implements the pure ScriptOverridable function probe::Thing::Signal in C++");

        AddRejectGroup(context, "Meta.ScriptOverridableHidden",
        [
            OverrideThing("", "ROCKS_CLASS()\nclass Child : public Thing {\nROCKS_GENERATED_BODY()\npublic:\nvoid Ping(rocks::int32 value) noexcept;\n};\n"),
            OverrideThing("", "ROCKS_CLASS()\nclass Child : public Thing {\nROCKS_GENERATED_BODY()\npublic:\ntemplate <class T>\nvoid Ping(T value) noexcept;\n};\n")
        ], "RMC2717", "redeclares or hides the ScriptOverridable function probe::Thing::Ping without override");
        // 다른 시그니처의 같은 이름 멤버는 C++ 경고(-Woverloaded-virtual)가 먼저 거부한다(위 두 사례는 경고가 없는 가리기다).
    }
}

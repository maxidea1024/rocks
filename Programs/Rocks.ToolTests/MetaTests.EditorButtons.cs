using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// meta 시험 중 세부 패널 버튼 지정자(ROCKS_FUNCTION(EditorButton, DisplayName, Category, Help, DisplayPriority) — Docs/Design/ScriptRuntime/
// 55-EI13.ko.md 55.4절)다: 생성 schema의 TypeEditorMeta::buttons와 편집 데이터 조합 밖의 빈 값, 두 조합 컴파일, 거부 사례(RMC2718 — 짝 없는 부속
// 지정자·순위 값, RMC2719 — 조합·함수 모양·interface·겹친 이름, RMC3404·RMC3405 — 표시 글).
internal static partial class MetaTests
{
    private static void RegisterEditorButtons(MetaContext context)
    {
        var (suite, options, actualEnvironment, generator, compiler) = context;
        // 빈 글이 생성 코드에 나오는 꼴(Compact 뒤).
        const string Empty = "Span<constchar>(\"\",0)";
        suite.Add("Meta.EditorButtons", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(FunctionValue(
                "ROCKS_FUNCTION(EditorButton, DisplayName = \"Rebuild All\", Category = \"Tools|Build\", Help = \"Rebuilds\\neverything.\", DisplayPriority = -3)\n" +
                "void Rebuild() noexcept;\n" +
                "ROCKS_FUNCTION(EditorButton, Name = \"Verify\", DisplayPriority = -2147483648) rocks::Result<void> Check() noexcept;\n" +
                "ROCKS_FUNCTION() void Plain() noexcept;\n" +
                EditorOpen + "ROCKS_FUNCTION(EditorButton, EditorOnly) void Inspect() noexcept;\n#endif\n" +
                "private:\nROCKS_FUNCTION(EditorButton) void Hidden() noexcept;"));
            using (JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(probe.Descriptor)))
            {
                // 버튼 정보는 선언한 타입의 편집 블록에만 있다. descriptor의 help는 치트 도움말이라 비어 있다.
                JsonElement rebuild = DescriptorType(descriptor, "probe::Value").GetProperty("functions").EnumerateArray()
                    .Single(function => function.GetProperty("name").GetString() == "Rebuild");
                Verify.That(Strings(rebuild.GetProperty("flags")).Length == 0, "Rebuild flags");
                Verify.Equal("", rebuild.GetProperty("help").GetString(), "Rebuild help");
            }

            string generated = Compact(probe.GeneratedText());
            int table = generated.IndexOf("staticconstEditorButtonMetarocksTypeButtons[]={", StringComparison.Ordinal);
            Verify.That(table >= 0, "button table:\n" + generated);
            string buttons = generated[table..generated.IndexOf("};", table, StringComparison.Ordinal)];
            string[] parts =
            [
                "Span<constchar>(\"Rebuild\",7),Span<constchar>(\"RebuildAll\",11),Span<constchar>(\"Tools|Build\",11),Span<constchar>(\"Rebuilds\\neverything.\",20),-3}",
                $"Span<constchar>(\"Verify\",6),{Empty},{Empty},{Empty},(-2147483647-1)}}",
                "#ifROCKS_WITH_EDITOREditorButtonMeta{",
                $"Span<constchar>(\"Inspect\",7),{Empty},{Empty},{Empty},0}},#endif",
                $"Span<constchar>(\"Hidden\",6),{Empty},{Empty},{Empty},0}}",
                "EditorButtonMeta{},"
            ];
            int cursor = 0;
            foreach (string part in parts)
            {
                int found = buttons.IndexOf(part, cursor, StringComparison.Ordinal);
                Verify.That(found >= 0, $"button table has {part} in order:\n{buttons}");
                cursor = found;
            }

            Verify.That(!buttons.Contains("\"Plain\"", StringComparison.Ordinal), "an unmarked function is not a button");
            Verify.That(generated.Contains("Span<constEditorButtonMeta>(rocksTypeButtons,sizeof(rocksTypeButtons)/sizeof(rocksTypeButtons[0])-1)};", StringComparison.Ordinal),
                "the type block refers to the table");
            ProcessResult compiled = await probe.CompileGeneratedAsync();
            Verify.Equal(0, compiled.ExitCode, "generated code compiles: " + compiled.StdOut + compiled.StdErr);
            ProcessResult game = await probe.CompileGeneratedAsync(editor: false);
            Verify.Equal(0, game.ExitCode, "generated code compiles without the editor: " + game.StdOut + game.StdErr);
        });

        // 버튼 이름: 재정의 가능 함수는 Sparks 이름이다(재정의가 표시를 다시 달면 같은 이름으로 접힌다).
        suite.Add("Meta.EditorButtonOverridableName", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(FunctionPreamble + "ROCKS_CLASS(ScriptExtensible)\nclass Value : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "ROCKS_FUNCTION(EditorButton, ScriptOverridable, ScriptName = \"Refresh\") virtual rocks::Result<void> TryRefresh() noexcept;\n};\n}\n");
            string generated = Compact(probe.GeneratedText());
            int table = generated.IndexOf("rocksTypeButtons[]={", StringComparison.Ordinal);
            Verify.That(table >= 0 && generated.IndexOf($"Span<constchar>(\"Refresh\",7),{Empty},{Empty},{Empty},0}}", table, StringComparison.Ordinal) > table, "button name:\n" + generated);
        });

        AddRejectGroup(context, "Meta.EditorButtonSpecifierPairs", [
            FunctionValue("ROCKS_FUNCTION(DisplayName = \"Go\") void Go() noexcept;"),
            FunctionValue("ROCKS_FUNCTION(Category = \"Tools\") void Go() noexcept;"),
            FunctionValue("ROCKS_FUNCTION(DisplayPriority = 1) void Go() noexcept;")],
            "RMC2718", "needs EditorButton");
        AddRejectGroup(context, "Meta.EditorButtonPriority", [
            FunctionValue("ROCKS_FUNCTION(EditorButton, DisplayPriority = 1.5) void Go() noexcept;"),
            FunctionValue("ROCKS_FUNCTION(EditorButton, DisplayPriority = 2147483648) void Go() noexcept;")],
            "RMC2718", "DisplayPriority must be a 32-bit integer");
        AddRejectGroup(context, "Meta.EditorButtonConflicts", [
            CheatValue("ROCKS_FUNCTION(EditorButton, Cheat, Help = \"God\") void God() noexcept;"),
            FunctionValue("ROCKS_FUNCTION(EditorButton, Pure) rocks::int32 Count() const noexcept { return count; }"),
            FunctionValue("ROCKS_FUNCTION(EditorButton, Notify) rocks::int32 Count() const noexcept { return count; }"),
            FunctionValue("ROCKS_FUNCTION(EditorButton, ScriptGetter = \"Level\") rocks::int32 Level() const noexcept { return count; }"),
            FunctionValue("ROCKS_FUNCTION(EditorButton, ScriptSetter = \"Level\") void SetLevel(rocks::int32 level) noexcept;")],
            "RMC2719", "EditorButton cannot be combined");
        AddRejectGroup(context, "Meta.EditorButtonShape", [
            FunctionValue("ROCKS_FUNCTION(EditorButton) static void Go() noexcept;"),
            FunctionValue("ROCKS_FUNCTION(EditorButton) void Go(rocks::int32 step) noexcept;"),
            FunctionValue("ROCKS_FUNCTION(EditorButton) rocks::int32 Go() noexcept;"),
            FunctionValue("ROCKS_FUNCTION(EditorButton) rocks::Result<rocks::int32> Go() noexcept;"),
            FunctionValue("", extra: "ROCKS_INTERFACE()\nclass IButton {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "ROCKS_FUNCTION(EditorButton) virtual void Go() noexcept = 0;\nprotected:\n~IButton() = default;\n};\n")],
            "RMC2719", "needs a non-static class member function without parameters");
        AddRejectGroup(context, "Meta.EditorButtonRepeatedName", [
            FunctionPreamble + "ROCKS_CLASS(ScriptExtensible)\nclass Value : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "ROCKS_FUNCTION(EditorButton, ScriptOverridable) virtual rocks::Result<void> TryRefresh() noexcept;\n" +
                "ROCKS_FUNCTION(EditorButton) void Refresh() noexcept;\n};\n}\n"],
            "RMC2719", "is also named 'Refresh'");
        AddRejectGroup(context, "Meta.EditorButtonDisplayText", [
            FunctionValue("ROCKS_FUNCTION(EditorButton, DisplayName = \"\") void Go() noexcept;"),
            FunctionValue("ROCKS_FUNCTION(EditorButton, DisplayName = \"a\\nb\") void Go() noexcept;"),
            FunctionValue("ROCKS_FUNCTION(EditorButton, Help = \"a\\tb\") void Go() noexcept;")],
            "RMC3404", "without control characters");
        AddRejectGroup(context, "Meta.EditorButtonCategory", [
            FunctionValue("ROCKS_FUNCTION(EditorButton, Category = \"A||B\") void Go() noexcept;"),
            FunctionValue("ROCKS_FUNCTION(EditorButton, Category = \"\") void Go() noexcept;")],
            "RMC3405", "category path");
    }
}

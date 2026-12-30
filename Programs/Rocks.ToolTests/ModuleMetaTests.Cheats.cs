using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// 모듈 모드 시험 중 치트 함수 flag의 모듈 사이 판정이다(Docs/Design/CVarSystem/24-CheatSetDesign.ko.md 24.2절): 기반 모듈의 CheatSet 파생 클래스와
// 치트 함수(Cheat·Authority·help)가 descriptor schema 22로 전해지고, 파생 모듈의 클래스가 다른 모듈의 rocks::CheatSet 사슬을 따라 치트 함수를
// 선언한다. reader는 Cheat 없는 Authority, 치트가 아닌 함수의 help, static 치트를 거부한다.
internal static partial class ModuleMetaTests
{
    private const string CheatLower =
        "#pragma once\n#include <Meta/Annotations.h>\n#include <Object/ObjectRefs.h>\n#include <Object/Object.h>\nnamespace rocks {\n" +
        "ROCKS_CLASS(Abstract)\nclass ROCKS_LOWER_API CheatSet : public Object {\nROCKS_GENERATED_BODY()\n};\n}\nnamespace probe {\n" +
        "ROCKS_CLASS(Abstract)\nclass ROCKS_LOWER_API BaseCheats : public rocks::CheatSet {\nROCKS_GENERATED_BODY()\npublic:\n" +
        "ROCKS_FUNCTION(Cheat, Authority, Help = \"Toggle invulnerability\") void God(bool enable) noexcept { static_cast<void>(enable); }\n" +
        "ROCKS_FUNCTION() void Plain() noexcept {}\n};\n}\n";

    private static void RegisterCheats(TestSuite suite, Options options, IReadOnlyDictionary<string, string?> environment)
    {
        suite.Add("Meta.CheatsAcrossModules", async () =>
        {
            using Layout layout = new(options, environment);
            layout.Write("Lower/Public/Lower/Parent.h", CheatLower);
            layout.Manifest("Lower", ["rocks::CheatSet", "probe::BaseCheats"], [], ["probe::BaseCheats::God", "probe::BaseCheats::Plain"]);
            ProcessResult lower = await layout.RunModuleAsync("Lower", "Lower/Parent.h", []);
            Verify.Equal(0, lower.ExitCode, "lower module: " + lower.StdErr);
            string original = File.ReadAllText(layout.Descriptor("Lower"));
            using (JsonDocument descriptor = JsonDocument.Parse(original))
            {
                JsonElement god = Type(descriptor, "probe::BaseCheats").GetProperty("functions").EnumerateArray()
                    .Single(function => function.GetProperty("name").GetString() == "God");
                Verify.That(god.GetProperty("flags").EnumerateArray().Select(flag => flag.GetString()).SequenceEqual(["Cheat", "Authority"]), "God flags");
                Verify.Equal("Toggle invulnerability", god.GetProperty("help").GetString(), "God help");
            }

            // 파생 모듈의 치트는 import 사슬(probe::BaseCheats → rocks::CheatSet)로 CheatSet 파생 판정을 받는다.
            layout.Write("Upper/Public/Upper/Value.h",
                "#pragma once\n#include <Meta/Annotations.h>\n#include <Object/ObjectRefs.h>\n#include <Lower/Parent.h>\nnamespace probe {\n" +
                "ROCKS_CLASS()\nclass GameCheats : public BaseCheats {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "ROCKS_FUNCTION(Cheat, Help = \"Give an item\") void GiveItem(rocks::int32 count) noexcept { static_cast<void>(count); }\n};\n}\n");
            layout.Manifest("Upper", ["probe::GameCheats"], [], ["probe::GameCheats::GiveItem"]);
            ProcessResult upper = await layout.RunModuleAsync("Upper", "Upper/Value.h", ["Lower"]);
            Verify.Equal(0, upper.ExitCode, "upper module: " + upper.StdErr);
            string generated = Compact(layout.GeneratedText("Upper", "Public/Upper/Value.generated.h"));
            Verify.That(generated.Contains("Span<constchar>(\"GiveItem\",8),{},2048u", StringComparison.Ordinal), "derived cheat flags:\n" + generated);

            // descriptor reader: Cheat 없는 Authority, 치트가 아닌 함수의 help, static·EditorOnly·Pure·Notify 치트, 빈·넘치는·제어 문자 help의
            // 치트는 거부한다.
            string longHelp = new('h', Rocks.MetaCompiler.CheatRules.MaxHelpBytes + 1);
            foreach ((string what, string from, string to) in new[]
            {
                ("authority without cheat", "\"Cheat\",\n", ""),
                ("help on plain function", "\"help\": \"\"", "\"help\": \"Plain\""),
                ("static cheat", "\"Cheat\",\n", "\"Static\",\n            \"Cheat\",\n"),
                ("editor-only cheat", "\"Cheat\",\n", "\"EditorOnly\",\n            \"Cheat\",\n"),
                ("pure cheat", "\"Cheat\",\n", "\"Pure\",\n            \"Cheat\",\n"),
                ("notify cheat", "\"Cheat\",\n", "\"Notify\",\n            \"Cheat\",\n"),
                ("empty cheat help", "\"help\": \"Toggle invulnerability\"", "\"help\": \"\""),
                ("long cheat help", "\"help\": \"Toggle invulnerability\"", $"\"help\": \"{longHelp}\""),
                ("control character in cheat help", "\"help\": \"Toggle invulnerability\"", "\"help\": \"Toggle\\tinvulnerability\"")
            })
            {
                Verify.That(original.Contains(from, StringComparison.Ordinal), "descriptor fixture changed: " + what);
                string mutated = layout.Generated("Mutated", what.Replace(' ', '_') + ".rocksmeta.json");
                Directory.CreateDirectory(Path.GetDirectoryName(mutated)!);
                File.WriteAllText(mutated, original.Replace(from, to, StringComparison.Ordinal));
                await Reject(layout.RunUpperInputsAsync([(layout.Source("Upper/Public/Upper/Value.h"), "Upper/Value.h", false)], imports: [mutated]),
                    "RMC1000", "invalid descriptor");
            }
        });
    }
}

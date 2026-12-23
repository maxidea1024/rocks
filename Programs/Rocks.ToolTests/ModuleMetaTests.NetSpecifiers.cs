using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// 모듈 모드 시험 중 복제 지정자의 모듈 사이 전달이다(Docs/Design/GameNetworking 6.16절): 기반 모듈의 지정자가 descriptor의 net 칸으로 전해지고, 파생 모듈의
// 생성 schema가 상속 필드를 같은 지정자와 순서로 다시 싣는다. reader는 자리가 틀린 net 칸을 거부한다.
internal static partial class ModuleMetaTests
{
    private const string NetLower =
        "#pragma once\n#include <Meta/Annotations.h>\n#include <Object/ObjectRefs.h>\n#include <Object/Object.h>\nnamespace probe {\n" +
        "ROCKS_STRUCT()\nstruct ROCKS_LOWER_API Leaf {\nROCKS_PROPERTY() rocks::int32 count = 0;\n};\n" +
        "ROCKS_CLASS()\nclass ROCKS_LOWER_API Base : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\n" +
        "ROCKS_PROPERTY(Replicated, NetGroup = \"Team\") rocks::int32 first = 0;\n" +
        "ROCKS_PROPERTY(Replicated, OnReplicated = \"OnShared\", NetCondition = \"OwnerOnly\", NetRange = \"-3..12\") rocks::int32 shared = 0;\n" +
        "protected:\nvoid OnShared() noexcept {}\n};\n}\n";

    private static void RegisterNetSpecifiers(TestSuite suite, Options options, IReadOnlyDictionary<string, string?> environment)
    {
        suite.Add("Meta.NetSpecifiersAcrossModules", async () =>
        {
            using Layout layout = new(options, environment);
            layout.Write("Lower/Public/Lower/Parent.h", NetLower);
            layout.Manifest("Lower", ["probe::Leaf", "probe::Base"], ["probe::Leaf::count", "probe::Base::first", "probe::Base::shared"], []);
            ProcessResult lower = await layout.RunModuleAsync("Lower", "Lower/Parent.h", []);
            Verify.Equal(0, lower.ExitCode, "lower module: " + lower.StdErr);
            string original = File.ReadAllText(layout.Descriptor("Lower"));

            layout.Write("Upper/Public/Upper/Value.h",
                "#pragma once\n#include <Meta/Annotations.h>\n#include <Object/ObjectRefs.h>\n#include <Lower/Parent.h>\nnamespace probe {\n" +
                "ROCKS_CLASS()\nclass Derived : public Base {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "ROCKS_PROPERTY(Replicated, NetSplit) Leaf extra;\n};\n}\n");
            layout.Manifest("Upper", ["probe::Derived"], ["probe::Derived::extra"], []);
            ProcessResult upper = await layout.RunModuleAsync("Upper", "Upper/Value.h", ["Lower"]);
            Verify.Equal(0, upper.ExitCode, "upper module: " + upper.StdErr);
            using (JsonDocument descriptor = JsonDocument.Parse(File.ReadAllText(layout.Descriptor("Upper"))))
            using (JsonDocument source = JsonDocument.Parse(original))
            {
                string Net(JsonDocument document, string type, string name) => Type(document, type).GetProperty("fields").EnumerateArray()
                    .Single(field => field.GetProperty("name").GetString() == name).GetProperty("net").GetRawText();
                Verify.Equal(Net(source, "probe::Base", "shared"), Net(descriptor, "probe::Derived", "shared"), "inherited net block");
                Verify.Equal(Net(source, "probe::Base", "first"), Net(descriptor, "probe::Derived", "first"), "inherited group");
            }

            string generated = Compact(layout.GeneratedText("Upper", "Public/Upper/Value.generated.h"));
            foreach (string expected in new[]
            {
                "{.condition=NetFieldCondition::OwnerOnly,.hasRange=true,.order=1u,.integerMinimum=0xfffffffffffffffdull,.integerSpan=15ull}",
                "{.group=Span<constchar>(\"Team\",4)}",
                "{.split=true}"
            })
            {
                Verify.That(generated.Contains(expected, StringComparison.Ordinal), "generated code missing " + expected + "\n" + generated);
            }

            // 상속 필드의 OnReplicated는 등록이 기반의 함수표에서 물려받는다.
            Verify.That(!generated.Contains("OnReplicatedOf<&::probe::Base::shared>", StringComparison.Ordinal), "inherited handlers come from the base record");

            // descriptor reader: 모르는 조건, 틀린 범위, 클래스 필드의 replicated 없음은 거부한다.
            foreach ((string what, string from, string to) in new[]
            {
                ("unknown condition", "\"OwnerOnly\"", "\"Nobody\""),
                ("half a range", "\"rangeMinimum\": \"-3\"", "\"rangeMinimum\": \"\""),
                ("not replicated", "\"replicated\": true", "\"replicated\": false")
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

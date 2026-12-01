using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// 모듈 모드 시험 중 ROCKS_INTERFACE의 모듈 사이 판정이다(Docs/Design/InterfaceReflection.ko.md IR-D9 — IF1a): import interface가 descriptor
// schema 12의 kind "interface"로 전해져 base interface가 되고, 데이터 base로 쓰면 RMC3305이며, descriptor reader가 모르는 interface
// flag·키를 거부한다.
internal static partial class ModuleMetaTests
{
    private const string InterfaceLower =
        "#pragma once\n#include <Meta/Annotations.h>\n#include <Object/ObjectRefs.h>\n#include <Object/Object.h>\nnamespace probe {\n" +
        "ROCKS_INTERFACE(NativeOnly)\nclass IUse {\nROCKS_GENERATED_BODY()\npublic:\nvirtual void Use() noexcept = 0;\nprotected:\n~IUse() = default;\n};\n}\n";

    private static string InterfaceUpper(string body) =>
        "#pragma once\n#include <Meta/Annotations.h>\n#include <Object/ObjectRefs.h>\n#include <Lower/Parent.h>\nnamespace probe {\n" + body + "}\n";

    private static void RegisterInterfaces(TestSuite suite, Options options, IReadOnlyDictionary<string, string?> environment)
    {
        suite.Add("Meta.InterfacesAcrossModules", async () =>
        {
            using Layout layout = new(options, environment);
            layout.Write("Lower/Public/Lower/Parent.h", InterfaceLower);
            layout.Manifest("Lower", ["probe::IUse"], []);
            ProcessResult lower = await layout.RunModuleAsync("Lower", "Lower/Parent.h", []);
            Verify.Equal(0, lower.ExitCode, "lower module: " + lower.StdErr);
            string original = File.ReadAllText(layout.Descriptor("Lower"));

            // import interface를 base interface로 쓴다.
            layout.Write("Upper/Public/Upper/Value.h", InterfaceUpper(
                "ROCKS_INTERFACE(NativeOnly)\nclass IReuse : public IUse {\nROCKS_GENERATED_BODY()\nprotected:\n~IReuse() = default;\n};\n"));
            layout.Manifest("Upper", ["probe::IReuse"], []);
            ProcessResult upper = await layout.RunModuleAsync("Upper", "Upper/Value.h", ["Lower"]);
            Verify.Equal(0, upper.ExitCode, "upper module: " + upper.StdErr);
            using (JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(layout.Descriptor("Upper"))))
            {
                JsonElement reuse = Type(descriptor, "probe::IReuse");
                Verify.Equal("interface", reuse.GetProperty("kind").GetString(), "interface kind");
                Verify.Equal("probe::IUse", reuse.GetProperty("base").GetString(), "imported base interface");
            }

            // import interface는 클래스의 데이터 base가 될 수 없다(RMC3305 — 구현 base 목록은 IF1b).
            layout.Write("Upper/Public/Upper/Value.h", InterfaceUpper(
                "ROCKS_CLASS()\nclass Derived : public IUse {\nROCKS_GENERATED_BODY()\npublic:\nvoid Use() noexcept override {}\n};\n"));
            layout.Manifest("Upper", ["probe::Derived"], []);
            await Reject(layout.RunModuleAsync("Upper", "Upper/Value.h", ["Lower"]), "RMC3305", "interface");

            // descriptor reader: 모르는 interface flag, interface에 없는 키.
            foreach ((string what, string from, string to) in new[]
            {
                ("unknown flag", "\"NativeOnly\"", "\"Abstract\""),
                ("base not an interface", "\"base\": \"\"", "\"base\": \"probe::Missing\""),
                ("unknown key", "\"kind\": \"interface\",", "\"kind\": \"interface\",\n      \"fields\": [],")
            })
            {
                Verify.That(original.Contains(from, StringComparison.Ordinal), "descriptor fixture changed: " + what);
                string mutated = layout.Generated("Mutated", what.Replace(' ', '_') + ".rocksmeta.json");
                Directory.CreateDirectory(Path.GetDirectoryName(mutated)!);
                File.WriteAllText(mutated, original.Replace(from, to, StringComparison.Ordinal));
                layout.Write("Upper/Public/Upper/Value.h", InterfaceUpper(
                    "ROCKS_INTERFACE()\nstruct IMark {\nROCKS_GENERATED_BODY()\n};\n"));
                await Reject(layout.RunUpperInputsAsync([(layout.Source("Upper/Public/Upper/Value.h"), "Upper/Value.h", false)], imports: [mutated]),
                    "RMC1000", "invalid descriptor");
            }
        });
    }
}

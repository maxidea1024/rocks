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

        // import interface 함수(IF1c — descriptor schema 14 functions): 다른 모듈 interface의 함수를 리플렉션 override로 구현하고, 이름 규칙
        // (RMC3311)을 import 함수로 다시 본다.
        suite.Add("Meta.InterfaceFunctionsAcrossModules", async () =>
        {
            using Layout layout = new(options, environment);
            layout.Write("Lower/Public/Lower/Parent.h", "#pragma once\n#include <Meta/Annotations.h>\n#include <Object/Object.h>\nnamespace probe {\n" +
                "ROCKS_INTERFACE()\nclass IScore {\nROCKS_GENERATED_BODY()\npublic:\nROCKS_FUNCTION() virtual rocks::int32 Score(rocks::int32 bonus) noexcept = 0;\n" +
                "protected:\n~IScore() = default;\n};\n}\n");
            layout.Manifest("Lower", ["probe::IScore"], [], ["probe::IScore::Score"]);
            ProcessResult lower = await layout.RunModuleAsync("Lower", "Lower/Parent.h", []);
            Verify.Equal(0, lower.ExitCode, "lower module: " + lower.StdErr);
            string original = File.ReadAllText(layout.Descriptor("Lower"));

            string UpperSource(string body) =>
                "#pragma once\n#include <Meta/Annotations.h>\n#include <Object/Object.h>\n#include <Lower/Parent.h>\nnamespace probe {\n" + body + "}\n";
            layout.Write("Upper/Public/Upper/Value.h", UpperSource(
                "ROCKS_CLASS()\nclass Impl : public rocks::Object, public IScore {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "ROCKS_FUNCTION() rocks::int32 Score(rocks::int32 bonus) noexcept override { return bonus; }\n};\n"));
            layout.Manifest("Upper", ["probe::Impl"], [], ["probe::Impl::Score"]);
            ProcessResult upper = await layout.RunModuleAsync("Upper", "Upper/Value.h", ["Lower"]);
            Verify.Equal(0, upper.ExitCode, "upper module: " + upper.StdErr);

            // import interface 함수와 같은 이름을 Name으로 바꾼 override는 RMC3311이다.
            layout.Write("Upper/Public/Upper/Value.h", UpperSource(
                "ROCKS_CLASS()\nclass Impl : public rocks::Object, public IScore {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "ROCKS_FUNCTION(Name = \"Renamed\") rocks::int32 Score(rocks::int32 bonus) noexcept override { return bonus; }\n};\n"));
            await Reject(layout.RunModuleAsync("Upper", "Upper/Value.h", ["Lower"]), "RMC3311", "");

            // descriptor schema 14: interface 항목이 functions(이름·ID)를 싣는다.
            using JsonDocument descriptor = JsonDocument.Parse(original);
            JsonElement score = Type(descriptor, "probe::IScore");
            Verify.That(score.GetProperty("functions").EnumerateArray().Select(function => function.GetProperty("name").GetString()).SequenceEqual(["Score"]),
                "interface functions in the descriptor");
        });

        // 다른 모듈의 노출 interface(IF2 — descriptor schema 15 ScriptType): 파생 모듈 클래스의 binding schema `interfaces`에 import interface의
        // Sparks 이름이 실린다.
        suite.Add("Meta.InterfaceSparksAcrossModules", async () =>
        {
            using Layout layout = new(options, environment);
            layout.Write("Lower/Public/Lower/Parent.h", "#pragma once\n#include <Meta/Annotations.h>\n#include <Object/Object.h>\nnamespace probe {\n" +
                "ROCKS_INTERFACE(ScriptType)\nclass IScore {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "ROCKS_FUNCTION(ScriptCallable) virtual rocks::int32 Score(rocks::int32 bonus) noexcept = 0;\nprotected:\n~IScore() = default;\n};\n}\n");
            layout.Manifest("Lower", ["probe::IScore"], [], ["probe::IScore::Score"]);
            ProcessResult lower = await layout.RunModuleAsync("Lower", "Lower/Parent.h", []);
            Verify.Equal(0, lower.ExitCode, "lower module: " + lower.StdErr);
            layout.Write("Upper/Public/Upper/Value.h", "#pragma once\n#include <Meta/Annotations.h>\n#include <Object/Object.h>\n#include <Lower/Parent.h>\n" +
                "namespace probe {\nROCKS_CLASS(ScriptType)\nclass Impl : public rocks::Object, public IScore {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "rocks::int32 Score(rocks::int32 bonus) noexcept override { return bonus; }\n};\n}\n");
            layout.Manifest("Upper", ["probe::Impl"], []);
            ProcessResult upper = await layout.RunModuleAsync("Upper", "Upper/Value.h", ["Lower"]);
            Verify.Equal(0, upper.ExitCode, "upper module: " + upper.StdErr);
            using JsonDocument schema = JsonDocument.Parse(File.ReadAllBytes(layout.BindingSchema("Upper")));
            JsonElement impl = schema.RootElement.GetProperty("types").EnumerateArray().Single(type => type.GetProperty("name").GetString() == "Impl");
            Verify.That(impl.GetProperty("interfaces").EnumerateArray().Select(item => item.GetString()).SequenceEqual(["IScore"]),
                "imported exposed interface");
        });

        // 세 모듈 사슬(IF1b — IR-D9): interface는 Lower, 구현 base 클래스는 Middle, 파생은 Upper가 새 interface를 더한다. 파생 표는 base 표를
        // 앞부분으로 잇고, base가 이미 구현한 interface를 다시 두면 RMC3308, public 클래스의 private interface는 RMC2006, import 구현 표가
        // 어긋나면 RMC1000이다.
        suite.Add("Meta.InterfaceImplementationsAcrossModules", async () =>
        {
            using Layout layout = new(options, environment);
            layout.Write("Lower/Public/Lower/Parent.h", InterfaceLower);
            layout.Manifest("Lower", ["probe::IUse"], []);
            Verify.Equal(0, (await layout.RunModuleAsync("Lower", "Lower/Parent.h", [])).ExitCode, "lower module");
            layout.Write("Middle/Public/Middle/Impl.h", "#pragma once\n#include <Meta/Annotations.h>\n#include <Object/Object.h>\n#include <Lower/Parent.h>\nnamespace probe {\n" +
                "ROCKS_CLASS()\nclass ROCKS_MIDDLE_API Impl : public rocks::Object, public IUse {\nROCKS_GENERATED_BODY()\npublic:\nvoid Use() noexcept override {}\n};\n}\n");
            layout.Manifest("Middle", ["probe::Impl"], []);
            ProcessResult middle = await layout.RunModuleAsync("Middle", "Middle/Impl.h", ["Lower"]);
            Verify.Equal(0, middle.ExitCode, "middle module: " + middle.StdErr);

            string UpperSource(string body) =>
                "#pragma once\n#include <Meta/Annotations.h>\n#include <Object/Object.h>\n#include <Middle/Impl.h>\nnamespace probe {\n" + body + "}\n";
            layout.Write("Upper/Public/Upper/Value.h", UpperSource(
                "ROCKS_INTERFACE()\nstruct ITag {\nROCKS_GENERATED_BODY()\n};\n" +
                "ROCKS_CLASS()\nclass Impl2 : public Impl, public ITag {\nROCKS_GENERATED_BODY()\n};\n"));
            layout.Manifest("Upper", ["probe::ITag", "probe::Impl2"], []);
            ProcessResult upper = await layout.RunModuleAsync("Upper", "Upper/Value.h", ["Lower", "Middle"]);
            Verify.Equal(0, upper.ExitCode, "upper module: " + upper.StdErr);
            using (JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(layout.Descriptor("Upper"))))
            {
                Verify.That(Type(descriptor, "probe::Impl2").GetProperty("interfaces").EnumerateArray().Select(item => item.GetString()).SequenceEqual(["probe::IUse", "probe::ITag"]),
                    "imported base table first");
            }

            // base 클래스(다른 모듈)가 이미 구현한 interface를 다시 둔다(clang 앞단은 -Winaccessible-base로 먼저 거부 — RMC3000, 헤더 파서
            // 앞단은 RMC3308).
            layout.Write("Upper/Public/Upper/Value.h", UpperSource("ROCKS_CLASS()\nclass Impl2 : public Impl, public IUse {\nROCKS_GENERATED_BODY()\n};\n"));
            await Reject(layout.RunModuleAsync("Upper", "Upper/Value.h", ["Lower", "Middle"]), "RMC3000", "ambiguity");

            // public 클래스는 같은 모듈의 private interface를 구현할 수 없다.
            layout.Write("Upper/Private/Upper/Secret.h", "#pragma once\n#include <Meta/Annotations.h>\nnamespace probe {\n" +
                "ROCKS_INTERFACE()\nstruct ISecret {\nROCKS_GENERATED_BODY()\n};\n}\n");
            layout.Write("Upper/Public/Upper/Value.h", "#pragma once\n#include <Meta/Annotations.h>\n#include <Object/Object.h>\n#include <Upper/Secret.h>\nnamespace probe {\n" +
                "ROCKS_CLASS()\nclass Value : public rocks::Object, public ISecret {\nROCKS_GENERATED_BODY()\n};\n}\n");
            layout.Manifest("Upper", ["probe::ISecret"], []);
            await Reject(layout.RunUpperInputsAsync([(layout.Source("Upper/Public/Upper/Value.h"), "Upper/Value.h", false),
                (layout.Source("Upper/Private/Upper/Secret.h"), "Upper/Secret.h", true)]), "RMC2006", "private interface");

            // import 구현 표 거부: interface가 아닌 항목, 같은 항목 두 번, EditorOnly interface를 구현한 EditorOnly 아닌 클래스.
            string middleDescriptor = File.ReadAllText(layout.Descriptor("Middle"));
            string lowerDescriptor = File.ReadAllText(layout.Descriptor("Lower"));
            layout.Write("Upper/Public/Upper/Value.h", "#pragma once\n#include <Meta/Annotations.h>\nnamespace probe {\nROCKS_INTERFACE()\nstruct ITag {\nROCKS_GENERATED_BODY()\n};\n}\n");
            foreach ((string what, string lower, string middleText) in new[]
            {
                ("not an interface", lowerDescriptor, middleDescriptor.Replace("\"probe::IUse\"", "\"probe::Impl\"", StringComparison.Ordinal)),
                ("twice", lowerDescriptor, middleDescriptor.Replace("\"probe::IUse\"", "\"probe::IUse\", \"probe::IUse\"", StringComparison.Ordinal)),
                ("EditorOnly", lowerDescriptor.Replace("\"NativeOnly\"", "\"EditorOnly\", \"NativeOnly\"", StringComparison.Ordinal), middleDescriptor)
            })
            {
                Verify.That(lower != lowerDescriptor || middleText != middleDescriptor, "descriptor fixture changed: " + what);
                string lowerPath = layout.Generated("Mutated", what.Replace(' ', '_') + ".Lower.rocksmeta.json");
                string middlePath = layout.Generated("Mutated", what.Replace(' ', '_') + ".Middle.rocksmeta.json");
                Directory.CreateDirectory(Path.GetDirectoryName(lowerPath)!);
                File.WriteAllText(lowerPath, lower);
                File.WriteAllText(middlePath, middleText);
                await Reject(layout.RunUpperInputsAsync([(layout.Source("Upper/Public/Upper/Value.h"), "Upper/Value.h", false)], imports: [lowerPath, middlePath]),
                    "RMC1000", "invalid descriptor");
            }
        });
    }
}

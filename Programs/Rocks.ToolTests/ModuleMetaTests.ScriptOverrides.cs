using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// 모듈 모드 시험 중 Sparks 재정의 가능 C++ 함수의 모듈 사이 판정이다(Docs/Design/ScriptRuntime/40-EI10-Plan.ko.md 33.6절 a-D2·33.7절): 기반 모듈의
// 재정의 가능 함수는 descriptor schema 21의 flag(ScriptOverridable·ScriptAbstract)로 전해지고(왕복), 파생 모듈 클래스는 물려받은 함수로 대리
// ScriptProxy<X>를 만들며(생성 소스는 --verify-sources로 컴파일된다), 파생 모듈의 C++ 재구현은 같은 모듈 규칙(RMC2716·RMC2717)을 따른다.
internal static partial class ModuleMetaTests
{
    // 재정의 가능 Ping과 순수 가상 Signal을 가진 확장 기반(Abstract)과, 확장을 끊고 Signal을 C++로 구현한 Mid다(Mid는 대리가 없어 메타
    // RMC2716 대상이 아니다).
    private const string OverrideLower =
        "#pragma once\n#include <Meta/Annotations.h>\n#include <Object/ObjectRefs.h>\n#include <Object/Object.h>\n#include <Core/Result.h>\nnamespace probe {\n" +
        "ROCKS_CLASS(Abstract, ScriptExtensible)\nclass ROCKS_LOWER_API Base : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\n" +
        "ROCKS_FUNCTION(ScriptOverridable) virtual void Ping(rocks::int32 value) noexcept;\n" +
        "ROCKS_FUNCTION(ScriptOverridable) virtual rocks::Result<rocks::int32> Signal() const noexcept = 0;\nprotected:\nBase() noexcept = default;\n};\n" +
        "ROCKS_CLASS(NotScriptExtensible)\nclass ROCKS_LOWER_API Mid : public Base {\nROCKS_GENERATED_BODY()\npublic:\n" +
        "rocks::Result<rocks::int32> Signal() const noexcept override;\n};\n}\n";

    // Upper의 Abstract 파생 Derived(Base 파생 — members)와 그 파생 Leaf(leaf)를 둔 원본이다.
    private static string OverrideUpper(string members, string leaf = "") =>
        "#pragma once\n#include <Meta/Annotations.h>\n#include <Object/ObjectRefs.h>\n#include <Lower/Parent.h>\nnamespace probe {\n" +
        "ROCKS_CLASS(Abstract)\nclass Derived : public Base {\nROCKS_GENERATED_BODY()\npublic:\n" + members + "\n};\n" +
        "ROCKS_CLASS(Abstract)\nclass Leaf : public Derived {\nROCKS_GENERATED_BODY()\npublic:\n" + leaf + "\n};\n}\n";

    private static void RegisterScriptOverrides(TestSuite suite, Options options, IReadOnlyDictionary<string, string?> environment)
    {
        suite.Add("Meta.ScriptOverridablesAcrossModules", async () =>
        {
            using Layout layout = new(options, environment);
            layout.Write("Lower/Public/Lower/Parent.h", OverrideLower);
            layout.Manifest("Lower", ["probe::Base", "probe::Mid"], [], ["probe::Base::Ping", "probe::Base::Signal"]);
            ProcessResult lower = await layout.RunModuleAsync("Lower", "Lower/Parent.h", []);
            Verify.Equal(0, lower.ExitCode, "lower module: " + lower.StdErr);
            using (JsonDocument descriptor = JsonDocument.Parse(File.ReadAllText(layout.Descriptor("Lower"))))
            {
                JsonElement[] functions = [.. Type(descriptor, "probe::Base").GetProperty("functions").EnumerateArray()];
                Verify.That(functions[0].GetProperty("flags").EnumerateArray().Select(flag => flag.GetString()).SequenceEqual(["ScriptOverridable"]), "Ping flags");
                Verify.That(functions[1].GetProperty("flags").EnumerateArray().Select(flag => flag.GetString())
                    .SequenceEqual(["Const", "ReturnsResult", "ScriptOverridable", "ScriptAbstract"]), "Signal flags");
            }

            // 파생 모듈 클래스는 import한 재정의 가능 함수로 대리를 만들고 C++ 재구현(override)을 받는다. 생성 소스가 컴파일된다.
            layout.Write("Upper/Public/Upper/Value.h", OverrideUpper("ROCKS_FUNCTION() void Aim() noexcept {}", "void Ping(rocks::int32 value) noexcept override;"));
            layout.Manifest("Upper", ["probe::Derived"], [], ["probe::Derived::Aim"]);
            ProcessResult upper = await layout.RunModuleAsync("Upper", "Upper/Value.h", ["Lower"]);
            Verify.Equal(0, upper.ExitCode, "upper module: " + upper.StdErr);
            string value = Compact(layout.GeneratedText("Upper", "Public/Upper/Value.generated.h"));
            foreach (string proxied in new[] { "Derived", "Leaf" })
            {
                Verify.That(value.Contains(Compact($"class ScriptProxy<::probe::{proxied}> final"), StringComparison.Ordinal), "proxy for " + proxied);
            }

            // 파생 모듈의 final 재구현·순수 함수의 C++ 구현·가리기는 같은 모듈 규칙이다.
            foreach ((string code, string member, string reason) in new[]
            {
                ("RMC2716", "void Ping(rocks::int32 value) noexcept override final;", "as final"),
                ("RMC2716", "rocks::Result<rocks::int32> Signal() const noexcept override;", "implements the pure ScriptOverridable function probe::Base::Signal"),
                ("RMC2717", "void Ping(rocks::int32 value) noexcept;", "redeclares or hides the ScriptOverridable function probe::Base::Ping without override")
            })
            {
                layout.Write("Upper/Public/Upper/Value.h", OverrideUpper("", member));
                await Reject(layout.RunModuleAsync("Upper", "Upper/Value.h", ["Lower"]), code, reason);
            }

            // 다른 모듈의 중간 클래스(Mid)가 순수 F를 C++로 구현하면 대리가 그 구현을 덮지 않게 생성 static_assert가 거부한다(RMC2716).
            layout.Write("Upper/Public/Upper/Value.h",
                "#pragma once\n#include <Meta/Annotations.h>\n#include <Object/ObjectRefs.h>\n#include <Lower/Parent.h>\nnamespace probe {\n" +
                "ROCKS_CLASS(ScriptExtensible)\nclass Value : public Mid {\nROCKS_GENERATED_BODY()\n};\n}\n");
            await Reject(layout.RunModuleAsync("Upper", "Upper/Value.h", ["Lower"]), "RMC2716",
                "implements the pure ScriptOverridable function probe::Base::Signal in C++");
        });
    }
}

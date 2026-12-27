using System.Text.Json.Nodes;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// 모듈 모드 시험 중 RPC다(Docs/Design/GameNetworking 8.10절): 기반 모듈의 RPC가 descriptor의 함수 net 칸으로 전해져 클래스의 RPC 수에 들고, 파생 모듈의
// 자기 RPC만 다시 생성된다. reader는 원본 선언이 받지 않을 net 칸을 거부한다.
internal static partial class ModuleMetaTests
{
    private const int MostRpcs = 256;

    // count개의 Server RPC와 보내는 함수를 선언한다. 이름은 prefix에 번호를 붙인다.
    private static string RpcLines(string type, string prefix, int count) => string.Concat(Enumerable.Range(0, count).Select(index =>
        $"ROCKS_FUNCTION(Rpc = \"Server\", Reliable) void {prefix}{index}() noexcept {{}}\nROCKS_RPC_SENDER(Send{prefix}{index}, {type}::{prefix}{index})\n"));

    private static void RegisterRpcs(TestSuite suite, Options options, IReadOnlyDictionary<string, string?> environment)
    {
        suite.Add("Meta.RpcAcrossModules", async () =>
        {
            using Layout layout = new(options, environment);
            string[] lowerNames = [.. Enumerable.Range(0, MostRpcs - 2).Select(index => $"probe::Base::Call{index}"), "probe::Base::Turn"];
            layout.Write("Lower/Public/Lower/Parent.h",
                "#pragma once\n#include <Meta/Annotations.h>\n#include <Object/ObjectRefs.h>\n#include <Object/Object.h>\nnamespace probe {\n" +
                "ROCKS_CLASS()\nclass ROCKS_LOWER_API Base : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\n" + RpcLines("Base", "Call", MostRpcs - 2) +
                "ROCKS_FUNCTION(Rpc = \"Server\", Unreliable, NetRateLimit = 5, NetBurst = 3, Validate = \"CanTurn\") void Turn(ROCKS_PARAMETER(NetRange = \"0..7\") rocks::int32 way) noexcept;\n" +
                "ROCKS_RPC_SENDER(SendTurn, Base::Turn)\nbool CanTurn(rocks::int32 way) const noexcept;\n};\n}\n");
            layout.Manifest("Lower", ["probe::Base"], [], lowerNames);
            ProcessResult lower = await layout.RunModuleAsync("Lower", "Lower/Parent.h", []);
            Verify.Equal(0, lower.ExitCode, "lower module: " + lower.StdErr);
            string original = File.ReadAllText(layout.Descriptor("Lower"));

            void WriteUpper(int count) => layout.Write("Upper/Public/Upper/Value.h",
                "#pragma once\n#include <Meta/Annotations.h>\n#include <Object/ObjectRefs.h>\n#include <Lower/Parent.h>\nnamespace probe {\n" +
                "ROCKS_CLASS()\nclass Derived : public Base {\nROCKS_GENERATED_BODY()\npublic:\n" + RpcLines("Derived", "More", count) + "};\n}\n");
            layout.Manifest("Upper", ["probe::Derived"], [], ["probe::Derived::More0", "probe::Derived::More1"]);
            WriteUpper(1);
            ProcessResult upper = await layout.RunModuleAsync("Upper", "Upper/Value.h", ["Lower"]);
            Verify.Equal(0, upper.ExitCode, "upper module at the limit: " + upper.StdErr);
            string generated = Compact(layout.GeneratedText("Upper", "Public/Upper/Value.generated.h"));
            Verify.That(generated.Contains("rocksFunctionNet_More0{", StringComparison.Ordinal) && !generated.Contains("rocksFunctionNet_Turn", StringComparison.Ordinal),
                "only the own RPC is generated:\n" + generated);

            // 상속한 것까지 257개다.
            WriteUpper(2);
            await Reject(layout.RunModuleAsync("Upper", "Upper/Value.h", ["Lower"]), "RMC3516", "257 RPC");

            WriteUpper(1);
            foreach ((string what, Action<JsonObject> change) in new (string, Action<JsonObject>)[]
            {
                ("unknown target", function => function["net"]!["target"] = "Everyone"),
                ("wrong pair", function => function["net"]!["target"] = "OwnerClient"),
                ("burst without rate", function => function["net"]!["rateLimit"] = ""),
                ("negative rate", function => function["net"]!["rateLimit"] = "-1"),
                ("missing cell", function => function["net"]!.AsObject().Remove("reliable")),
                ("unknown cell", function => function["net"]!["order"] = 1),
                ("parameter without RPC", function => function["net"] = null),
                ("static RPC", function => function["flags"]!.AsArray().Add("Static"))
            })
            {
                string mutated = layout.Generated("Mutated", what.Replace(' ', '_') + ".rocksmeta.json");
                Directory.CreateDirectory(Path.GetDirectoryName(mutated)!);
                File.WriteAllText(mutated, MutateType(original, "probe::Base", type =>
                    change(type["functions"]!.AsArray().Select(node => node!.AsObject()).Single(node => (string?)node["name"] == "Turn"))));
                await Reject(layout.RunUpperInputsAsync([(layout.Source("Upper/Public/Upper/Value.h"), "Upper/Value.h", false)], imports: [mutated]),
                    "RMC1000", "invalid descriptor");
            }
        });
    }
}

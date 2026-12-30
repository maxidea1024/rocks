using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// meta 시험 중 RPC다(ROCKS_FUNCTION(Rpc = …)·ROCKS_PARAMETER·ROCKS_RPC_SENDER — Docs/Design/GameNetworking 8.10절): 생성 schema의
// FunctionNetMeta와 매개변수의 FieldNetMeta, 보내는 함수의 정의, 검증 thunk, descriptor의 net 칸, 거부 사례(RMC3510–3516).
internal static partial class MetaTests
{
    private const string RpcPreamble = "#include <Meta/Annotations.h>\n#include <Object/ObjectRefs.h>\n#include <Object/Object.h>\n#include <Core/Containers/Array.h>\n" +
        "#include <Core/Text/String.h>\n#include <Core/Text/StringView.h>\n#include <Core/Math/Vector3.h>\n#include <Object/NetContainers.h>\nnamespace probe {\n";

    private const string RpcOpen = "ROCKS_CLASS()\nclass Value : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\n";

    private static string RpcValue(string members, string extra = "") => RpcPreamble + extra + RpcOpen + members + "\n};\n}\n";

    // specifiers를 붙인 인자 없는 RPC Blink와 그 보내는 함수다.
    private static string RpcBlink(string specifiers, string more = "") =>
        RpcValue($"ROCKS_FUNCTION({specifiers}) void Blink() noexcept {{}}\nROCKS_RPC_SENDER(SendBlink, Value::Blink)\n" + more);

    // 매개변수 하나를 받는 Server RPC Blink다.
    private static string RpcArgument(string parameter, string extra = "") =>
        RpcValue($"ROCKS_FUNCTION(Rpc = \"Server\", Reliable) void Blink({parameter}) noexcept;\nROCKS_RPC_SENDER(SendBlink, Value::Blink)", extra);

    private static void RegisterRpcs(MetaContext context)
    {
        var (suite, options, actualEnvironment, generator, compiler) = context;
        suite.Add("Meta.Rpc", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(RpcValue(
                "ROCKS_FUNCTION(Rpc = \"Server\", Reliable, NetRateLimit = 2.5, NetBurst = 9, Validate = \"CanAim\")\n" +
                "void Aim(ROCKS_PARAMETER(NetMaxElementBytes = 16, NetMaxCount = 3) const rocks::Array<rocks::String>& tags, ROCKS_PARAMETER(NetRange = \"0..9\") rocks::int32 slot,\n" +
                "    rocks::StringView note, rocks::WeakObjectRef<Value> target) noexcept;\n" +
                "ROCKS_RPC_SENDER(SendAim, Value::Aim)\n" +
                "ROCKS_FUNCTION() void Plain(rocks::int32 count) noexcept;\n" +
                "bool CanAim(const rocks::Array<rocks::String>&, rocks::int32, rocks::StringView, rocks::WeakObjectRef<Value>) const noexcept;\n" +
                "protected:\nROCKS_FUNCTION(Rpc = \"AllClients\", Unreliable, SkipOwner) void Boom(const rocks::String& text) noexcept;\n" +
                "public:\nROCKS_RPC_SENDER(SendBoom, probe::Value::Boom)\n" +
                "private:\nROCKS_FUNCTION(Rpc = \"OwnerClient\", Reliable) void Blink() noexcept {}\nROCKS_RPC_SENDER(SendBlink, Value::Blink)").Replace(
                    "\n};\n}\n", "\n};\nROCKS_CLASS()\nclass Child : public Value {\nROCKS_GENERATED_BODY()\npublic:\n" +
                    "ROCKS_FUNCTION(Rpc = \"Server\", Unreliable) void Extra(rocks::ObjectHandle who) noexcept;\nROCKS_RPC_SENDER(SendExtra, Child::Extra)\n};\n}\n", StringComparison.Ordinal));
            using (JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(probe.Descriptor)))
            {
                JsonElement Function(string type, string name) => DescriptorType(descriptor, type).GetProperty("functions").EnumerateArray()
                    .Single(function => function.GetProperty("name").GetString() == name);
                JsonElement net = Function("probe::Value", "Aim").GetProperty("net");
                Verify.Equal("Server", net.GetProperty("target").GetString(), "target");
                Verify.That(net.GetProperty("reliable").GetBoolean(), "reliable");
                Verify.Equal("2.5", net.GetProperty("rateLimit").GetString(), "rate token");
                Verify.Equal(9u, net.GetProperty("burst").GetUInt32(), "burst");
                Verify.Equal("CanAim", net.GetProperty("validate").GetString(), "validate");
                Verify.That(Function("probe::Value", "Boom").GetProperty("net").GetProperty("skipOwner").GetBoolean(), "skipOwner");
                Verify.Equal(JsonValueKind.Null, Function("probe::Value", "Plain").GetProperty("net").ValueKind, "a plain function has no net block");
                JsonElement[] parameters = [.. Function("probe::Value", "Aim").GetProperty("parameters").EnumerateArray()];
                Verify.Equal("0", parameters[1].GetProperty("net").GetProperty("rangeMinimum").GetString(), "parameter range");
                Verify.Equal(JsonValueKind.Null, parameters[2].GetProperty("net").ValueKind, "a plain parameter has no net block");
            }

            string generated = Compact(probe.GeneratedText());
            foreach (string expected in new[]
            {
                "FunctionNetMetarocksFunctionNet_Aim{.target=RpcTarget::Server,.reliable=true,.rateLimit=2.5,.burst=9u};",
                "FunctionNetMetarocksFunctionNet_Boom{.target=RpcTarget::AllClients,.skipOwner=true};",
                "FunctionNetMetarocksFunctionNet_Blink{.target=RpcTarget::OwnerClient,.reliable=true};",
                "FieldNetMetarocksParameterNet_0_Aim{.maxCount=3u,.maxElementBytes=16u};",
                "FieldNetMetarocksParameterNet_1_Aim{.hasRange=true,.integerSpan=9ull};",
                ",&rocksParameterNet_1_Aim}",
                ",&rocksFunctionNet_Aim}",
                "::rocks::StringView(\"probe::Value::SendAim\",21)",
                // 로컬이면 받은 인자를 그대로 넘기고, 원격이면 문자열 view만 옮긴다.
                "if(send.Route()==::rocks::RpcRoute::Local){this->Aim(p0,p1,p2,p3);}elseif(send.Route()==::rocks::RpcRoute::Remote){",
                "::rocks::Stringtext2(send.TextAllocator());if(!send.CopyText(text2,p2)){return;}",
                "{::rocks::platform::AddressOf(p0),::rocks::platform::AddressOf(p1),::rocks::platform::AddressOf(text2),::rocks::platform::AddressOf(p3)};",
                "send.Submit({});",
                "RocksValidate_Aim("
            })
            {
                Verify.That(generated.Contains(expected, StringComparison.Ordinal), "generated code missing " + expected + "\n" + generated);
            }

            Verify.That(!generated.Contains("RocksValidate_Boom", StringComparison.Ordinal) && !generated.Contains("rocksFunctionNet_Plain", StringComparison.Ordinal),
                "only what was asked for is generated");
            ProcessResult compiled = await probe.CompileGeneratedAsync();
            Verify.Equal(0, compiled.ExitCode, "generated code compiles: " + compiled.StdOut + compiled.StdErr);

            // 이 모듈을 쓰는 모듈은 descriptor로 읽는다.
            (_, List<Rocks.MetaCompiler.ClassModel> types) = Rocks.MetaCompiler.ModuleDescriptor.Read(probe.Descriptor);
            Rocks.MetaCompiler.FunctionModel aim = types.Single(type => type.Name == "probe::Value").Functions.Single(function => function.Name == "Aim");
            Verify.That(aim.Spec.Rpc is { Target: "Server", Reliable: true, RateLimit: "2.5", Burst: 9, Validate: "CanAim" }, "the RPC survives the descriptor");
            Verify.That(!aim.Parameters[0].Spec.Net.IsEmpty && aim.Parameters[2].Spec.Net.IsEmpty, "parameter specifiers survive the descriptor");
        });

        AddRejectGroup(context, "Meta.RpcValues", [
            RpcBlink("Rpc = \"Everyone\", Reliable"),
            RpcBlink("Rpc = \"\", Reliable"),
            RpcBlink("Rpc = \"Server\", Reliable, NetRateLimit = 0"),
            RpcBlink("Rpc = \"Server\", Reliable, NetRateLimit = -3"),
            RpcBlink("Rpc = \"Server\", Reliable, NetRateLimit = 5, NetBurst = 0"),
            RpcBlink("Rpc = \"Server\", Reliable, NetRateLimit = 5, NetBurst = 1.5"),
            RpcBlink("Rpc = \"Server\", Reliable, NetRateLimit = 5, NetBurst = 65536"),
            RpcBlink("Rpc = \"Server\", Reliable, Validate = \"Can Blink\"")],
            "RMC3510", "");
        AddRejectGroup(context, "Meta.RpcPairs", [
            RpcBlink("Reliable"),
            RpcBlink("Unreliable"),
            RpcBlink("SkipOwner"),
            RpcBlink("NetRateLimit = 5"),
            RpcBlink("Validate = \"CanBlink\""),
            RpcBlink("Rpc = \"Server\""),
            RpcBlink("Rpc = \"Server\", Reliable, Unreliable"),
            RpcBlink("Rpc = \"Server\", Reliable, SkipOwner"),
            RpcBlink("Rpc = \"OwnerClient\", Reliable, SkipOwner"),
            RpcBlink("Rpc = \"OwnerClient\", Reliable, NetRateLimit = 5"),
            RpcBlink("Rpc = \"AllClients\", Reliable, Validate = \"CanBlink\""),
            RpcBlink("Rpc = \"Server\", Reliable, NetBurst = 5")],
            "RMC3511", "");
        AddRejectGroup(context, "Meta.RpcShape", [
            RpcValue("ROCKS_FUNCTION(Rpc = \"Server\", Reliable) static void Blink() noexcept {}"),
            RpcValue("ROCKS_FUNCTION(Rpc = \"Server\", Reliable) void Blink() const noexcept {}"),
            RpcValue("ROCKS_FUNCTION(Rpc = \"Server\", Reliable) rocks::int32 Blink() noexcept { return 0; }"),
            RpcValue("ROCKS_FUNCTION(Rpc = \"Server\", Reliable) rocks::Result<void> Blink() noexcept { return rocks::Result<void>::Success(); }"),
            RpcBlink("Rpc = \"Server\", Reliable, ScriptCallable"),
            RpcBlink("Rpc = \"Server\", Reliable, EditorOnly"),
            RpcBlink("Rpc = \"Server\", Reliable, EditorButton"),
            RpcBlink("Rpc = \"Server\", Reliable, Cheat, Help = \"blink\"")],
            "RMC3512", "");
        AddRejectGroup(context, "Meta.RpcParameters", [
            RpcArgument("const rocks::NetArray<rocks::int32>& values"),
            RpcArgument("ROCKS_PARAMETER(NetRange = \"0..5\") const rocks::String& text"),
            RpcArgument("ROCKS_PARAMETER(NetRange = \"0..500\") rocks::uint8 small"),
            RpcArgument("ROCKS_PARAMETER() rocks::int32 value"),
            RpcValue("ROCKS_FUNCTION() void Plain(ROCKS_PARAMETER(NetRange = \"0..5\") rocks::int32 count) noexcept;")],
            "RMC3513", "");
        AddRejectGroup(context, "Meta.RpcParameterSpecifiers", [
            RpcArgument("ROCKS_PARAMETER(Replicated) rocks::int32 value"),
            RpcArgument("ROCKS_PARAMETER(NetGroup = \"Team\") rocks::int32 value"),
            RpcArgument("ROCKS_PARAMETER(Unknown) rocks::int32 value")],
            "RMC2000", "");
        AddRejectGroup(context, "Meta.RpcSenders", [
            // 없음, 둘, RPC가 아닌 함수, 모르는 함수, 다른 클래스의 함수.
            RpcValue("ROCKS_FUNCTION(Rpc = \"Server\", Reliable) void Blink() noexcept {}"),
            RpcBlink("Rpc = \"Server\", Reliable", "ROCKS_RPC_SENDER(AlsoBlink, Value::Blink)"),
            RpcValue("ROCKS_FUNCTION() void Plain() noexcept {}\nROCKS_RPC_SENDER(SendPlain, Value::Plain)"),
            RpcValue("void Hidden() noexcept {}\nROCKS_RPC_SENDER(SendHidden, Value::Hidden)"),
            RpcValue("ROCKS_RPC_SENDER(SendOther, Other::Blink)", "class Other {\npublic:\nvoid Blink() noexcept {}\n};\n")],
            "RMC3514", "");
        AddRejectGroup(context, "Meta.RpcValidators", [
            RpcBlink("Rpc = \"Server\", Reliable, Validate = \"CanBlink\""),
            RpcBlink("Rpc = \"Server\", Reliable, Validate = \"CanBlink\"", "bool CanBlink() const noexcept { return true; }\nbool CanBlink(rocks::int32) const noexcept { return true; }")],
            "RMC3515", "");
        // 검증 함수의 모양은 생성 코드의 static_assert가 본다.
        suite.Add("Meta.RpcValidatorShape", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            foreach (string declaration in new[]
            {
                "bool CanBlink() noexcept { return true; }",
                "bool CanBlink() const { return true; }",
                "bool CanBlink(rocks::int32) const noexcept { return true; }",
                "rocks::int32 CanBlink() const noexcept { return 1; }"
            })
            {
                await probe.RejectAsync(RpcBlink("Rpc = \"Server\", Reliable, Validate = \"CanBlink\"", declaration), "RMC3000", "RMC3515");
            }
        });
    }
}

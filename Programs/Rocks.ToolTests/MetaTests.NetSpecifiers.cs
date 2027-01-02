using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// meta 시험 중 복제 지정자다(ROCKS_PROPERTY(Replicated, Net…) — Docs/Design/GameNetworking 6.2·6.16절): 생성 schema의 FieldNetMeta와 함수표 칸,
// descriptor의 net 칸, 생성 코드 컴파일, 거부 사례(RMC3500–3508).
internal static partial class MetaTests
{
    private const string NetPreamble = "#include <Meta/Annotations.h>\n#include <Object/ObjectRefs.h>\n#include <Object/Object.h>\n#include <Object/Event.h>\n" +
        "#include <Object/InstancedStruct.h>\n#include <Core/Containers/Array.h>\n#include <Core/Containers/OrderedMap.h>\n#include <Core/Text/String.h>\n#include <Core/Math/Vector3.h>\nnamespace probe {\n";

    // 복제 멤버를 둔 클래스 Value의 원본이다.
    private static string NetValue(string members, string extra = "") =>
        NetPreamble + extra + "ROCKS_CLASS()\nclass Value : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\n" + members + "\n};\n}\n";

    private static string NetStruct(string members) =>
        NetPreamble + "ROCKS_STRUCT()\nstruct Leaf {\nROCKS_GENERATED_BODY()\n" + members + "\n};\n}\n";

    private static string NetNumber(string specifiers, string type = "rocks::int32") =>
        NetValue($"ROCKS_PROPERTY({specifiers}) {type} value = 0;");

    private static void RegisterNetSpecifiers(MetaContext context)
    {
        var (suite, options, actualEnvironment, generator, compiler) = context;
        suite.Add("Meta.NetSpecifiers", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(NetPreamble +
                "ROCKS_STRUCT()\nstruct Leaf {\nROCKS_GENERATED_BODY()\nROCKS_PROPERTY(NetRange = \"-5..5\") rocks::int8 low = 0;\nROCKS_PROPERTY() rocks::int32 plain = 0;\n};\n" +
                "ROCKS_CLASS()\nclass Value : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "explicit Value(rocks::Allocator& allocator) noexcept : items(allocator), names(allocator) {}\n" +
                "ROCKS_PROPERTY(Replicated, OnReplicated = \"OnZeta\", NetRange = \"-9223372036854775808..9223372036854775807\") rocks::int64 zeta = 0;\n" +
                "ROCKS_PROPERTY() rocks::int32 local = 0;\n" +
                "ROCKS_PROPERTY(Replicated, NetCondition = \"OwnerOnly\", NetGroup = \"Team\", NetRange = \"0..1\", NetPrecision = 0.25) float alpha = 0;\n" +
                "ROCKS_PROPERTY(Replicated, OnReplicated = \"OnItems\", NetMaxCount = 5) rocks::Array<rocks::int32> items;\n" +
                "ROCKS_PROPERTY(Replicated, NetSplit) Leaf leaf;\n" +
                "ROCKS_PROPERTY(Replicated, Predicted, Transient) bool jump = false;\n" +
                "ROCKS_PROPERTY(Replicated, NetMaxCount = 6, NetMaxElementBytes = 32) rocks::OrderedMap<rocks::String, rocks::int32> names;\n" +
                "ROCKS_SETTER(SetZeta, zeta)\nROCKS_SETTER(SetLocal, local)\nROCKS_PROPERTY(Replicated, Notify) rocks::int32 gold = 0;\nROCKS_SETTER(SetGold, gold)\n" +
                "ROCKS_PROPERTY(Replicated, NetDelta) Leaf position;\n" +
                "ROCKS_PROPERTY(Replicated, NetAtViewTime) bool firing = false;\n" +
                "private:\nvoid OnZeta(rocks::int64) noexcept {}\nvoid OnItems(const rocks::Array<rocks::int32>&) noexcept {}\n};\n" +
                "ROCKS_CLASS()\nclass Child : public Value {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "explicit Child(rocks::Allocator& allocator) noexcept : Value(allocator) {}\n" +
                "ROCKS_PROPERTY(Replicated, OnReplicated = \"OnExtra\") rocks::int32 extra = 0;\nvoid OnExtra() noexcept {}\n};\n}\n");
            using (JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(probe.Descriptor)))
            {
                JsonElement Net(string type, string name) => DescriptorType(descriptor, type).GetProperty("fields").EnumerateArray()
                    .Single(field => field.GetProperty("name").GetString() == name).GetProperty("net");
                Verify.Equal(JsonValueKind.Null, Net("probe::Value", "local").ValueKind, "plain field has no net block");
                Verify.Equal(JsonValueKind.Null, Net("probe::Leaf", "plain").ValueKind, "plain member has no net block");
                Verify.That(!Net("probe::Leaf", "low").GetProperty("replicated").GetBoolean(), "a member is not replicated on its own");
                // 순서는 복제 필드만 선언 순서로 센다.
                Verify.Equal(0u, Net("probe::Value", "zeta").GetProperty("order").GetUInt32(), "zeta order");
                Verify.Equal(1u, Net("probe::Value", "alpha").GetProperty("order").GetUInt32(), "alpha order");
                Verify.Equal(4u, Net("probe::Value", "jump").GetProperty("order").GetUInt32(), "jump order");
                Verify.Equal(4u, Net("probe::Child", "jump").GetProperty("order").GetUInt32(), "inherited order");
                Verify.Equal(0u, Net("probe::Child", "extra").GetProperty("order").GetUInt32(), "own order starts at zero");
                Verify.Equal("0.25", Net("probe::Value", "alpha").GetProperty("precision").GetString(), "precision token");
            }

            string generated = Compact(probe.GeneratedText());
            foreach (string expected in new[]
            {
                "{.hasRange=true,.integerMinimum=0x8000000000000000ull,.integerSpan=18446744073709551615ull}",
                ".condition=NetFieldCondition::OwnerOnly,.hasRange=true,.order=1u,.group=Span<constchar>(\"Team\",4),.realMinimum=0.0,.realMaximum=1.0,.precision=0.25}",
                ".order=2u,.maxCount=5u}",
                ".split=true,.order=3u}",
                ".predicted=true,.order=4u}",
                ".delta=true,.order=7u}",
                ".atViewTime=true,.order=8u}",
                "detail::ContainerOpsOf<decltype(::probe::Value::items)>()",
                "OnReplicatedOf<&::probe::Value::zeta>()",
                ".order=5u,.maxCount=6u,.maxElementBytes=32u}",
                "staticconstevalGuidNetId()noexcept{ifconstexpr(::rocks::detail::SameMemberV<Member,&::probe::Value::zeta>)",
                "Access::templateMarkNet<&::probe::Value::zeta>(object);"
            })
            {
                Verify.That(generated.Contains(expected, StringComparison.Ordinal), "generated code missing " + expected + "\n" + generated);
            }

            // 복제하지 않는 필드의 setter는 표시하지 않고, Notify 필드는 통지가 표시한다.
            Verify.That(!generated.Contains("MarkNet<&::probe::Value::local>", StringComparison.Ordinal), "a plain setter does not mark");
            Verify.That(!generated.Contains("MarkNet<&::probe::Value::gold>", StringComparison.Ordinal), "a notifying setter marks through the notification");

            ProcessResult compiled = await probe.CompileGeneratedAsync();
            Verify.Equal(0, compiled.ExitCode, "generated code compiles: " + compiled.StdOut + compiled.StdErr);
        });

        // 강한 참조는 Registry를 거쳐 쓴다. 복제 필드만 쓰기 함수를 단다.
        suite.Add("Meta.NetStrongReferences", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(NetPreamble +
                "ROCKS_CLASS()\nclass Value : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\n" +
                "ROCKS_PROPERTY(Replicated) rocks::ObjectRef<rocks::Object> target;\n" +
                "ROCKS_PROPERTY(Replicated, OnReplicated = \"OnTold\") rocks::ObjectRef<rocks::Object> strong;\n" +
                "ROCKS_PROPERTY() rocks::ObjectRef<rocks::Object> local;\n" +
                "ROCKS_PROPERTY(Replicated) rocks::WeakObjectRef<rocks::Object> link;\n" +
                "void OnTold() noexcept {}\n};\n}\n");

            string generated = Compact(probe.GeneratedText());
            foreach (string expected in new[]
            {
                ",nullptr,nullptr,nullptr,nullptr,nullptr,detail::ReferenceAssignOf<decltype(::probe::Value::target)>()",
                ",nullptr,nullptr,nullptr,nullptr,GeneratedType<::probe::Value>::templateOnReplicatedOf<&::probe::Value::strong>(),detail::ReferenceAssignOf<decltype(::probe::Value::strong)>()"
            })
            {
                Verify.That(generated.Contains(expected, StringComparison.Ordinal), "generated code missing " + expected + "\n" + generated);
            }

            foreach (string name in new[] { "local", "link" })
            {
                Verify.That(!generated.Contains("ReferenceAssignOf<decltype(::probe::Value::" + name + ")>", StringComparison.Ordinal), name + " has no reference writer");
            }

            ProcessResult compiled = await probe.CompileGeneratedAsync();
            Verify.Equal(0, compiled.ExitCode, "generated code compiles: " + compiled.StdOut + compiled.StdErr);
        });

        // 자기 방식이 있는 수학 타입의 지정자다. 미러와 필드를 한 모듈에 둔다.
        const string Vec3Field = " rocks::Vec3 aim;\n};\n}\n";
        const string Vec3Class = "ROCKS_CLASS()\nclass Value : public rocks::Object {\nROCKS_GENERATED_BODY()\npublic:\n";
        suite.Add("Meta.NetMathSpecifiers", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler, BindsModule);
            foreach (string accepted in new[]
            {
                "Replicated", "Replicated, NetPrecision = 0.01", "Replicated, NetQuantize = \"Full\"",
                "Replicated, NetQuantize = \"Direction\"", "Replicated, NetQuantize = \"Direction\", NetBits = 4", "Replicated, NetQuantize = \"Scale\""
            })
            {
                await probe.GenerateAsync(BindsPreamble + BindsVec3 + Vec3Class + "ROCKS_PROPERTY(" + accepted + ")" + Vec3Field);
            }

            foreach (string rejected in new[]
            {
                "Replicated, NetRange = \"0..1\", NetPrecision = 0.1", "Replicated, NetBits = 8", "Replicated, NetQuantize = \"Full\", NetBits = 8",
                "Replicated, NetQuantize = \"Direction\", NetPrecision = 0.1", "Replicated, NetMaxCount = 3",
                "Replicated, NetQuantize = \"Scale\", NetPrecision = 0.1", "Replicated, NetQuantize = \"Scale\", NetBits = 8"
            })
            {
                await probe.RejectAsync(BindsPreamble + BindsVec3 + Vec3Class + "ROCKS_PROPERTY(" + rejected + ")" + Vec3Field, "RMC3502", "Net");
            }

            await probe.RejectAsync(BindsPreamble + BindsVec3 + Vec3Class + "ROCKS_PROPERTY(Replicated, NetSplit)" + Vec3Field, "RMC3503", "NetSplit");
            await probe.RejectAsync(BindsPreamble + BindsVec3 + Vec3Class + "ROCKS_PROPERTY(Replicated, NetDelta)" + Vec3Field, "RMC3503", "NetDelta");
        });

        // 값(RMC3500).
        AddRejectGroup(context, "Meta.NetSpecifierValues", [
            NetNumber("Replicated, NetCondition = \"Owner\""),
            NetNumber("Replicated, NetCondition = \"\""),
            NetNumber("Replicated, NetQuantize = \"Half\""),
            NetNumber("Replicated, NetRange = \"0-10\""),
            NetNumber("Replicated, NetRange = \"0..\""),
            NetNumber("Replicated, NetRange = \"10..0\""),
            NetNumber("Replicated, NetRange = \"3..3\""),
            NetNumber("Replicated, NetRange = \"1..0\", NetPrecision = 0.1", "float"),
            NetNumber("Replicated, NetPrecision = 0", "float"),
            NetNumber("Replicated, NetPrecision = -0.5", "float"),
            NetNumber("Replicated, NetBits = 3"),
            NetNumber("Replicated, NetBits = 21"),
            NetNumber("Replicated, NetMaxCount = 0"),
            NetNumber("Replicated, NetMaxCount = 65536"),
            NetNumber("Replicated, NetMaxElementBytes = 0"),
            NetNumber("Replicated, NetMaxElementBytes = 65536"),
            NetNumber("Replicated, NetGroup = \"red team\"")],
            "RMC3500", "Net");
        AddRejectGroup(context, "Meta.NetOnReplicatedName", [NetNumber("Replicated, OnReplicated = \"On Value\"")], "RMC3500", "OnReplicated");

        // 자리(RMC3501).
        AddRejectGroup(context, "Meta.NetSpecifierPlacement", [
            NetNumber("NetRange = \"0..10\""),
            NetNumber("Predicted"),
            NetStruct("ROCKS_PROPERTY(Replicated) rocks::int32 count = 0;"),
            NetStruct("ROCKS_PROPERTY(NetCondition = \"OwnerOnly\") rocks::int32 count = 0;"),
            NetStruct("ROCKS_PROPERTY(NetDelta) rocks::int32 count = 0;"),
            NetValue("ROCKS_PROPERTY(Replicated) rocks::uint8 open : 1 = 0;"),
            NetValue("explicit Value(rocks::Allocator& allocator) noexcept : changed(allocator) {}\nROCKS_PROPERTY(Replicated) rocks::Event<> changed;"),
            NetValue(EditorDataOpen + "ROCKS_PROPERTY(EditorOnly, Replicated) rocks::int32 count = 0;\n#endif")],
            "RMC3501", "replicated");

        // 종류와 폭(RMC3502).
        const string Leaf = "ROCKS_STRUCT()\nstruct Leaf {\nROCKS_GENERATED_BODY()\nROCKS_PROPERTY() float x = 0;\n};\n";
        const string Counted = "explicit Value(rocks::Allocator& allocator) noexcept : items(allocator) {}\n";
        AddRejectGroup(context, "Meta.NetSpecifierKinds", [
            NetNumber("Replicated, NetRange = \"0..300\"", "rocks::uint8"),
            NetNumber("Replicated, NetRange = \"-1..3\"", "rocks::uint32"),
            NetNumber("Replicated, NetRange = \"0..1.5\""),
            NetNumber("Replicated, NetRange = \"0..1\"", "float"),
            NetNumber("Replicated, NetRange = \"0..1e39\", NetPrecision = 1e31", "float"),
            NetNumber("Replicated, NetRange = \"0..10000000000\", NetPrecision = 1", "double"),
            NetNumber("Replicated, NetPrecision = 0.5"),
            NetNumber("Replicated, NetQuantize = \"Direction\"", "float"),
            NetNumber("Replicated, NetBits = 8"),
            NetNumber("Replicated, NetMaxCount = 8"),
            NetValue("ROCKS_PROPERTY(Replicated, NetRange = \"0..1\") bool value = false;"),
            NetValue("ROCKS_PROPERTY(Replicated, NetPrecision = 0.1) Leaf value;", Leaf),
            NetValue(Counted + "ROCKS_PROPERTY(Replicated, MaxElements = 4, NetMaxCount = 5) rocks::Array<rocks::int32> items;"),
            NetNumber("Replicated, NetMaxElementBytes = 8"),
            NetValue(Counted + "ROCKS_PROPERTY(Replicated, NetMaxElementBytes = 8) rocks::Array<rocks::int32> items;"),
            NetValue(Counted + "ROCKS_PROPERTY(Replicated, NetMaxElementBytes = 8) rocks::String items;"),
            NetValue("ROCKS_PROPERTY(Replicated) rocks::InstancedStruct<> value;")],
            "RMC3502", "");

        // 함께 쓸 수 없는 지정자(RMC3503).
        AddRejectGroup(context, "Meta.NetSpecifierCombinations", [
            NetNumber("Replicated, Predicted, NetCondition = \"SkipOwner\""),
            NetNumber("Replicated, Predicted, NetCondition = \"InitialOnly\""),
            NetNumber("Replicated, Predicted, NetGroup = \"Team\""),
            NetNumber("Replicated, NetAtViewTime, NetCondition = \"InitialOnly\""),
            NetNumber("Replicated, NetSplit"),
            NetNumber("Replicated, NetDelta"),
            NetValue("ROCKS_PROPERTY(Replicated, NetSplit, NetDelta) Leaf value;", Leaf)],
            "RMC3503", "");

        // 수(RMC3505).
        string Many(int count, string specifiers) => string.Concat(Enumerable.Range(0, count)
            .Select(index => $"ROCKS_PROPERTY({specifiers.Replace("#", index.ToString(System.Globalization.CultureInfo.InvariantCulture), StringComparison.Ordinal)}) bool f{index} = false;\n"));
        AddRejectGroup(context, "Meta.NetSpecifierCounts", [
            NetValue(Many(257, "Replicated")),
            NetValue(Many(9, "Replicated, NetGroup = \"G#\""))],
            "RMC3505", "at most");

        // 입력 struct와 눌림(9.19절).
        string Input(string members, string extra = "", string specifiers = "NetInput") =>
            NetPreamble + extra + $"ROCKS_STRUCT({specifiers})\nstruct Move {{\nROCKS_GENERATED_BODY()\n" + members + "\n};\n}\n";
        const string Press = "ROCKS_STRUCT()\nstruct Press {\nROCKS_GENERATED_BODY()\nROCKS_PROPERTY() rocks::uint16 number = 0;\n" +
            "ROCKS_PROPERTY(NetRange = \"-90..90\", NetPrecision = 0.01) float pitch = 0;\n};\n";
        suite.Add("Meta.NetInput", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(Input("ROCKS_PROPERTY(NetPrecision = 0.01) float move = 0;\nROCKS_PROPERTY() bool sprint = false;\n" +
                "ROCKS_PROPERTY(NetEdge) bool jump = false;\nROCKS_PROPERTY(NetEdge) Press fire;\nROCKS_PROPERTY() rocks::WeakObjectRef<rocks::Object> target;", Press)
                .Replace("};\n}\n", "};\nROCKS_STRUCT()\nstruct Swim : public Move {\nROCKS_GENERATED_BODY()\nROCKS_PROPERTY(NetEdge, NetRange = \"0..3\") rocks::uint8 dive = 0;\n};\n}\n",
                    StringComparison.Ordinal));
            using (JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(probe.Descriptor)))
            {
                bool IsInput(string type) => DescriptorType(descriptor, type).GetProperty("flags").EnumerateArray().Any(flag => flag.GetString() == "NetInput");
                Verify.That(IsInput("probe::Move") && IsInput("probe::Swim") && !IsInput("probe::Press"), "the flag is inherited and not given to members");
            }

            string generated = Compact(probe.GeneratedText());
            foreach (string expected in new[] { "{.edge=true}", "{.edge=true,.hasRange=true,.integerSpan=3ull}" })
            {
                Verify.That(generated.Contains(expected, StringComparison.Ordinal), "generated code missing " + expected + "\n" + generated);
            }

            ProcessResult compiled = await probe.CompileGeneratedAsync();
            Verify.Equal(0, compiled.ExitCode, "generated code compiles: " + compiled.StdOut + compiled.StdErr);
        });
        AddRejectGroup(context, "Meta.NetEdgePlacement", [
            Input("ROCKS_PROPERTY(NetEdge) bool jump = false;", specifiers: ""),
            NetNumber("NetEdge"),
            NetNumber("Replicated, NetEdge")],
            "RMC3501", "");
        AddRejectGroup(context, "Meta.NetInputValues", [
            Input("explicit Move(rocks::Allocator& allocator) noexcept : name(allocator) {}\nROCKS_PROPERTY() rocks::String name;"),
            Input("explicit Move(rocks::Allocator& allocator) noexcept : steps(allocator) {}\nROCKS_PROPERTY() rocks::Array<rocks::int32> steps;"),
            Input("explicit Move(rocks::Allocator& allocator) noexcept : deep(allocator) {}\nROCKS_PROPERTY() Deep deep;",
                "ROCKS_STRUCT()\nstruct Deep {\nROCKS_GENERATED_BODY()\nexplicit Deep(rocks::Allocator& allocator) noexcept : name(allocator) {}\nROCKS_PROPERTY() rocks::String name;\n};\n"),
            Input("ROCKS_PROPERTY() Other other;", "ROCKS_STRUCT(NetInput)\nstruct Other {\nROCKS_GENERATED_BODY()\nROCKS_PROPERTY() bool held = false;\n};\n"),
            Input("")],
            "RMC3508", "");

        // 원소 단위 컨테이너는 복제하는 클래스 필드에만 쓴다(RMC3506).
        const string Containers = "#include <Object/NetContainers.h>\n#include <Core/Containers/OrderedSet.h>\n";
        suite.Add("Meta.NetContainers", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(Containers + NetValue(
                "explicit Value(rocks::Allocator& allocator) noexcept : items(allocator), levels(allocator), names(allocator), weights(allocator) {}\n" +
                "ROCKS_PROPERTY(Replicated, NetMaxCount = 200, NetRange = \"0..10\") rocks::NetArray<rocks::int32> items;\n" +
                "ROCKS_PROPERTY(Replicated) rocks::NetList<rocks::int32> levels;\n" +
                "ROCKS_PROPERTY(Replicated, NetMaxElementBytes = 16) rocks::NetMap<rocks::int32, rocks::String> names;\n" +
                "ROCKS_PROPERTY(Replicated) rocks::NetSet<rocks::int32> weights;"));
            using (JsonDocument descriptor = JsonDocument.Parse(File.ReadAllBytes(probe.Descriptor)))
            {
                string[] kinds = DescriptorType(descriptor, "probe::Value").GetProperty("fields").EnumerateArray()
                    .Select(field => field.GetProperty("name").GetString() + ":" + field.GetProperty("value").GetProperty("kind").GetString())
                    .Order(StringComparer.Ordinal).ToArray();
                Verify.Equal("items:Array levels:Array names:Map weights:Set", string.Join(' ', kinds), "containers keep their plain kinds");
            }

            ProcessResult compiled = await probe.CompileGeneratedAsync();
            Verify.Equal(0, compiled.ExitCode, "generated code compiles: " + compiled.StdOut + compiled.StdErr);
        });
        string[] containers = ["rocks::NetArray<rocks::int32>", "rocks::NetList<rocks::int32>", "rocks::NetMap<rocks::int32, rocks::int32>", "rocks::NetSet<rocks::int32>"];
        AddRejectGroup(context, "Meta.NetContainerPlacement", [
            .. containers.Select(type => Containers + NetValue(Counted + $"ROCKS_PROPERTY() {type} items;")),
            .. containers.Select(type => Containers + NetStruct($"explicit Leaf(rocks::Allocator& allocator) noexcept : count(allocator) {{}}\nROCKS_PROPERTY() {type} count;"))],
            "RMC3506", "changed elements");

        // OnReplicated의 모양(RMC3504)은 생성 코드의 검증 컴파일이 본다.
        string[] wrongFunctions = ["", "void OnValue(rocks::int64) noexcept {}", "void OnValue() {}", "rocks::int32 OnValue() noexcept { return 0; }",
            "void OnValue() noexcept {}\nvoid OnValue(rocks::int32) noexcept {}"];
        AddRejectGroup(context, "Meta.NetOnReplicatedShape",
            wrongFunctions.Select(function => NetValue("ROCKS_PROPERTY(Replicated, OnReplicated = \"OnValue\") rocks::int32 value = 0;\n" + function)),
            "RMC3504", "must be exactly one of");
        // 원소별 변경은 원소 단위 컨테이너만 준다.
        const string Listed = "explicit Value(rocks::Allocator& allocator) noexcept : items(allocator) {}\n" +
            "ROCKS_PROPERTY(Replicated, OnReplicated = \"OnValue\") rocks::NetList<rocks::int32> items;\n";
        AddRejectGroup(context, "Meta.NetOnReplicatedElementsNeedANetContainer", [
            Containers + NetValue("ROCKS_PROPERTY(Replicated, OnReplicated = \"OnValue\") rocks::int32 value = 0;\n" +
                "void OnValue(const rocks::NetElementChanges<rocks::int32>&) noexcept {}"),
            Containers + NetValue(Listed + "void OnValue(const rocks::NetElementChanges<rocks::NetArray<rocks::int32>>&) noexcept {}"),
            Containers + NetValue(Listed + "void OnValue(rocks::NetElementChanges<rocks::NetList<rocks::int32>>&) noexcept {}"),
            Containers + NetValue(Listed + "void OnValue() noexcept {}\nvoid OnValue(const rocks::NetElementChanges<rocks::NetList<rocks::int32>>&) noexcept {}")],
            "RMC3504", "must be exactly one of");
        suite.Add("Meta.NetOnReplicatedElements", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(Containers + NetValue(
                "explicit Value(rocks::Allocator& allocator) noexcept : items(allocator), names(allocator) {}\n" +
                "ROCKS_PROPERTY(Replicated, OnReplicated = \"OnItems\") rocks::NetArray<rocks::int32> items;\n" +
                "ROCKS_PROPERTY(Replicated, OnReplicated = \"OnNames\") rocks::NetMap<rocks::int32, rocks::String> names;\n" +
                "void OnItems(const rocks::NetElementChanges<rocks::NetArray<rocks::int32>>&) noexcept {}\n" +
                "void OnNames(const rocks::NetMap<rocks::int32, rocks::String>&) noexcept {}\n" +
                "ROCKS_PROPERTY(Replicated, OnReplicated = \"OnSlots\") rocks::int32 slots[3] = {};\n" +
                "void OnSlots(const rocks::int32 (&)[3]) noexcept {}"));
            ProcessResult compiled = await probe.CompileGeneratedAsync();
            Verify.Equal(0, compiled.ExitCode, "generated code compiles: " + compiled.StdOut + compiled.StdErr);
        });
        // 강한 참조는 이전 값으로 받을 수 없다. 이전 대상이 이미 회수됐을 수 있다.
        AddRejectGroup(context, "Meta.NetOnReplicatedPreviousMustBeCopyable", [
            NetValue("ROCKS_PROPERTY(Replicated, OnReplicated = \"OnTold\") rocks::ObjectRef<rocks::Object> strong;\n" +
                "void OnTold(const rocks::ObjectRef<rocks::Object>&) noexcept {}"),
            NetValue("ROCKS_PROPERTY(Replicated, OnReplicated = \"OnTold\") rocks::ObjectRef<rocks::Object> strong[2];\n" +
                "void OnTold(const rocks::ObjectRef<rocks::Object> (&)[2]) noexcept {}"),
            "#include <Object/ObjectRefArray.h>\n" + NetValue("explicit Value(rocks::Allocator& allocator) noexcept : strong(allocator) {}\n" +
                "ROCKS_PROPERTY(Replicated, OnReplicated = \"OnTold\") rocks::ObjectRefArray<rocks::Object> strong;\n" +
                "void OnTold(const rocks::ObjectRefArray<rocks::Object>&) noexcept {}")],
            "RMC3507", "cannot take the previous value");
        // 함수의 모양이 틀렸으면 그것만 알린다. 이전 값을 받겠다고 한 적이 없다.
        suite.Add("Meta.NetOnReplicatedShapeIsReportedAlone", async () =>
        {
            using Probe probe = new(options, actualEnvironment, generator, compiler);
            await probe.GenerateAsync(NetValue(
                "ROCKS_PROPERTY(Replicated, OnReplicated = \"OnTold\") rocks::ObjectRef<rocks::Object> strong;\n" +
                "void OnTold(rocks::int32) noexcept {}"), expectedCode: "RMC3504");
            Verify.That(!probe.LastStdErr.Contains("RMC3507", StringComparison.Ordinal), "only the wrong shape is reported: " + probe.LastStdErr);
        });
        // 복사할 수 없는 타입의 이전 값은 참조로만 받는다.
        AddRejectGroup(context, "Meta.NetOnReplicatedNeedsAReference", [
            NetValue(Counted + "ROCKS_PROPERTY(Replicated, OnReplicated = \"OnItems\") rocks::String items;\nvoid OnItems(rocks::String) noexcept {}")],
            "RMC3504", "must be exactly one of");
    }
}

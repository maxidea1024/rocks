using Rocks.Tooling.Checks;

namespace Rocks.ToolTests;

// self 시험 중 모듈 종류 전달 정책(module-type-forwarding, Docs/Design/BuildTargets 3.7절 BS7a)의 양성·음성이다.
internal static partial class SelfTests
{
    private static void RegisterModuleTypePolicy(TestSuite suite, Options options)
    {
        suite.Add("Policy.RepositoryModuleTypeForwarding", () => NoFailures(PolicyChecks.ModuleTypeForwarding(options.Root)));
        suite.Add("Policy.ModuleTypeForwardingControls", () =>
        {
            const string rules = "Engine/Source/Runtime/Probe/Probe.Build.cs";
            const string type = "    protected override ModuleType ModuleType => ModuleType.ClientOnly;\n";
            const string configure = "    public override NativeModuleInput Configure(BuildContext context) => ";
            (string Label, string Body, bool Valid)[] cases =
            [
                ("type without Configure", type, true),
                ("Configure without a type", configure + "new() { Name = ModuleName };\n", true),
                ("base.Configure", type + configure + "base.Configure(context) with { Sources = [] };\n", true),
                ("explicit type", type + configure + "new() { Name = ModuleName, Type = ModuleType };\n", true),
                ("dropped type", type + configure + "new() { Name = ModuleName };\n", false),
                ("type only in a comment", type + configure + "new() { Name = ModuleName }; // Type = ModuleType\n", false)
            ];
            foreach ((string label, string body, bool valid) in cases)
            {
                using TemporaryDirectory temporary = new();
                temporary.Write(rules, "public sealed class Probe : EngineModuleRules\n{\n" + body + "}\n");
                IReadOnlyList<CheckFailure> failures = PolicyChecks.ModuleTypeForwarding(temporary.Root);
                Verify.That(valid ? failures.Count == 0 : failures.Count == 1 && failures[0].Rule == "module-type-forwarding" && failures[0].Path == rules,
                    $"module type forwarding: {label}\n{string.Join('\n', failures)}");
            }
        });
    }
}

using Rocks.Build;
using Rocks.Tooling.Checks;

namespace Rocks.ToolTests;

// self 시험 중 시험 전용 모듈의 선언(Docs/Design/BuildTargets 3.3절 BD62)이다: 저장소 전체 실행, 규칙 소스 읽기와 정책의 양성·음성 대조.
internal static partial class SelfTests
{
    // 시험 전용을 선언한 규칙 파일의 내용이다.
    private const string TestOnlyRules = "public sealed class Probe : CoreModuleRules\n{\n    " + TestOnlyModules.Declaration + "\n}\n";

    private static void RegisterTestOnlyPolicy(TestSuite suite, Options options)
    {
        suite.Add("Policy.RepositoryTestOnlyDeclarations",
            () => NoFailures(PolicyChecks.TestOnlyDeclarations(options.Root, ReleaseExclusion.DefaultRulesAssembly(options.Root))));
        suite.Add("Policy.TestOnlyModuleLookup", TestOnlyModuleLookup);
        suite.Add("Policy.TestOnlyDeclarationControls", TestOnlyDeclarationControls);
    }

    private static void TestOnlyModuleLookup()
    {
        Verify.That(TestOnlyModules.IsDeclared(TestOnlyRules) && TestOnlyModules.IsDeclared(TestOnlyRules.Replace("\n", "\r\n", StringComparison.Ordinal)),
            "the declaration line must be read with either line ending");
        foreach (string rules in new[] { "", "    protected override bool TestOnly => false;\n", "    // protected override bool TestOnly => true;\n",
            "    protected override bool TestOnly => true; // comment\n", "    protected override bool TestOnly\n        => true;\n" })
        {
            Verify.That(!TestOnlyModules.IsDeclared(rules), $"only the one-line form is a declaration: {rules}");
        }

        using TemporaryDirectory temporary = new();
        temporary.Write("Engine/Source/Developer/Load/Load.Build.cs", TestOnlyRules);
        temporary.Write("Engine/Source/Developer/Load/Inner/Inner.Build.cs", "// rules\n");
        temporary.Write("Engine/Source/Developer/OneTestFixtures/OneTestFixtures.Build.cs", "// rules\n");
        TestOnlyModules modules = new(temporary.Root);
        // 가장 가까운 모듈 폴더의 규칙을 따르고, 이름은 보지 않는다.
        foreach ((string file, bool expected) in new[] {
            ("Engine/Source/Developer/Load/Private/Deep/Load.cpp", true), ("Engine/Source/Developer/Load/Load.Build.cs", true),
            ("Engine/Source/Developer/Load/Inner/Private/Inner.cpp", false), ("Engine/Source/Developer/OneTestFixtures/Private/One.cpp", false),
            ("Engine/Source/Developer/Other.cpp", false), ("Root.cpp", false) })
        {
            Verify.That(modules.Contains(file) == expected, $"test only lookup of {file} must be {expected}");
        }
    }

    private static void TestOnlyDeclarationControls()
    {
        using TemporaryDirectory temporary = new();
        const string folder = "Engine/Source/Developer/";

        IReadOnlyList<CheckFailure> Check(string name, string rules, bool evaluated)
        {
            temporary.Write($"{folder}{name}/{name}.Build.cs", rules);
            return PolicyChecks.TestOnlyDeclarationFailures(temporary.Root,
                [new NativeModuleInput { Name = name, ModuleDirectory = folder + name, TestOnly = evaluated }]);
        }

        void ExpectOne(string name, string rules, bool evaluated, string message)
        {
            IReadOnlyList<CheckFailure> failures = Check(name, rules, evaluated);
            Verify.That(failures.Count == 1 && failures[0].Rule == PolicyChecks.TestOnlyDeclarationRule &&
                failures[0].Path == $"{folder}{name}/{name}.Build.cs" && failures[0].Message.Contains(message, StringComparison.Ordinal),
                $"test only declaration of {name} escaped audit\n{string.Join('\n', failures)}");
        }

        NoFailures(Check("Load", TestOnlyRules, true));
        NoFailures(Check("OneTestFixtures", TestOnlyRules, true));
        NoFailures(Check("Plain", "// rules\n", false));
        // 여러 줄로 쓴 선언은 규칙 평가에서는 참이지만 소스로는 읽지 못한다. 문자열·전처리에 가린 줄은 반대다.
        ExpectOne("Wrapped", "    protected override bool TestOnly\n        => true;\n", true, "do not say so on one line");
        ExpectOne("Disabled", "#if false\n" + TestOnlyRules + "#endif\n", false, "is not test only");
        ExpectOne("TwoTestFixtures", "// rules\n", false, "named like a test fixture");
        // 모듈 폴더가 없는 모듈은 이름만 본다.
        Verify.That(PolicyChecks.TestOnlyDeclarationFailures(temporary.Root, [new NativeModuleInput { Name = "ThreeTestFixtures" }]).Count == 1,
            "a fixture module without a folder must still declare itself test only");
        NoFailures(PolicyChecks.TestOnlyDeclarationFailures(temporary.Root, [new NativeModuleInput { Name = "Vendor" }]));
    }
}

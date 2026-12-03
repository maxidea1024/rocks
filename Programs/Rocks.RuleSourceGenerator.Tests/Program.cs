using System.Collections.Immutable;
using System.Reflection;
using System.Runtime.Loader;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Rocks.RuleSources;

internal static class Program
{
    private const string Bases = """
        namespace Rocks.Build.Rules { public interface IModuleRuleValidation { } }
        public abstract class SourceModuleRules : Rocks.Build.Rules.IModuleRuleValidation { }
        public abstract class CoreModuleRules : SourceModuleRules { }
        public abstract class EngineModuleRules : SourceModuleRules { }
        public abstract class PluginModuleRules : SourceModuleRules { }
        """;

    private static int Main()
    {
        try
        {
            BasicMapping();
            InvalidDeclarations();
            RelocatedRoot();
            IncrementalMove();
            Console.WriteLine("Rule source generator tests passed.");
            return 0;
        }
        catch (Exception error)
        {
            Console.Error.WriteLine(error);
            return 1;
        }
    }

    private static void BasicMapping()
    {
        string root = Path.Combine(Path.GetTempPath(), "rocks-rule-generator-tests");
        var trees = new[]
        {
            Tree(root, "Build/Rules/SourceModuleRules.cs", Bases),
            Tree(root, "Engine/Source/Runtime/Networking/HttpRequest/HttpRequest.Build.cs", """
                using Base = global::EngineModuleRules;
                namespace @class { public sealed class @if : Base { } }
                """),
            Tree(root, "Core/Source/Runtime/Compression/Compression.Build.cs", "public sealed class CompressionModule : CoreModuleRules { }"),
            Tree(root, "Engine/Plugins/P/Source/P/P.Build.cs", "public sealed class P : PluginModuleRules { }"),
            Tree(root, "Engine/Source/Runtime/Imposter/Imposter.Build.cs", "namespace Unrelated { public class EngineModuleRules { } } public sealed class Imposter : Unrelated.EngineModuleRules { }"),
            Tree(root, "Engine/Source/Runtime/Hidden/Hidden.Build.cs", "#if NEVER\npublic sealed class Hidden : EngineModuleRules { }\n#endif")
        };
        var result = Generate(trees);
        Require(result.Diagnostics.All(d => d.Severity != DiagnosticSeverity.Error), string.Join('\n', result.Diagnostics));

        using var stream = new MemoryStream();
        var emit = result.Output.Emit(stream);
        Require(emit.Success, string.Join('\n', emit.Diagnostics));
        stream.Position = 0;
        var context = new AssemblyLoadContext("rule-generator-test", true);
        try
        {
            Assembly assembly = context.LoadFromStream(stream);
            Type map = assembly.GetType("RocksRuleSourceMap", true)!;
            MethodInfo find = map.GetMethod("Find", BindingFlags.Static | BindingFlags.NonPublic)!;
            string? Find(string name) => (string?)find.Invoke(null, [assembly.GetType(name, true)!]);
            Require(Find("class.if") == "Engine/Source/Runtime/Networking/HttpRequest/HttpRequest.Build.cs", "escaped identifier mapping");
            Require(Find("CompressionModule") == "Core/Source/Runtime/Compression/Compression.Build.cs", "class name differs from module name");
            Require(Find("P") is null, "plugin must keep its own path contract");
            Require(Find("Imposter") is null, "unrelated type with a similar name must not enter the map");
            Require(assembly.GetType("Hidden") is null, "inactive preprocessor branch was compiled");
        }
        finally
        {
            context.Unload();
        }
    }

    private static void InvalidDeclarations()
    {
        string root = Path.Combine(Path.GetTempPath(), "rocks-rule-generator-tests");
        foreach (string source in new[]
        {
            "public partial class A : EngineModuleRules { }",
            "public class A : SourceModuleRules { }",
            "public class A : EngineModuleRules, Rocks.Build.Rules.IModuleRuleValidation { }",
            "public interface IBypass : Rocks.Build.Rules.IModuleRuleValidation { } public class A : EngineModuleRules, IBypass { }",
            "file class A : EngineModuleRules { }",
            "public partial class A : EngineModuleRules { } public partial class A { }",
            "public class Outer { private class A : EngineModuleRules { } }",
            "public class A<T> : EngineModuleRules { }",
            "public class A : EngineModuleRules { } public class B : EngineModuleRules { }"
        })
        {
            var result = Generate([Tree(root, "Build/Rules/SourceModuleRules.cs", Bases), Tree(root, "Engine/Source/Runtime/A/A.Build.cs", source)]);
            Require(result.Diagnostics.Any(d => d.Id == "RSG001" && d.Severity == DiagnosticSeverity.Error), "invalid rule was accepted: " + source);
        }

        var wrongExtension = Generate([Tree(root, "Build/Rules/SourceModuleRules.cs", Bases), Tree(root, "Engine/Source/Runtime/A/Bad.cs", "public class A : EngineModuleRules { }")]);
        Require(wrongExtension.Diagnostics.Any(d => d.Id == "RSG001"), "non-rule source accepted");

        foreach (string path in new[] { "Engine/Source/Other/A/A.Build.cs", "Core/Source/Runtime/A/A.Build.cs",
            "Engine/Source/Runtime/A/B.Build.cs", "Engine/Plugins/A/Source/A/A.Build.cs", "../outside/A/A.Build.cs" })
        {
            var invalidPath = Generate([Tree(root, "Build/Rules/SourceModuleRules.cs", Bases), Tree(root, path, "public class A : EngineModuleRules { }")]);
            Require(invalidPath.Diagnostics.Any(d => d.Id == "RSG001"), "invalid rule path accepted: " + path);
        }

        var missingRoot = Generate([Tree(root, "Wrong/SourceModuleRules.cs", Bases)]);
        Require(missingRoot.Diagnostics.Any(d => d.Id == "RSG001"), "invalid base-rule path accepted");

        var relativeRoot = Generate([CSharpSyntaxTree.ParseText(Bases, path: "Build/Rules/SourceModuleRules.cs")]);
        Require(relativeRoot.Diagnostics.Any(d => d.Id == "RSG001"), "relative base-rule path accepted");

        if (OperatingSystem.IsWindows())
        {
            foreach (string invalid in new[] { "C:relative/Build/Rules/SourceModuleRules.cs", "\\relative/Build/Rules/SourceModuleRules.cs",
                "\\\\server" })
            {
                var badRoot = Generate([CSharpSyntaxTree.ParseText(Bases, path: invalid)]);
                Require(badRoot.Diagnostics.Any(d => d.Id == "RSG001"), "incomplete Windows root accepted: " + invalid);
            }
        }

        var overlap = Generate([Tree(root, "Build/Rules/SourceModuleRules.cs", Bases),
            Tree(root, "Engine/Source/Runtime/Outer/Outer.Build.cs", "public class Outer : EngineModuleRules { }"),
            Tree(root, "Engine/Source/Runtime/Outer/Private/Inner/Inner.Build.cs", "public class Inner : EngineModuleRules { }")]);
        Require(overlap.Diagnostics.Any(d => d.Id == "RSG001"), "overlapping module directories accepted");
    }

    private static void RelocatedRoot()
    {
        string first = Path.Combine(Path.GetTempPath(), "rocks-rule-generator-a");
        string second = Path.Combine(Path.GetTempPath(), "rocks-rule-generator-b");
        string special = Path.Combine(Path.GetTempPath(), "rocks-rule-generator # 한글");
        string Generated(string root)
        {
            var result = Generate([Tree(root, "Build/Rules/SourceModuleRules.cs", Bases),
                Tree(root, "Engine/Source/Runtime/Group/A/A.Build.cs", "public class A : EngineModuleRules { }")]);
            Require(result.Diagnostics.All(d => d.Severity != DiagnosticSeverity.Error) &&
                result.Generated.Contains("Engine/Source/Runtime/Group/A/A.Build.cs"), "relocated map was not generated");
            return result.Generated;
        }
        string expected = Generated(first);
        Require(expected == Generated(second) && expected == Generated(special), "generated map depends on the checkout path");
    }

    private static void IncrementalMove()
    {
        string root = Path.Combine(Path.GetTempPath(), "rocks-rule-generator-tests");
        SyntaxTree bases = Tree(root, "Build/Rules/SourceModuleRules.cs", Bases);
        SyntaxTree original = Tree(root, "Engine/Source/Runtime/One/A/A.Build.cs", "public class A : EngineModuleRules { }");
        SyntaxTree moved = Tree(root, "Engine/Source/Runtime/Two/A/A.Build.cs", "public class A : EngineModuleRules { }");
        CSharpCompilation compilation = Compilation([bases, original]);
        GeneratorDriver driver = Driver().RunGenerators(compilation);
        string before = driver.GetRunResult().Results.Single().GeneratedSources.Single().SourceText.ToString();
        driver = driver.RunGenerators(compilation.ReplaceSyntaxTree(original, moved));
        string after = driver.GetRunResult().Results.Single().GeneratedSources.Single().SourceText.ToString();
        Require(before.Contains("Runtime/One/A/A.Build.cs") && after.Contains("Runtime/Two/A/A.Build.cs") &&
            !after.Contains("Runtime/One/A/A.Build.cs"), "stale rule origin after move");

        CSharpCompilation movedCompilation = compilation.ReplaceSyntaxTree(original, moved);
        SyntaxTree added = Tree(root, "Engine/Source/Runtime/Two/B/B.Build.cs", "public class B : EngineModuleRules { }");
        driver = driver.RunGenerators(movedCompilation.AddSyntaxTrees(added));
        string withAdded = driver.GetRunResult().Results.Single().GeneratedSources.Single().SourceText.ToString();
        Require(withAdded.Contains("Runtime/Two/A/A.Build.cs") && withAdded.Contains("Runtime/Two/B/B.Build.cs"),
            "new rule was not indexed");
        driver = driver.RunGenerators(movedCompilation.RemoveSyntaxTrees(moved).AddSyntaxTrees(added));
        string withRemoved = driver.GetRunResult().Results.Single().GeneratedSources.Single().SourceText.ToString();
        Require(!withRemoved.Contains("Runtime/Two/A/A.Build.cs") && withRemoved.Contains("Runtime/Two/B/B.Build.cs"),
            "removed rule remains indexed");
    }

    private static (CSharpCompilation Output, ImmutableArray<Diagnostic> Diagnostics, string Generated) Generate(SyntaxTree[] trees)
    {
        GeneratorDriver driver = Driver().RunGeneratorsAndUpdateCompilation(Compilation(trees), out Compilation output, out var diagnostics);
        string generated = driver.GetRunResult().Results.Single().GeneratedSources.SingleOrDefault().SourceText?.ToString() ?? "";
        return ((CSharpCompilation)output, diagnostics, generated);
    }

    private static CSharpCompilation Compilation(SyntaxTree[] trees)
    {
        string paths = (string)AppContext.GetData("TRUSTED_PLATFORM_ASSEMBLIES")!;
        var references = paths.Split(Path.PathSeparator).Select(path => MetadataReference.CreateFromFile(path));
        return CSharpCompilation.Create("RuleFixture", trees, references, new CSharpCompilationOptions(OutputKind.DynamicallyLinkedLibrary));
    }

    private static GeneratorDriver Driver() => CSharpGeneratorDriver.Create([new RuleSourceGenerator().AsSourceGenerator()]);

    private static SyntaxTree Tree(string root, string path, string source) =>
        CSharpSyntaxTree.ParseText(source, path: Path.Combine(root, path));

    private static void Require(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }

}

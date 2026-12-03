using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.CSharp.Syntax;
using Microsoft.CodeAnalysis.Text;

namespace Rocks.RuleSources;

/// <summary>엔진 규칙 타입과 실제 선언 파일의 저장소 상대 경로를 연결한다.</summary>
[Generator]
public sealed class RuleSourceGenerator : IIncrementalGenerator
{
    private static readonly DiagnosticDescriptor InvalidRule = new(
        "RSG001", "Invalid engine module rule source", "{0}", "Rocks.Build", DiagnosticSeverity.Error, true);

    /// <inheritdoc />
    public void Initialize(IncrementalGeneratorInitializationContext context)
    {
        var classes = context.SyntaxProvider.CreateSyntaxProvider(
                static (node, _) => node is ClassDeclarationSyntax,
                static (syntax, cancellation) => syntax.SemanticModel.GetDeclaredSymbol((ClassDeclarationSyntax)syntax.Node, cancellation))
            .Where(static symbol => symbol is not null)
            .Collect();

        context.RegisterSourceOutput(classes.Combine(context.CompilationProvider), static (output, input) =>
        {
            INamedTypeSymbol? sourceRules = input.Right.GetTypeByMetadataName("SourceModuleRules");
            INamedTypeSymbol? coreRules = input.Right.GetTypeByMetadataName("CoreModuleRules");
            INamedTypeSymbol? engineRules = input.Right.GetTypeByMetadataName("EngineModuleRules");
            INamedTypeSymbol? pluginRules = input.Right.GetTypeByMetadataName("PluginModuleRules");
            INamedTypeSymbol? validation = input.Right.GetTypeByMetadataName("Rocks.Build.Rules.IModuleRuleValidation");
            if (sourceRules is null || coreRules is null || engineRules is null || pluginRules is null || validation is null)
            {
                output.ReportDiagnostic(Diagnostic.Create(InvalidRule, Location.None, "Engine module rule base types are missing"));
                return;
            }

            string? repositoryRoot = RepositoryRoot(sourceRules);
            if (repositoryRoot is null)
            {
                output.ReportDiagnostic(Diagnostic.Create(InvalidRule, Location.None,
                    "SourceModuleRules must be declared in <repository>/Build/Rules/SourceModuleRules.cs"));
                return;
            }

            var entries = new Dictionary<string, string>(StringComparer.Ordinal);
            var sourceOwners = new Dictionary<string, string>(PathComparer);
            foreach (ISymbol? candidate in input.Left.Distinct(SymbolEqualityComparer.Default))
            {
                if (candidate is not INamedTypeSymbol symbol || symbol.IsAbstract)
                {
                    continue;
                }

                if (DerivesFrom(symbol, sourceRules) && ReimplementsValidation(symbol, sourceRules, validation))
                {
                    output.ReportDiagnostic(Diagnostic.Create(InvalidRule, symbol.Locations.FirstOrDefault() ?? Location.None,
                        $"Rule '{symbol}' must not reimplement IModuleRuleValidation"));
                    continue;
                }

                string? layer = EngineRuleLayer(symbol, coreRules, engineRules, pluginRules);
                if (layer is null)
                {
                    if (DerivesFrom(symbol, sourceRules) && !DerivesFrom(symbol, pluginRules))
                    {
                        output.ReportDiagnostic(Diagnostic.Create(InvalidRule, symbol.Locations.FirstOrDefault() ?? Location.None,
                            $"Rule '{symbol}' must derive from CoreModuleRules or EngineModuleRules"));
                    }

                    continue;
                }

                Location location = symbol.Locations.FirstOrDefault() ?? Location.None;
                if (symbol.ContainingType is not null || symbol.TypeParameters.Length != 0 || symbol.DeclaringSyntaxReferences.Length != 1 ||
                    symbol.DeclaringSyntaxReferences[0].GetSyntax() is not ClassDeclarationSyntax declaration ||
                    declaration.Modifiers.Any(SyntaxKind.PartialKeyword) || declaration.Modifiers.Any(SyntaxKind.FileKeyword))
                {
                    output.ReportDiagnostic(Diagnostic.Create(InvalidRule, location,
                        $"Rule '{symbol}' must be a non-generic, non-file-local top-level type with exactly one non-partial declaration"));
                    continue;
                }

                string? relative = RelativeSource(repositoryRoot, symbol.DeclaringSyntaxReferences[0].SyntaxTree.FilePath);
                if (relative is null || !IsRulePath(relative, layer))
                {
                    output.ReportDiagnostic(Diagnostic.Create(InvalidRule, location,
                        $"Rule '{symbol}' must be declared in <{layer}>/Source/<Group>/.../<Module>/<Module>.Build.cs"));
                    continue;
                }

                string name = symbol.ToDisplayString(SymbolDisplayFormat.FullyQualifiedFormat);
                if (sourceOwners.TryGetValue(relative, out string? owner) && owner != name)
                {
                    output.ReportDiagnostic(Diagnostic.Create(InvalidRule, location,
                        $"Rules '{owner}' and '{name}' are declared in the same file"));
                    continue;
                }

                if (entries.TryGetValue(name, out string? previous) && previous != relative)
                {
                    output.ReportDiagnostic(Diagnostic.Create(InvalidRule, location, $"Rule '{name}' has multiple source files"));
                    continue;
                }

                sourceOwners[relative] = name;
                entries[name] = relative;
            }

            var directories = new HashSet<string>(sourceOwners.Keys.Select(static source => source.Substring(0, source.LastIndexOf('/'))), PathComparer);
            foreach (string directory in directories.OrderBy(static value => value, StringComparer.Ordinal))
            {
                int separator = directory.LastIndexOf('/');
                while (separator >= 0)
                {
                    string ancestor = directory.Substring(0, separator);
                    if (directories.Contains(ancestor))
                    {
                        output.ReportDiagnostic(Diagnostic.Create(InvalidRule, Location.None,
                            $"Module directories '{ancestor}' and '{directory}' overlap"));
                        break;
                    }

                    separator = ancestor.LastIndexOf('/');
                }
            }

            var source = new StringBuilder("// <auto-generated/>\n#nullable enable\ninternal static class RocksRuleSourceMap\n{\n")
                .Append("    internal static string? Find(System.Type type)\n    {\n");
            foreach (KeyValuePair<string, string> entry in entries.OrderBy(static entry => entry.Key, StringComparer.Ordinal))
            {
                source.Append("        if (type == typeof(").Append(entry.Key).Append(")) return ")
                    .Append(SymbolDisplay.FormatLiteral(entry.Value, true)).Append(";\n");
            }

            source.Append("        return null;\n    }\n}\n");
            output.AddSource("RocksRuleSourceMap.g.cs", SourceText.From(source.ToString(), Encoding.UTF8));
        });
    }

    private static string? EngineRuleLayer(INamedTypeSymbol symbol, INamedTypeSymbol coreRules, INamedTypeSymbol engineRules,
        INamedTypeSymbol pluginRules)
    {
        string? layer = null;
        for (INamedTypeSymbol? current = symbol.BaseType; current is not null; current = current.BaseType)
        {
            if (SymbolEqualityComparer.Default.Equals(current, pluginRules))
            {
                return null;
            }

            if (SymbolEqualityComparer.Default.Equals(current, coreRules))
            {
                layer = "Core";
            }
            else if (SymbolEqualityComparer.Default.Equals(current, engineRules))
            {
                layer = "Engine";
            }
        }

        return layer;
    }

    private static bool DerivesFrom(INamedTypeSymbol symbol, INamedTypeSymbol expected)
    {
        for (INamedTypeSymbol? current = symbol.BaseType; current is not null; current = current.BaseType)
        {
            if (SymbolEqualityComparer.Default.Equals(current, expected))
            {
                return true;
            }
        }

        return false;
    }

    private static bool ReimplementsValidation(INamedTypeSymbol symbol, INamedTypeSymbol sourceRules, INamedTypeSymbol validation)
    {
        for (INamedTypeSymbol? current = symbol; current is not null && !SymbolEqualityComparer.Default.Equals(current, sourceRules);
            current = current.BaseType)
        {
            foreach (INamedTypeSymbol declared in current.Interfaces)
            {
                if (SymbolEqualityComparer.Default.Equals(declared, validation) ||
                    declared.AllInterfaces.Any(candidate => SymbolEqualityComparer.Default.Equals(candidate, validation)))
                {
                    return true;
                }
            }
        }

        return false;
    }

    private static bool IsRulePath(string relative, string layer)
    {
        string[] parts = relative.Split('/');
        if (parts.Length < 5 || parts[0] != layer || parts[1] != "Source" ||
            parts[2] is not ("Runtime" or "Developer" or "Editor"))
        {
            return false;
        }

        string directory = parts[parts.Length - 2];
        return parts[parts.Length - 1] == directory + ".Build.cs";
    }

    private static string? RepositoryRoot(INamedTypeSymbol sourceRules)
    {
        if (sourceRules.DeclaringSyntaxReferences.Length != 1)
        {
            return null;
        }

        string path = sourceRules.DeclaringSyntaxReferences[0].SyntaxTree.FilePath;
        if (!IsFullyQualified(path) || Path.GetFileName(path) != "SourceModuleRules.cs")
        {
            return null;
        }

        string? rules = Path.GetDirectoryName(path);
        string? build = rules is null ? null : Path.GetDirectoryName(rules);
        return rules is not null && build is not null && Path.GetFileName(rules) == "Rules" && Path.GetFileName(build) == "Build"
            ? Path.GetDirectoryName(build) : null;
    }

    private static string? RelativeSource(string root, string path)
    {
        if (string.IsNullOrWhiteSpace(path) || !IsFullyQualified(path))
        {
            return null;
        }

        string fullRoot = Path.GetFullPath(root).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar)
            + Path.DirectorySeparatorChar;
        string fullPath = Path.GetFullPath(path);
        StringComparison comparison = IgnorePathCase ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
        return fullPath.StartsWith(fullRoot, comparison) ? fullPath.Substring(fullRoot.Length).Replace('\\', '/') : null;
    }

    private static bool IgnorePathCase => RuntimeInformation.IsOSPlatform(OSPlatform.Windows);

    private static StringComparer PathComparer => IgnorePathCase ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;

    private static bool IsFullyQualified(string path)
    {
        if (Path.DirectorySeparatorChar != '\\')
        {
            return path.StartsWith("/", StringComparison.Ordinal);
        }

        bool Separator(char value) => value == '\\' || value == '/';
        if (path.Length >= 3 && ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) &&
            path[1] == ':' && Separator(path[2]))
        {
            return true;
        }

        if (path.Length < 5 || !Separator(path[0]) || !Separator(path[1]) || path[2] is '?' or '.')
        {
            return false;
        }

        int serverEnd = path.IndexOfAny(['\\', '/'], 2);
        return serverEnd > 2 && serverEnd + 1 < path.Length && !Separator(path[serverEnd + 1]);
    }
}

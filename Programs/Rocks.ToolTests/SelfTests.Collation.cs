using System.Security.Cryptography;
using Rocks.Tooling.Checks;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// self 시험 중 언어별 정렬 표(LZ13, Docs/Design/Localization 5.11절)의 생성기 검사다. 순서가 맞는지는 C++ 시험(TextCollatorTests.cpp)이
// CLDR 적합성 자료와 생성기가 뽑은 이웃 쌍으로 본다.
internal static partial class SelfTests
{
    private static void RegisterCollationTables(TestSuite suite, Options options)
    {
        suite.Add("Policy.RepositoryCollationTables", () =>
        {
            NoFailures(CollationTables.Check(options.Root));
            CollationTables.Output first = CollationTables.Generate(options.Root);
            CollationTables.Output second = CollationTables.Generate(options.Root);
            Verify.Equal(first.Tables, second.Tables, "collation table generator is not deterministic");
            Verify.Equal(first.Examples, second.Examples, "collation example generator is not deterministic");
            Verify.That(first.TableBytes is > 0 and <= CollationTables.MaxTableBytes, "collation table size is not measured");
        });

        suite.Add("Policy.CollationTablesDetectEdits", () =>
        {
            // 없는 생성 파일, 손으로 고친 생성 파일, manifest 해시와 다른 원본을 잡는다.
            using TemporaryDirectory temporary = CopyCollationSources(options.Root);
            Verify.That(CollationTables.Check(temporary.Root).Count == 2, "missing generated collation tables escaped audit");
            Verify.That(CollationTables.Run(temporary.Root, write: true), "generator must write missing collation tables");
            NoFailures(CollationTables.Check(temporary.Root));
            Verify.That(!CollationTables.Run(temporary.Root, write: false), "fresh collation tables must not be reported stale");
            File.AppendAllText(temporary.FilePath(CollationTables.OutputPath), "// edited\n");
            Verify.That(CollationTables.Check(temporary.Root).Count == 1, "edited generated collation tables escaped audit");
            File.AppendAllText(temporary.FilePath(CollationTables.ExamplesOutputPath), "// edited\n");
            Verify.That(CollationTables.Check(temporary.Root).Count == 2, "edited generated collation examples escaped audit");

            File.AppendAllText(temporary.FilePath(CollationRulePath), " ");
            IReadOnlyList<CheckFailure> changed = CollationTables.Check(temporary.Root);
            Verify.That(changed.Count == 1 && changed[0].Message.Contains("differs from the manifest SHA-256", StringComparison.Ordinal),
                "a collation source that differs from the manifest escaped audit");
        });

        suite.Add("Policy.CollationRulesRejectContractBreaks", () =>
        {
            // 규칙 하나를 바꾼 복사본이다(manifest 해시도 맞춘다). 모르는 문법이나 자리 부족을 조용히 넘기지 않는다.
            using TemporaryDirectory temporary = CopyCollationSources(options.Root);
            foreach ((string rules, string message) in new[]
                     {
                         ("[numericOrdering on]", "unknown setting"),
                         ("[reorder Latn][reorder Grek]", "reorder is given twice"),
                         ("[suppressContractions [a-z]", "unterminated '['"),
                         ("[import xx-u-co-search]", "is not vendored"),
                         ("&[first primary ignorable]<b", "unknown reset position"),
                         ("&a<<<<<b", "too many '<'"),
                         ("&a<", "empty relation"),
                         ("&<b", "empty reset"),
                         ("&a<'b", "unterminated quotation"),
                         ("&a<\\q", "unknown escape"),
                         ("a<b", "unexpected 'a'"),
                         ("&\\u0378<b", "relative to an unassigned character"),
                         ("&a<<<*\\u4E00-\\u5200", "weights do not fit"),
                         ("[import]", "malformed import"),
                         ("[suppressContractions [z-a]]", "ends before its start"),
                         ("&a<*z-b", "ends before its start"),
                         ("&a<*-z", "empty relation"),
                         ("&a<*x-", "empty end of a range"),
                         ("&a<*\\uD7FF-\\uE001", "a surrogate is not a character"),
                         ("&a<\\uD800", "a surrogate is not a character"),
                         ("&a<x y", "unexpected 'y'"),
                         ("&a<x!", "unexpected '!'"),
                         ("&a<|x", "empty context"),
                         ("&a<x/", "empty expansion"),
                     })
            {
                ReplaceCollationRule(temporary, rules);
                try
                {
                    CollationTables.Generate(temporary.Root);
                }
                catch (FormatException error) when (error.Message.Contains(message, StringComparison.Ordinal))
                {
                    continue;
                }

                throw new InvalidOperationException($"the collation rule '{rules}' must fail with '{message}'");
            }
        });

        suite.Add("Policy.CollationDefaultNeedsRules", () =>
        {
            // 기본 종류를 적고 그 규칙을 빠뜨리면 루트 순서로 조용히 넘어가지 않는다.
            using TemporaryDirectory temporary = CopyCollationSources(options.Root);
            ReplaceCollationFile(temporary, "<defaultCollation>phonebook</defaultCollation>");
            IReadOnlyList<CheckFailure> failures = CollationTables.Check(temporary.Root);
            Verify.That(failures.Count == 1 && failures[0].Message.Contains("no rules of its default collation 'phonebook'", StringComparison.Ordinal),
                "a missing default collation escaped audit");
        });

        suite.Add("Policy.CollationRulesReadLikeIcu", () =>
        {
            // 관계 사이의 U+200E와 주석은 글자가 아니다(아랍어 규칙이 그렇게 적는다). U+3000과 escape로 적은 U+200E는 글자다.
            using TemporaryDirectory temporary = CopyCollationSources(options.Root);
            string Examples(string rules)
            {
                ReplaceCollationRule(temporary, rules);
                return CollationTables.Generate(temporary.Root).Examples;
            }

            string plain = Examples("&a<x<<y");
            Verify.Equal(plain, Examples("\u200E&\u200Ea\u200E<\u200Ex # <z\n<<\u200F y"), "pattern white space must not become text");
            Verify.Equal(plain, Examples("&a<*x<<'y'"), "a starred list and a quotation must read like single letters");
            Verify.That(plain != Examples("&a<x\u3000<<y"), "an ideographic space is a letter of the rule");
            Verify.That(plain != Examples("&a<x\\u200E<<y"), "an escaped mark is a letter of the rule");
        });
    }

    private const string CollationLibraryPath = ThirdPartyManifest.CoreThirdPartyRoot + "/" + CollationTables.LibraryName;
    private const string CollationRuleFile = "common/collation/fo.xml";
    private const string CollationRulePath = CollationLibraryPath + "/cldr-49.0.0/" + CollationRuleFile;

    private static TemporaryDirectory CopyCollationSources(string root)
    {
        var temporary = new TemporaryDirectory();
        foreach (string library in new[] { CollationTables.LibraryName, CldrTables.LibraryName, UnicodeTables.LibraryName })
        {
            string source = Path.Combine(root, ThirdPartyManifest.CoreThirdPartyRoot, library);
            foreach (string file in Directory.EnumerateFiles(source, "*", SearchOption.AllDirectories))
            {
                string relative = Path.GetRelativePath(root, file).Replace('\\', '/');
                Directory.CreateDirectory(Path.GetDirectoryName(temporary.FilePath(relative))!);
                File.Copy(file, temporary.FilePath(relative));
            }
        }

        return temporary;
    }

    private static void ReplaceCollationRule(TemporaryDirectory temporary, string rules) =>
        ReplaceCollationFile(temporary, $"<collation type=\"standard\"><cr><![CDATA[{rules}]]></cr></collation>");

    // 페로어 파일의 내용을 collations로 바꾸고 manifest의 해시를 맞춘다.
    private static void ReplaceCollationFile(TemporaryDirectory temporary, string collations)
    {
        string path = temporary.FilePath(CollationRulePath);
        string manifest = temporary.FilePath(CollationLibraryPath + "/ThirdParty.json");
        string before = Convert.ToHexStringLower(SHA256.HashData(File.ReadAllBytes(path)));
        File.WriteAllText(path, $"<ldml><collations>{collations}</collations></ldml>");
        string after = Convert.ToHexStringLower(SHA256.HashData(File.ReadAllBytes(path)));
        File.WriteAllText(manifest, File.ReadAllText(manifest).Replace(before, after, StringComparison.Ordinal));
    }
}

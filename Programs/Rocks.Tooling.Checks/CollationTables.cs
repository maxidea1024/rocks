using System.Security.Cryptography;
using System.Text;
using System.Xml;
using System.Xml.Linq;
using Rocks.Tooling.Common;

namespace Rocks.Tooling.Checks;

/// <summary>
/// CLDR 정렬 데이터(<c>Core/Source/ThirdParty/CldrCollation</c>)에서 Localization의 언어별 정렬 표(<see cref="OutputPath"/>)와 시험 자료
/// (<see cref="ExamplesOutputPath"/>)를 만든다. 언어 규칙을 여기서 모두 풀어 무게까지 매기므로 실행 중에는 표만 찾는다. 결과는 결정적이다
/// (정렬된 순회·고정 서식·LF). 정책 검사 <c>cldr-collation</c>은 저장소의 두 파일이 지금 원본으로 만든 결과와 byte 단위로 같은지 본다.
/// 설계: Docs/Design/Localization/05-Formatting.ko.md 5.11절.
/// </summary>
public static partial class CollationTables
{
    public const string LibraryName = "CldrCollation";
    public const string OutputPath = "Core/Source/Runtime/Localization/Private/CollationTables.generated.h";
    public const string ExamplesOutputPath = "Core/Source/Runtime/Localization/Tests/CollationExamples.generated.h";
    public const int GeneratorVersion = 1;

    /// <summary>표가 실행 파일에 더하는 크기의 상한이다(5.11절).</summary>
    public const int MaxTableBytes = 448 * 1024;

    private const string RuleId = "cldr-collation";
    private const string RootInput = "common/uca/allkeys_CLDR.txt";
    private const string RulesDirectory = "common/collation/";
    private const string RulesExtension = ".xml";
    private const string StandardType = "standard";
    private const string ProposedAlternate = "proposed";
    private const string ShortAlternate = "short";

    /// <summary>생성 결과다. 크기는 표가 차지하는 byte 수다.</summary>
    public sealed record Output(string Tables, string Examples, int TableBytes);

    /// <summary>원본에서 표와 시험 자료를 만든다. 원본이 계약과 다르면(<see cref="FormatException"/>) 표를 만들지 않는다.</summary>
    public static Output Generate(string root)
    {
        var sources = new Sources(root);
        UnicodeProperties unicode = UnicodeProperties.Load(root);
        RootOrder order = LoadRoot(sources.ReadLines(RootInput), unicode);
        SortedDictionary<string, Tailoring> tailorings = LoadTailorings(sources, order);
        SortedDictionary<string, string> index = BuildIndex(root, tailorings.Keys);
        Output output = Emit(sources, order, tailorings, index);
        return output.TableBytes <= MaxTableBytes
            ? output
            : throw new FormatException($"{LibraryName}: the tables take {output.TableBytes} bytes, more than {MaxTableBytes}");
    }

    /// <summary>저장소의 생성 파일이 원본으로 만든 결과와 같은지 본다(rule id <c>cldr-collation</c>).</summary>
    public static IReadOnlyList<CheckFailure> Check(string root)
    {
        string library = Path.Combine(Path.GetFullPath(root), ThirdPartyManifest.CoreThirdPartyRoot, LibraryName);
        if (!Directory.Exists(library))
        {
            return [];
        }

        Output output;
        try
        {
            output = Generate(root);
        }
        catch (Exception error) when (error is FormatException or IOException)
        {
            return [new(OutputPath, 0, RuleId, error.Message)];
        }

        var failures = new List<CheckFailure>();
        foreach ((string relative, string expected) in Files(output))
        {
            string path = Path.Combine(Path.GetFullPath(root), relative);
            if (!File.Exists(path))
            {
                failures.Add(new(relative, 0, RuleId, "generated collation tables are missing (run cldr-collation --write)"));
            }
            else if (File.ReadAllText(path, new UTF8Encoding(false)) != expected)
            {
                failures.Add(new(relative, 0, RuleId, "generated collation tables are stale or edited (run cldr-collation --write)"));
            }
        }

        return failures;
    }

    /// <summary>생성 결과를 쓴다(write가 false면 차이만 보고). 하나라도 바뀌었으면 true다.</summary>
    public static bool Run(string root, bool write)
    {
        bool changed = false;
        foreach ((string relative, string expected) in Files(Generate(root)))
        {
            string path = Path.Combine(Path.GetFullPath(root), relative);
            if (File.Exists(path) && File.ReadAllText(path, new UTF8Encoding(false)) == expected)
            {
                continue;
            }

            changed = true;
            if (write)
            {
                Directory.CreateDirectory(Path.GetDirectoryName(path)!);
                string temporary = path + ".tmp";
                File.WriteAllText(temporary, expected, new UTF8Encoding(false));
                File.Move(temporary, path, overwrite: true);
            }
        }

        return changed;
    }

    private static (string Path, string Text)[] Files(Output output) => [(OutputPath, output.Tables), (ExamplesOutputPath, output.Examples)];

    // manifest를 읽고 원본 파일을 해시 대조 뒤 돌려준다.
    private sealed class Sources
    {
        private readonly string _upstream;

        public Sources(string root)
        {
            string library = Path.Combine(Path.GetFullPath(root), ThirdPartyManifest.CoreThirdPartyRoot, LibraryName);
            Manifest = ThirdPartyManifest.Read(library);
            if (Manifest.Kind != ThirdPartyKind.Data)
            {
                throw new FormatException($"{LibraryName}: manifest must be a data library");
            }

            _upstream = Path.Combine(library, Manifest.UpstreamDirectory);
        }

        public ThirdPartyManifest Manifest { get; }

        public IEnumerable<string> RuleFiles => Manifest.Files.Keys
            .Where(name => name.StartsWith(RulesDirectory, StringComparison.Ordinal) && name.EndsWith(RulesExtension, StringComparison.Ordinal))
            .Order(StringComparer.Ordinal);

        public string[] ReadLines(string name) => Read(name).Split('\n').Select(line => line.TrimEnd('\r')).ToArray();

        public string Read(string name)
        {
            byte[] bytes = File.ReadAllBytes(Path.Combine(_upstream, name));
            return Manifest.Files.TryGetValue(name, out string? listed) && listed == Convert.ToHexStringLower(SHA256.HashData(bytes))
                ? new UTF8Encoding(false, true).GetString(bytes)
                : throw new FormatException($"{LibraryName}: {name} differs from the manifest SHA-256");
        }

        // 규칙 파일 전체를 대표하는 해시다(생성 헤더에 남긴다).
        public string RuleFilesHash() => Convert.ToHexStringLower(
            SHA256.HashData(Encoding.UTF8.GetBytes(string.Concat(RuleFiles.Select(name => $"{name} {Manifest.Files[name]}\n")))));
    }

    /// <summary>파일마다 기본 종류의 규칙을 푼다. 키는 CLDR id("zh-Hant")다. 규칙이 없거나 루트와 같으면 뺀다.</summary>
    private static SortedDictionary<string, Tailoring> LoadTailorings(Sources sources, RootOrder order)
    {
        var types = new Dictionary<string, Dictionary<string, string>>(StringComparer.Ordinal);
        var defaults = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (string name in sources.RuleFiles)
        {
            string id = name[RulesDirectory.Length..^RulesExtension.Length].Replace('_', '-');
            XElement collations = ParseXml(sources.Read(name), name).Element("collations") ??
                throw new FormatException($"{LibraryName}: {name} has no collations");
            if (collations.Element("defaultCollation") is { } chosen)
            {
                defaults.Add(id, chosen.Value.Trim());
            }

            types.Add(id, RulesByType(collations, name));
        }

        string Import(string tag)
        {
            // "zh-u-co-private-pinyin"은 그 언어의 종류, 확장이 없으면 standard다.
            string[] parts = tag.Split("-u-co-");
            string type = parts.Length == 2 ? parts[1] : StandardType;
            return parts.Length <= 2 && types.TryGetValue(parts[0], out Dictionary<string, string>? found) && found.TryGetValue(type, out string? text)
                ? text
                : throw new FormatException($"{LibraryName}: the import {tag} is not vendored");
        }

        var result = new SortedDictionary<string, Tailoring>(StringComparer.Ordinal);
        foreach ((string id, Dictionary<string, string> texts) in types.OrderBy(pair => pair.Key, StringComparer.Ordinal))
        {
            // 기본 종류는 자기 것 → 언어의 것 → standard다. 자기 파일에 그 종류가 없고 기본 종류만 따로 정했으면 언어의 규칙을 쓴다(zh-Hant의
            // stroke는 zh.xml에 있다). 둘 다 아니면 부모 언어와 같으므로 뺀다.
            string language = id.Split('-')[0];
            string type = defaults.TryGetValue(id, out string? own) ? own : defaults.GetValueOrDefault(language, StandardType);
            string? text = texts.GetValueOrDefault(type) ?? (own is null ? null : types[language].GetValueOrDefault(type));
            if (id == RootLocale)
            {
                continue;
            }

            if (text is null)
            {
                // 자기 기본 종류를 적은 언어의 규칙이 없으면 조용히 루트 순서가 되므로 멈춘다.
                if (own is not null)
                {
                    throw new FormatException($"{LibraryName}: {id} has no rules of its default collation '{type}'");
                }

                continue;
            }

            var rules = new RuleSet();
            new RuleParser(id, text, rules, Import).Parse();
            Tailoring tailoring = new Builder(id, order, rules).Build();
            CheckExamples(id, tailoring, order);
            if (tailoring.Mappings.Count != 0 || rules.ChangesComparison)
            {
                result.Add(id, tailoring);
            }
        }

        return result;
    }

    private const string RootLocale = "root";

    // 같은 종류가 여럿이면 짧은 것(alt="short" — 기본 한자)을 고르고 제안 단계(alt="proposed")는 쓰지 않는다(ICU 데이터와 같다).
    private static Dictionary<string, string> RulesByType(XElement collations, string name)
    {
        var result = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (IGrouping<string, XElement> type in collations.Elements("collation").GroupBy(element => Attribute(element, "type", name)))
        {
            XElement[] usable = type.Where(element => element.Attribute("alt")?.Value != ProposedAlternate).ToArray();
            if (usable.Length == 0)
            {
                continue;
            }

            XElement[] chosen = usable.Where(element => element.Attribute("alt")?.Value == ShortAlternate).ToArray();
            chosen = chosen.Length != 0 ? chosen : usable;
            if (chosen.Length != 1 || chosen[0].Attribute("alt") is { Value: not ShortAlternate })
            {
                throw new FormatException($"{LibraryName}: {name} has an ambiguous collation type {type.Key}");
            }

            result.Add(type.Key, string.Join('\n', chosen[0].Elements("cr").Select(rules => rules.Value)));
        }

        return result;
    }

    private static string Attribute(XElement element, string attribute, string name) =>
        element.Attribute(attribute)?.Value ?? throw new FormatException($"{LibraryName}: {name} has an element without '{attribute}'");

    private static XElement ParseXml(string text, string name)
    {
        try
        {
            // DOCTYPE의 DTD는 받지 않고 무시한다(이름만 있고 저장소에 없다).
            using var reader = XmlReader.Create(new StringReader(text), new XmlReaderSettings { DtdProcessing = DtdProcessing.Ignore, XmlResolver = null });
            return XElement.Load(reader);
        }
        catch (XmlException error)
        {
            throw new FormatException($"{LibraryName}: {name} is not valid XML ({error.Message})");
        }
    }

    // 비교형 키 → 규칙 id다. 정렬만의 부모(parentLocales의 collations)는 그 부모의 규칙을 가리키는 줄이 된다.
    private static SortedDictionary<string, string> BuildIndex(string root, IEnumerable<string> ids)
    {
        (Func<string, string?> matchKey, IReadOnlyDictionary<string, string> parents) = CldrTables.LoadCollationTags(root);
        var index = new SortedDictionary<string, string>(StringComparer.Ordinal);
        foreach (string id in ids)
        {
            string key = matchKey(id) ?? throw new FormatException($"{LibraryName}: {id} has no likely script");
            if (!index.TryAdd(key, id))
            {
                throw new FormatException($"{LibraryName}: {id} and {index[key]} share the key {key}");
            }
        }

        foreach ((string child, string parent) in parents)
        {
            string childKey = matchKey(child) ?? throw new FormatException($"{LibraryName}: {child} has no likely script");
            string parentKey = matchKey(parent) ?? throw new FormatException($"{LibraryName}: {parent} has no likely script");
            if (!index.TryGetValue(parentKey, out string? target) || (index.TryGetValue(childKey, out string? existing) && existing != target))
            {
                throw new FormatException($"{LibraryName}: the collation parent {parent} of {child} is missing or conflicts");
            }

            index[childKey] = target;
        }

        return index;
    }
}

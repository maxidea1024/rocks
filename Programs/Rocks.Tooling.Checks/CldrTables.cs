using System.Globalization;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.Tooling.Checks;

/// <summary>
/// CLDR 데이터(<c>Core/Source/ThirdParty/CldrData</c>)에서 Localization의 생성 표 둘을 만든다. 언어 태그 표(<see cref="OutputPath"/>):
/// likely subtags, parentLocales, 언어·문자 체계·지역·변이형 별칭(여러 subtag 별칭은 CldrTables.Aliases.cs). 태그는 32-bit 하나로 묶는다(언어 15 bit,
/// 문자 체계 번호 8 bit, 지역 번호 9 bit). 언어 규칙 표(<see cref="RulesOutputPath"/>, CldrTables.Rules.cs): 복수 규칙 함수와
/// 숫자 profile. 결과는 결정적이다(정렬된 순회·고정 서식·LF). 정책 검사 <c>cldr-tables</c>는 저장소의 두 파일이 지금 원본으로
/// 만든 결과와 byte 단위로 같은지 본다. 설계: Docs/Design/Localization/05-Formatting.ko.md 5.5절, 08-Runtime.ko.md 8.2절.
/// </summary>
public static partial class CldrTables
{
    public const string LibraryName = "CldrData";
    public const string OutputPath = "Core/Source/Runtime/Localization/Private/CldrTables.generated.h";
    public const int GeneratorVersion = 2;

    private const string RuleId = "cldr-tables";
    private const string LikelyInput = "cldr-core/supplemental/likelySubtags.json";
    private const string ParentInput = "cldr-core/supplemental/parentLocales.json";
    private const string AliasInput = "cldr-core/supplemental/aliases.json";
    private const string RootLanguage = "und";

    // 태그 한 개의 bit 배치(CultureTag.cpp와 같다 — 생성 헤더가 상수로 넘긴다).
    private const int MaxLanguageLetters = 3;
    private const int ScriptLetters = 4;
    private const int RegionCodeBytes = 3;
    private const int LanguageLetterBits = 5;
    private const int LanguageBits = MaxLanguageLetters * LanguageLetterBits;
    private const int ScriptBits = 8;
    private const int RegionBits = 9;
    private const int ScriptShift = RegionBits;
    private const int LanguageShift = RegionBits + ScriptBits;
    private const int MaxScripts = (1 << ScriptBits) - 1;
    private const int MaxRegions = (1 << RegionBits) - 1;

    /// <summary>원본에서 생성한 언어 태그 헤더 텍스트다. 원본이 계약과 다르면(<see cref="FormatException"/>) 표를 만들지 않는다.</summary>
    public static string Generate(string root) => Guarded(() =>
    {
        using var sources = new Sources(root);
        Data data = LoadTagData(sources);
        return Emit(sources.CldrVersion, sources.Hashes, data);
    });

    /// <summary>저장소의 생성 파일 셋(태그 표·규칙 표·시험 표)이 원본으로 만든 결과와 같은지 본다(rule id <c>cldr-tables</c>). 원본 오류는 하나로, 파일은 각각 알린다.</summary>
    public static IReadOnlyList<CheckFailure> Check(string root)
    {
        string library = Path.Combine(Path.GetFullPath(root), ThirdPartyManifest.CoreThirdPartyRoot, LibraryName);
        if (!Directory.Exists(library))
        {
            return [];
        }

        // 원본 오류는 처음 실패한 출력의 경로로 한 번만 알린다(같은 원본을 쓰는 뒤 출력도 같은 이유로 실패한다).
        var outputs = new List<(string Path, string Text)>();
        foreach ((string relative, Func<string> generate) in Generators(root))
        {
            try
            {
                outputs.Add((relative, generate()));
            }
            catch (Exception error) when (error is FormatException or IOException)
            {
                return [new(relative, 0, RuleId, error.Message)];
            }
        }

        var failures = new List<CheckFailure>();
        foreach ((string relative, string expected) in outputs)
        {
            string path = Path.Combine(Path.GetFullPath(root), relative);
            if (!File.Exists(path))
            {
                failures.Add(new(relative, 0, RuleId, "generated CLDR tables are missing (run cldr-tables --write)"));
            }
            else if (File.ReadAllText(path, new UTF8Encoding(false)) != expected)
            {
                failures.Add(new(relative, 0, RuleId, "generated CLDR tables are stale or edited (run cldr-tables --write)"));
            }
        }

        return failures;
    }

    /// <summary>생성 결과를 모두 쓴다(write가 false면 차이만 보고). 하나라도 바뀌었으면 true다.</summary>
    public static bool Run(string root, bool write)
    {
        bool changed = false;
        foreach ((string relative, Func<string> generate) in Generators(root))
        {
            string expected = generate();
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

    // 생성 파일과 만드는 함수다. 규칙 표와 시험 표는 같은 읽기 한 번으로 만든다.
    private static (string Path, Func<string> Generate)[] Generators(string root)
    {
        var rules = new Lazy<(string Rules, string Examples)>(() => BuildRules(root));
        return
        [
            (OutputPath, () => Generate(root)), (RulesOutputPath, () => rules.Value.Rules), (RuleExamplesOutputPath, () => rules.Value.Examples),
            (DatesOutputPath, () => GenerateDates(root)), (CurrenciesOutputPath, () => GenerateCurrencies(root)), (NamesOutputPath, () => GenerateNames(root)),
        ];
    }

    // JSON 모양이 기대와 다를 때 나는 예외를 생성 실패(FormatException)로 바꾼다.
    private static string Guarded(Func<string> generate)
    {
        try
        {
            return generate();
        }
        catch (KeyNotFoundException error)
        {
            throw new FormatException($"{LibraryName}: missing JSON member ({error.Message})");
        }
        catch (InvalidOperationException error)
        {
            throw new FormatException($"{LibraryName}: unexpected JSON shape ({error.Message})");
        }
    }

    // 언어 태그 표의 원본 셋을 읽는다(규칙 표도 비교형 키를 만들려고 쓴다).
    private static Data LoadTagData(Sources sources)
    {
        JsonElement likely = Supplemental(sources.Load(LikelyInput), LikelyInput, sources.CldrVersion).GetProperty("likelySubtags");
        JsonElement parents = Supplemental(sources.Load(ParentInput), ParentInput, sources.CldrVersion).GetProperty("parentLocales")
            .GetProperty("parentLocale");
        JsonElement aliases = Supplemental(sources.Load(AliasInput), AliasInput, sources.CldrVersion).GetProperty("metadata")
            .GetProperty("alias");
        return BuildData(likely, parents, aliases);
    }

    // manifest를 읽고 원본 파일을 해시 대조 뒤 JSON으로 연다. 연 문서는 Dispose 때 닫는다.
    private sealed class Sources : IDisposable
    {
        private readonly List<JsonDocument> documents = [];

        public Sources(string root)
        {
            string library = Path.Combine(Path.GetFullPath(root), ThirdPartyManifest.CoreThirdPartyRoot, LibraryName);
            Manifest = ThirdPartyManifest.Read(library);
            if (Manifest.Kind != ThirdPartyKind.Data)
            {
                throw new FormatException($"{LibraryName}: manifest must be a data library");
            }

            Upstream = Path.Combine(library, Manifest.UpstreamDirectory);
            CldrVersion = Manifest.Version.Split('.')[0];
        }

        public ThirdPartyManifest Manifest { get; }

        public string Upstream { get; }

        public string CldrVersion { get; }

        public SortedDictionary<string, string> Hashes { get; } = new(StringComparer.Ordinal);

        public JsonElement Load(string name)
        {
            byte[] bytes = File.ReadAllBytes(Path.Combine(Upstream, name));
            string hash = Convert.ToHexStringLower(SHA256.HashData(bytes));
            if (!Manifest.Files.TryGetValue(name, out string? listed) || listed != hash)
            {
                throw new FormatException($"{LibraryName}: {name} differs from the manifest SHA-256");
            }

            Hashes[name] = hash;
            try
            {
                JsonDocument document = JsonDocument.Parse(bytes);
                documents.Add(document);
                return document.RootElement;
            }
            catch (JsonException error)
            {
                throw new FormatException($"{LibraryName}: {name} is not valid JSON ({error.Message})");
            }
        }

        public void Dispose()
        {
            foreach (JsonDocument document in documents)
            {
                document.Dispose();
            }
        }
    }

    private sealed record Tag(string Language, string Script, string Region);

    private sealed class Data
    {
        public readonly SortedDictionary<string, Tag> Likely = new(StringComparer.Ordinal);
        public readonly SortedDictionary<string, Tag> Parents = new(StringComparer.Ordinal);
        public readonly SortedDictionary<string, Tag> LanguageAliases = new(StringComparer.Ordinal);
        public readonly SortedDictionary<string, string> TerritoryAliases = new(StringComparer.Ordinal);
        public readonly SortedDictionary<string, string[]> TerritoryChoices = new(StringComparer.Ordinal);
        public readonly SortedDictionary<string, string> PrefixAliases = new(StringComparer.Ordinal);
        public readonly SortedDictionary<string, string> ScriptAliases = new(StringComparer.Ordinal);
        public readonly SortedDictionary<string, string> VariantAliases = new(StringComparer.Ordinal);
        public readonly List<LanguageRule> LanguageRules = [];
        public string[] Scripts = [];
        public string[] Regions = [];
        public int MaxParentDepth;
    }

    private static JsonElement Supplemental(JsonElement document, string name, string cldrVersion)
    {
        JsonElement supplemental = document.GetProperty("supplemental");
        string? version = supplemental.GetProperty("version").GetProperty("_cldrVersion").GetString();
        if (version != cldrVersion)
        {
            throw new FormatException($"{LibraryName}: {name} is CLDR {version}, the manifest says {cldrVersion}");
        }

        return supplemental;
    }

    private static Data BuildData(JsonElement likely, JsonElement parents, JsonElement aliases)
    {
        var data = new Data();
        foreach (JsonProperty entry in likely.EnumerateObject())
        {
            Tag value = ParseTag(Text(entry.Value), LikelyInput);
            // 값의 언어가 und인 항목도 있다(쓰는 언어가 알려지지 않은 문자 체계 — und-Cpmn -> und-Cpmn-CY).
            if (value.Script.Length == 0 || value.Region.Length == 0)
            {
                throw new FormatException($"{LibraryName}: likely subtags value {Text(entry.Value)} is not a full tag");
            }

            data.Likely.Add(Canonical(ParseTag(entry.Name, LikelyInput)), value);
        }

        foreach (JsonProperty entry in parents.EnumerateObject())
        {
            data.Parents.Add(Canonical(ParseTag(entry.Name, ParentInput)), ParseTag(Text(entry.Value), ParentInput));
        }

        data.MaxParentDepth = ParentDepth(data.Parents);
        foreach (JsonProperty entry in aliases.GetProperty("languageAlias").EnumerateObject())
        {
            // 여러 subtag 키는 LoadExtraAliases가 읽는다.
            if (entry.Name.Contains('-', StringComparison.Ordinal))
            {
                continue;
            }

            string replacement = Text(entry.Value.GetProperty("_replacement"));
            if (replacement.Contains(' ', StringComparison.Ordinal))
            {
                throw new FormatException($"{LibraryName}: language alias {entry.Name} has several replacements");
            }

            CheckLanguage(entry.Name, AliasInput);
            data.LanguageAliases.Add(entry.Name, ParseTag(replacement, AliasInput));
        }

        foreach (JsonProperty entry in aliases.GetProperty("territoryAlias").EnumerateObject())
        {
            // ISO alpha-3 키(USA)는 BCP 47 지역 문법(2 글자·3 숫자)이 아니라 태그에 나올 수 없다.
            if (entry.Name.Length == 3 && entry.Name.All(char.IsAsciiLetterUpper))
            {
                continue;
            }

            CheckRegion(entry.Name, AliasInput);
            string[] replacements = Text(entry.Value.GetProperty("_replacement")).Split(' ');
            foreach (string replacement in replacements)
            {
                CheckRegion(replacement, AliasInput);
            }

            // 갈라진 나라(YU)는 대체가 여럿이다. 태그의 언어로 고른다.
            if (replacements.Length > 1)
            {
                data.TerritoryChoices.Add(entry.Name, replacements);
            }
            else
            {
                data.TerritoryAliases.Add(entry.Name, replacements[0]);
            }
        }

        LoadExtraAliases(data, aliases);

        var scripts = new SortedSet<string>(StringComparer.Ordinal);
        var regions = new SortedSet<string>(StringComparer.Ordinal);
        foreach (Tag tag in data.Likely.Keys.Select(key => ParseTag(key, LikelyInput))
                     .Concat(data.Parents.Keys.Select(key => ParseTag(key, ParentInput)))
                     .Concat(data.Likely.Values).Concat(data.Parents.Values).Concat(data.LanguageAliases.Values))
        {
            if (tag.Script.Length != 0)
            {
                scripts.Add(tag.Script);
            }

            if (tag.Region.Length != 0)
            {
                regions.Add(tag.Region);
            }
        }

        regions.UnionWith(data.TerritoryAliases.Values);
        if (scripts.Count > MaxScripts || regions.Count > MaxRegions)
        {
            throw new FormatException(
                $"{LibraryName}: {scripts.Count} scripts and {regions.Count} regions exceed the packed tag limits {MaxScripts} and {MaxRegions}");
        }

        data.Scripts = scripts.OrderBy(PackCode).ToArray();
        data.Regions = regions.OrderBy(PackCode).ToArray();
        return data;
    }

    private static string Text(JsonElement element) =>
        element.ValueKind == JsonValueKind.String ? element.GetString()! : throw new FormatException($"{LibraryName}: expected a JSON string");

    // language[-Script][-Region]만 받는다(표에 변이형이 없다 — 있으면 표 형식이 바뀐 것이다).
    private static Tag ParseTag(string text, string source)
    {
        string[] parts = text.Split('-');
        CheckLanguage(parts[0], source);
        string script = "";
        string region = "";
        int index = 1;
        if (index < parts.Length && parts[index].Length == ScriptLetters)
        {
            script = parts[index++];
            if (!(char.IsAsciiLetterUpper(script[0]) && script[1..].All(char.IsAsciiLetterLower)))
            {
                throw new FormatException($"{LibraryName}: {source} has a bad script in {text}");
            }
        }

        if (index < parts.Length)
        {
            region = parts[index++];
            CheckRegion(region, source);
        }

        if (index != parts.Length)
        {
            throw new FormatException($"{LibraryName}: {source} tag {text} is not language[-Script][-Region]");
        }

        return new Tag(parts[0], script, region);
    }

    private static void CheckLanguage(string language, string source)
    {
        if (language.Length is < 2 or > MaxLanguageLetters || !language.All(char.IsAsciiLetterLower))
        {
            throw new FormatException($"{LibraryName}: {source} language {language} is not 2-3 lowercase letters");
        }
    }

    private static void CheckRegion(string region, string source)
    {
        bool letters = region.Length == 2 && region.All(char.IsAsciiLetterUpper);
        bool digits = region.Length == 3 && region.All(char.IsAsciiDigit);
        if (!letters && !digits)
        {
            throw new FormatException($"{LibraryName}: {source} region {region} is not 2 letters or 3 digits");
        }
    }

    private static string Canonical(Tag tag) =>
        string.Join('-', new[] { tag.Language, tag.Script, tag.Region }.Where(part => part.Length != 0));

    // parent를 키로 다시 따라가 고리가 없는지 보고 가장 깊은 이동 수를 돌려준다(und로 끝나는 이동은 세지 않는다).
    // C++가 이 값으로 MaxCultureChainSteps가 넉넉한지 static_assert한다.
    private static int ParentDepth(SortedDictionary<string, Tag> parents)
    {
        int deepest = 0;
        foreach (string start in parents.Keys)
        {
            var seen = new HashSet<string>(StringComparer.Ordinal) { start };
            string current = start;
            int depth = 0;
            while (parents.TryGetValue(current, out Tag? parent) && parent.Language != RootLanguage)
            {
                current = Canonical(parent);
                ++depth;
                if (!seen.Add(current))
                {
                    throw new FormatException($"{LibraryName}: parentLocales cycle through {start}");
                }
            }

            deepest = Math.Max(deepest, depth);
        }

        return deepest;
    }

    private static uint PackLanguage(string language)
    {
        uint value = 0;
        for (int index = 0; index < MaxLanguageLetters; ++index)
        {
            uint letter = index < language.Length ? (uint)(language[index] - 'a' + 1) : 0u;
            value = (value << LanguageLetterBits) | letter;
        }

        return value;
    }

    // 문자 체계는 4 글자, 지역은 2 글자 또는 3 숫자다. 첫 글자가 높은 byte다(그래서 수치 순 = 글자 순).
    private static uint PackCode(string code)
    {
        uint value = 0;
        int width = code.Length == ScriptLetters ? ScriptLetters : RegionCodeBytes;
        for (int index = 0; index < width; ++index)
        {
            value = (value << 8) | (index < code.Length ? code[index] : 0u);
        }

        return value;
    }

    private static uint PackTag(Data data, Tag tag)
    {
        uint script = tag.Script.Length == 0 ? 0u : CodeNumber(data.Scripts, tag.Script);
        uint region = tag.Region.Length == 0 ? 0u : CodeNumber(data.Regions, tag.Region);
        return (PackLanguage(tag.Language) << LanguageShift) | (script << ScriptShift) | region;
    }

    // 코드 번호(목록 위치 + 1)다. 목록에 없으면 표가 subtag를 조용히 잃으므로 실패한다.
    private static uint CodeNumber(string[] codes, string code)
    {
        int index = Array.IndexOf(codes, code);
        return index < 0 ? throw new FormatException($"{LibraryName}: code {code} is missing from the code list") : (uint)index + 1;
    }

    private static string Emit(string version, IReadOnlyDictionary<string, string> hashes, Data data)
    {
        static string Hex(uint value) => $"0x{value:X8}u";
        static IEnumerable<string> Pairs(IEnumerable<(uint Key, uint Value)> pairs)
        {
            (uint Key, uint Value)[] sorted = pairs.OrderBy(pair => pair.Key).ToArray();
            for (int index = 1; index < sorted.Length; ++index)
            {
                if (sorted[index - 1].Key == sorted[index].Key)
                {
                    throw new FormatException($"{LibraryName}: two entries pack to the key {Hex(sorted[index].Key)}");
                }
            }

            return sorted.Select(pair => $"{{{Hex(pair.Key)}, {Hex(pair.Value)}}}");
        }

        var text = new StringBuilder();
        void Line(string value = "") => text.Append(value).Append('\n');
        Line("// Generated file. Do not edit by hand: Rocks.ToolTests cldr-tables --root . --write");
        Line($"// CLDR {version}, generator version {GeneratorVersion}. Source SHA-256:");
        // 경로와 해시를 한 줄에 두면 clang-format 열 한도(100)를 넘어 두 줄로 쓴다.
        foreach ((string name, string hash) in hashes)
        {
            Line($"//   {name}");
            Line($"//     {hash}");
        }

        Line("#pragma once");
        Line();
        Line("#include <Base/Types.h>");
        Line();
        Line("namespace rocks::detail::cldr {");
        Line();
        Line($"inline constexpr char CldrVersion[] = \"{version}\";");
        Line();
        Line("// Packed tag: language letters (a = 1 .. z = 26, 0 = none, first letter highest) in bits");
        Line($"// {LanguageShift}-{LanguageShift + LanguageBits - 1}, script number in bits {ScriptShift}-{ScriptShift + ScriptBits - 1}, region number in bits 0-{RegionBits - 1}.");
        Line("// A number is the position in ScriptCodes or RegionCodes plus 1; 0 means the subtag is absent.");
        Line($"inline constexpr uint32 LanguageLetterBits = {LanguageLetterBits};");
        Line($"inline constexpr uint32 TagLanguageShift = {LanguageShift};");
        Line($"inline constexpr uint32 TagScriptShift = {ScriptShift};");
        Line($"inline constexpr uint32 TagScriptMask = 0x{MaxScripts:X}u;");
        Line($"inline constexpr uint32 TagRegionMask = 0x{MaxRegions:X}u;");
        Line("// Deepest parentLocales walk (key to key, und excluded).");
        Line($"inline constexpr usize MaxParentDepth = {data.MaxParentDepth.ToString(CultureInfo.InvariantCulture)};");
        Line();
        Line("struct TagPair {");
        Line("    uint32 key;");
        Line("    uint32 value;");
        Line("};");
        Line();
        Line("struct TextPair {");
        Line("    const char* from;");
        Line("    const char* to;");
        Line("};");
        Line();
        Line($"inline constexpr usize LanguageRuleVariants = {MaxRuleVariants};");
        Line();
        Line("struct LanguageRule {");
        Line("    const char* language;");
        Line("    const char* region;");
        Line("    const char* variants[LanguageRuleVariants];");
        Line("    const char* toLanguage;");
        Line("    const char* toScript;");
        Line("    const char* toRegion;");
        Line("    const char* toVariant;");
        Line("};");
        Line();
        Line("struct TerritoryChoice {");
        Line("    uint32 key;");
        Line("    uint16 first;");
        Line("    uint16 count;");
        Line("};");
        Line();
        Line("// clang-format off");
        Line("// Script codes (4 ASCII bytes, first letter in the high byte), sorted.");
        EmitArray(text, "uint32", "ScriptCodes", data.Scripts.Select(code => Hex(PackCode(code))), 8);
        Line("// Region codes (2 letters or 3 digits, first character in bits 16-23), sorted.");
        EmitArray(text, "uint32", "RegionCodes", data.Regions.Select(code => Hex(PackCode(code))), 8);
        Line("// Likely subtags: packed source tag -> packed full tag, sorted by key.");
        EmitArray(text, "TagPair", "LikelySubtags",
            Pairs(data.Likely.Select(pair => (PackTag(data, ParseTag(pair.Key, LikelyInput)), PackTag(data, pair.Value)))), 4);
        Line("// Parent locales: packed tag -> packed parent tag (language und = root), sorted by key.");
        EmitArray(text, "TagPair", "ParentLocales",
            Pairs(data.Parents.Select(pair => (PackTag(data, ParseTag(pair.Key, ParentInput)), PackTag(data, pair.Value)))), 4);
        Line("// Single-subtag language aliases: packed language (bits 0-14) -> packed replacement tag, sorted by key.");
        EmitArray(text, "TagPair", "LanguageAliases",
            Pairs(data.LanguageAliases.Select(pair => (PackLanguage(pair.Key), PackTag(data, pair.Value)))), 4);
        Line("// Territory aliases with one replacement: region code (as RegionCodes) -> region number, sorted by key.");
        EmitArray(text, "TagPair", "TerritoryAliases",
            Pairs(data.TerritoryAliases.Select(pair => (PackCode(pair.Key), CodeNumber(data.Regions, pair.Value)))), 4);
        EmitExtraAliases(text, data);
        Line("// clang-format on");
        Line();
        Line("} // namespace rocks::detail::cldr");
        return text.ToString();
    }

    private static void EmitArray(StringBuilder text, string type, string name, IEnumerable<string> values, int perLine)
    {
        string[] items = values.ToArray();
        text.Append($"inline constexpr {type} {name}[] = {{\n");
        for (int index = 0; index < items.Length; index += perLine)
        {
            text.Append("    ").Append(string.Join(", ", items.Skip(index).Take(perLine))).Append(",\n");
        }

        text.Append("};\n");
        text.Append($"inline constexpr usize {name}Count = {items.Length.ToString(CultureInfo.InvariantCulture)};\n\n");
    }
}

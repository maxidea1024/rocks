using System.Text;
using System.Text.Json;

namespace Rocks.Tooling.Checks;

/// <summary>
/// 언어 태그 표의 별칭 가운데 태그 하나로 묶이지 않는 것이다(8.2절 LZ15, UTS #35 부록 C): 여러 subtag 언어 별칭(<c>zh-hakka</c> →
/// <c>hak</c>), 문법 밖 꼴(<c>zh-min-nan</c>·<c>i-klingon</c>), 문자 체계·변이형 별칭, 대체가 여럿인 지역. 글자는 모두 소문자로 내보낸다.
/// </summary>
public static partial class CldrTables
{
    private const string PrivateUseMark = "-x-";
    private const int MaxRuleVariants = 2;
    private const int MinVariantLetters = 5;
    private const int MaxSubtagLetters = 8;

    /// <summary>문법에 맞는 언어 별칭 하나다. 빈 <paramref name="Language"/>는 모든 언어(<c>und-…</c> 키)다.</summary>
    private sealed record LanguageRule(string Language, string Region, string[] Variants, Tag Target, string TargetVariant)
    {
        // 많은 필드를 보는 규칙이 먼저이고, 같으면 언어를 적은 규칙이 먼저다.
        public int Fields => (Language.Length == 0 ? 0 : 1) + (Region.Length == 0 ? 0 : 1) + Variants.Length;
    }

    private static string Replacement(JsonProperty entry) => Text(entry.Value.GetProperty("_replacement"));

    private static bool IsVariant(string subtag) =>
        subtag.All(char.IsAsciiLetterOrDigit) &&
        (subtag.Length is >= MinVariantLetters and <= MaxSubtagLetters || (subtag.Length == ScriptLetters && char.IsAsciiDigit(subtag[0])));

    private static bool IsRegion(string subtag) =>
        (subtag.Length == 2 && subtag.All(char.IsAsciiLetter)) || (subtag.Length == 3 && subtag.All(char.IsAsciiDigit));

    // 키가 language[-Region][-variant…]이면 규칙으로, 아니면(문법 밖) 앞부분 바꾸기로 넣는다. 사용 범위(-x-)로 바꾸는 별칭
    // (zh-min·i-default)은 CultureTag가 담을 수 없어 넣지 않는다 — 그 태그는 지금처럼 거부된다.
    private static void AddLanguageRule(Data data, string key, string replacement)
    {
        if (replacement.Contains(PrivateUseMark, StringComparison.Ordinal))
        {
            return;
        }

        string[] parts = key.Split('-');
        int at = 1;
        string region = at < parts.Length && IsRegion(parts[at]) ? parts[at++] : "";
        string[] variants = parts[at..];
        if (parts[0].Length is < 2 or > MaxLanguageLetters || !variants.All(IsVariant))
        {
            data.PrefixAliases.Add(key.ToLowerInvariant(), replacement.ToLowerInvariant());
            return;
        }

        CheckLanguage(parts[0], AliasInput);
        if (variants.Length > MaxRuleVariants)
        {
            throw new FormatException($"{LibraryName}: language alias {key} has more than {MaxRuleVariants} variants");
        }

        // 대체는 language[-Script][-Region]이고 끝에 변이형 하나가 붙을 수 있다(und-alalc97).
        string[] target = replacement.Split('-');
        string targetVariant = target.Length > 1 && IsVariant(target[^1]) ? target[^1] : "";
        Tag tag = ParseTag(targetVariant.Length == 0 ? replacement : string.Join('-', target[..^1]), AliasInput);
        bool anyLanguage = parts[0] == RootLanguage;
        if (anyLanguage != (tag.Language == RootLanguage))
        {
            throw new FormatException($"{LibraryName}: language alias {key} -> {replacement} mixes und and a language");
        }

        data.LanguageRules.Add(new LanguageRule(anyLanguage ? "" : parts[0], region, variants, tag, targetVariant));
    }

    private static void LoadExtraAliases(Data data, JsonElement aliases)
    {
        foreach (JsonProperty entry in aliases.GetProperty("languageAlias").EnumerateObject())
        {
            if (entry.Name.Contains('-', StringComparison.Ordinal))
            {
                AddLanguageRule(data, entry.Name, Replacement(entry));
            }
        }

        foreach (JsonProperty entry in aliases.GetProperty("scriptAlias").EnumerateObject())
        {
            string replacement = Replacement(entry);
            if (entry.Name.Length != ScriptLetters || replacement.Length != ScriptLetters)
            {
                throw new FormatException($"{LibraryName}: script alias {entry.Name} -> {replacement} is not a pair of scripts");
            }

            data.ScriptAliases.Add(entry.Name.ToLowerInvariant(), replacement.ToLowerInvariant());
        }

        foreach (JsonProperty entry in aliases.GetProperty("variantAlias").EnumerateObject())
        {
            string replacement = Replacement(entry);
            if (!IsVariant(entry.Name) || !IsVariant(replacement))
            {
                throw new FormatException($"{LibraryName}: variant alias {entry.Name} -> {replacement} is not a pair of variants");
            }

            data.VariantAliases.Add(entry.Name, replacement);
        }

        CheckAliasesSettle(data);
    }

    // 별칭을 한 번 바꾼 결과가 다시 별칭이면 C++의 한 번 훑기로는 끝나지 않는다. 지금 원본에는 없다.
    private static void CheckAliasesSettle(Data data)
    {
        IEnumerable<Tag> results = data.LanguageAliases.Values.Concat(data.LanguageRules.Select(rule => rule.Target));
        foreach (Tag result in results)
        {
            if (data.LanguageAliases.ContainsKey(result.Language) || data.TerritoryAliases.ContainsKey(result.Region) ||
                data.TerritoryChoices.ContainsKey(result.Region) || data.ScriptAliases.ContainsKey(result.Script.ToLowerInvariant()))
            {
                throw new FormatException($"{LibraryName}: the alias result {Canonical(result)} is an alias itself");
            }
        }

        // C++는 맞는 규칙이 없을 때까지 되풀이한다. 규칙마다 칸이 줄고(변이형을 넣으면 하나 이상 뺀다), 넣은 칸이 다른 규칙을 부르지 않아야
        // 끝나고 변이형 자리도 넘지 않는다.
        LanguageRule? endless = data.LanguageRules.FirstOrDefault(rule =>
            (rule.TargetVariant.Length != 0 && (rule.Variants.Length == 0 || data.LanguageRules.Any(other => other.Variants.Contains(rule.TargetVariant)))) ||
            (rule.Target.Region.Length != 0 && data.LanguageRules.Any(other => other.Region == rule.Target.Region)));
        if (endless is not null)
        {
            throw new FormatException($"{LibraryName}: the language alias {endless.Language}-{endless.Region}-{string.Join('-', endless.Variants)} " +
                "can trigger a rule again");
        }

        string? territory = data.TerritoryAliases.Values.Concat(data.TerritoryChoices.Values.SelectMany(list => list))
            .FirstOrDefault(region => data.TerritoryAliases.ContainsKey(region) || data.TerritoryChoices.ContainsKey(region));
        // 변이형 별칭은 규칙을 다 본 뒤에 바꾼다.
        string? variant = data.VariantAliases.Values.FirstOrDefault(value => data.LanguageRules.Any(rule => rule.Variants.Contains(value)));
        string? code = data.ScriptAliases.Values.FirstOrDefault(data.ScriptAliases.ContainsKey) ??
            data.VariantAliases.Values.FirstOrDefault(data.VariantAliases.ContainsKey);
        if ((territory ?? variant ?? code) is { } chained)
        {
            throw new FormatException($"{LibraryName}: the alias result {chained} is an alias itself");
        }
    }

    private static void EmitExtraAliases(StringBuilder text, Data data)
    {
        static string Quote(string value) => $"\"{value.ToLowerInvariant()}\"";
        static string VariantAt(LanguageRule rule, int index) => Quote(index < rule.Variants.Length ? rule.Variants[index] : "");
        text.Append("// Aliases below are lowercase text. Leading subtags outside the CultureTag grammar -> replacement text,\n");
        text.Append("// longest first.\n");
        EmitArray(text, "TextPair", "PrefixAliases",
            data.PrefixAliases.OrderByDescending(pair => pair.Key.Count(letter => letter == '-')).ThenBy(pair => pair.Key, StringComparer.Ordinal)
                .Select(pair => $"{{{Quote(pair.Key)}, {Quote(pair.Value)}}}"), 3);
        text.Append("// Multi-subtag language aliases, most fields first: language (\"\" = any), region, variants -> language\n");
        text.Append("// (\"\" = keep), script, region, variant.\n");
        EmitArray(text, "LanguageRule", "LanguageRules",
            data.LanguageRules.OrderByDescending(rule => rule.Fields).ThenBy(rule => rule.Language.Length == 0)
                .ThenBy(rule => $"{rule.Language}-{rule.Region}-{string.Join('-', rule.Variants)}", StringComparer.Ordinal)
                .Select(rule =>
                    $"{{{Quote(rule.Language)}, {Quote(rule.Region)}, {{{VariantAt(rule, 0)}, {VariantAt(rule, 1)}}}, " +
                    $"{Quote(rule.Language.Length == 0 ? "" : rule.Target.Language)}, {Quote(rule.Target.Script)}, {Quote(rule.Target.Region)}, {Quote(rule.TargetVariant)}}}"), 1);
        EmitArray(text, "TextPair", "ScriptAliases", data.ScriptAliases.Select(pair => $"{{{Quote(pair.Key)}, {Quote(pair.Value)}}}"), 3);
        EmitArray(text, "TextPair", "VariantAliases", data.VariantAliases.Select(pair => $"{{{Quote(pair.Key)}, {Quote(pair.Value)}}}"), 3);

        // 대체가 여럿인 지역: 언어의 대표 지역이 목록에 있으면 그것, 없으면 첫 값이다(UTS #35).
        var regions = new List<string>();
        var choices = new List<string>();
        foreach ((string region, string[] list) in data.TerritoryChoices.OrderBy(pair => PackCode(pair.Key)))
        {
            choices.Add($"{{0x{PackCode(region):X8}u, {regions.Count}, {list.Length}}}");
            regions.AddRange(list.Select(value => $"0x{PackCode(value):X8}u"));
        }

        text.Append("// Territories with several replacements: region code -> range of TerritoryChoiceRegions, sorted by key.\n");
        EmitArray(text, "TerritoryChoice", "TerritoryChoices", choices, 4);
        EmitArray(text, "uint32", "TerritoryChoiceRegions", regions, 8);
    }
}

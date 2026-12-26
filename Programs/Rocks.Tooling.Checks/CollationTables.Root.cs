using System.Globalization;

namespace Rocks.Tooling.Checks;

public static partial class CollationTables
{
    // 무게의 자리다(5.11절 "무게", TextCollator.cpp와 같다 — 생성 헤더가 상수로 넘긴다). 루트의 무게는 순위에 빈 자리를 붙인 값이다.
    private const int PrimaryShift = 16;
    private const int SecondaryShift = 7;
    private const int TertiaryShift = 9;
    private const int CaseShift = 14;
    private const uint UpperCaseBits = 2;
    private const uint MixedCaseBits = 1;

    // 첫 순위가 common 무게다. 그 아래 자리는 "[before 2]"·"[before 3]"이 쓴다(BeforeWeight가 그 경계).
    private const ushort CommonSecondary = 1 << SecondaryShift;
    private const ushort CommonTertiary = 1 << TertiaryShift;
    private const ushort BeforeWeight = 1;

    // 둘째 무게뿐인 요소(결합 부호)의 무게는 여기서 시작한다. common과의 사이가 넓은 것은 한국어 한자가 자모 하나 뒤에 수백 자씩 오기
    // 때문이다("&구<<*丘久…"). 첫 자리는 비워 두고 "&[…ignorable]<<X"가 쓴다.
    private const ushort IgnorableSecondaryBase = 0x4000;
    private const int TertiaryLimit = 1 << CaseShift;

    // 둘째 무게까지 없는 요소의 셋째 무게다. 다른 요소의 셋째 무게보다 모두 커야 한다. 루트에는 이런 글자가 없지만 규칙이 그 자리를
    // 가리키므로([first/last secondary ignorable]) 가상의 요소 하나를 둔다(CLDR FractionalUCA.txt도 그렇다).
    private const ushort IgnorableTertiary = TertiaryLimit - CommonTertiary;
    private const ushort FirstIgnorableTertiary = IgnorableTertiary - CommonTertiary;

    // 암시 무게: 표에 없는 글자는 부류와 코드 포인트가 첫째 무게다. 한자 규칙은 HanBoundary 자리를 쓴다.
    private const uint ImplicitBase = 0xE0000000;
    private const int ImplicitClassShift = 21;
    private const uint TrailingBase = 0xFC000000;
    private const int LastRootRank = (int)(ImplicitBase >> PrimaryShift) - 1;

    private enum ImplicitClass
    {
        TangutIdeographs,
        TangutComponents,
        Nushu,
        KhitanSmallScript,
        Jurchen,
        Seal,
        HanBoundary,
        HanCore,
        HanExtensions,
        Unassigned
    }

    private const uint HanBoundary = ImplicitBase | ((uint)ImplicitClass.HanBoundary << ImplicitClassShift);
    private const uint UnassignedStart = ImplicitBase | ((uint)ImplicitClass.Unassigned << ImplicitClassShift);

    // UCA 7.3.1절 표에서 대문자(큰 가나 포함) 꼴인 셋째 무게다. FractionalUCA.txt의 case bit와 모든 항목이 같다(2026-12-26 대조).
    private static readonly int[] UpperTertiaries = [0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0E, 0x11, 0x12, 0x1D];

    private const int RawCommonSecondary = 0x20;
    private const int RawCommonTertiary = 0x02;
    private const int RawFirstImplicit = 0xFB00;
    private const int RawFirstTrailing = 0xFC00;
    private const int RawImplicitBlockSize = 0x8000;
    private const int RawImplicitBlockBits = 15;
    private const int LastPoint = 0x10FFFF;

    /// <summary>정렬 요소 하나다. 언어 규칙을 푸는 동안에는 무게 대신 자리(<see cref="Node"/>)를 가진다.</summary>
    private readonly record struct Element(uint Primary, ushort Secondary, ushort Tertiary, uint Case, Node? Node = null,
        Strength NodeStrength = Strength.Identical)
    {
        public Strength Strength => this switch
        {
            { Node: not null } => NodeStrength,
            { Primary: not 0 } => Strength.Primary,
            { Secondary: not 0 } => Strength.Secondary,
            { Tertiary: not 0 } => Strength.Tertiary,
            _ => Strength.Identical
        };

        public ushort TertiaryWithCase => (ushort)(Tertiary | (Case << CaseShift));
    }

    /// <summary>글자 하나로 시작하는 대응이다. 앞 문맥과 뒤따르는 글자(축약)가 맞을 때 쓴다.</summary>
    private sealed record Mapping(int[] Prefix, int[] Suffix, Element[] Elements)
    {
        public bool IsPlain => Prefix.Length == 0 && Suffix.Length == 0;

        public bool HasSameContext(Mapping other) => Prefix.SequenceEqual(other.Prefix) && Suffix.SequenceEqual(other.Suffix);
    }

    /// <summary>문자 체계(또는 기호 묶음) 하나의 첫째 무게 구간이다. <c>reorder</c>가 옮기는 단위다.</summary>
    private sealed record Group(string Code, uint First, uint Limit);

    private sealed class RootOrder
    {
        /// <summary>글자마다의 대응이다. 문맥이 긴 것이 앞이다(<see cref="SortContexts"/>).</summary>
        public readonly SortedDictionary<int, List<Mapping>> Mappings = new();

        /// <summary>첫째 무게 전부다(묶음 경계 포함, 오름차순).</summary>
        public readonly List<uint> Primaries = new();

        public readonly List<Group> Groups = new();

        /// <summary>(첫째, 둘째) 무게마다 쓰인 셋째 무게다.</summary>
        public readonly Dictionary<(uint, ushort), SortedSet<ushort>> Tertiaries = new();

        public readonly SortedSet<ushort> IgnorableSecondaries = new();

        /// <summary>셋째 무게의 순위가 대문자 꼴인지의 bit다.</summary>
        public uint UpperTertiaryRanks;

        public uint VariableFirst;
        public uint VariableLimit;
        public required UnicodeProperties Unicode;

        public static ImplicitClass ClassOf(UnicodeProperties unicode, int point) => unicode.Script(point) switch
        {
            // Tangut 부품 구역(Tangut Components·Tangut Components Supplement)은 글자 구역들 뒤다.
            "Tang" => point is (>= 0x18800 and <= 0x18AFF) or (>= 0x18D80 and <= 0x18DFF)
                ? ImplicitClass.TangutComponents
                : ImplicitClass.TangutIdeographs,
            "Nshu" => ImplicitClass.Nushu,
            "Kits" => ImplicitClass.KhitanSmallScript,
            "Jurc" => ImplicitClass.Jurchen,
            "Seal" => ImplicitClass.Seal,
            _ when !unicode.IsUnifiedIdeograph(point) => ImplicitClass.Unassigned,
            _ => point is (>= 0x4E00 and <= 0x9FFF) or (>= 0xF900 and <= 0xFAFF) ? ImplicitClass.HanCore : ImplicitClass.HanExtensions
        };

        public static Element Implicit(UnicodeProperties unicode, int point) =>
            new(ImplicitBase | ((uint)ClassOf(unicode, point) << ImplicitClassShift) | (uint)point, CommonSecondary, CommonTertiary, 0);

        /// <summary>문맥 없는 규칙이 마지막이고, 앞 문맥이 긴 것, 뒤따르는 글자가 많은 것이 먼저다.</summary>
        public static void SortContexts(List<Mapping> mappings) => mappings.Sort((left, right) =>
        {
            int order = right.Prefix.Length.CompareTo(left.Prefix.Length);
            order = order != 0 ? order : right.Suffix.Length.CompareTo(left.Suffix.Length);
            order = order != 0 ? order : left.Prefix.AsSpan().SequenceCompareTo(right.Prefix);
            return order != 0 ? order : left.Suffix.AsSpan().SequenceCompareTo(right.Suffix);
        });
    }

    private sealed record RawElement(int Primary, int Secondary, int Tertiary);

    /// <summary>allkeys_CLDR.txt를 읽어 무게를 순위로 바꾼다.</summary>
    private static RootOrder LoadRoot(string[] lines, UnicodeProperties unicode)
    {
        var raw = new List<(int[] Points, RawElement[] Elements)>();
        foreach (string line in lines)
        {
            int comment = line.IndexOf('#', StringComparison.Ordinal);
            string content = (comment >= 0 ? line[..comment] : line).Trim();
            if (content.Length == 0 || content[0] == '@')
            {
                continue;
            }

            string[] fields = content.Split(';');
            if (fields.Length != 2)
            {
                throw new FormatException($"{RootInput}: malformed line '{line}'");
            }

            int[] points = fields[0].Split(' ', StringSplitOptions.RemoveEmptyEntries).Select(ParseHex).ToArray();
            raw.Add((points, ParseRawElements(fields[1].Trim(), line)));
        }

        // 순위: common이 첫 순위여야 하고, 그보다 작은 무게가 있으면 자리 셈이 틀리므로 멈춘다.
        int[] secondaries = raw.SelectMany(entry => entry.Elements).Where(IsWeighted).Select(element => element.Secondary)
            .Where(weight => weight != 0).Distinct().Order().ToArray();
        int[] tertiaries = raw.SelectMany(entry => entry.Elements).Where(IsWeighted).Select(element => element.Tertiary)
            .Where(weight => weight != 0).Distinct().Order().ToArray();
        if (secondaries[0] != RawCommonSecondary || tertiaries[0] != RawCommonTertiary)
        {
            throw new FormatException($"{RootInput}: the smallest weights are not the common weights");
        }

        var secondaryRank = secondaries.Select((weight, index) => (weight, index))
            .ToDictionary(pair => pair.weight, pair => pair.index + 1);
        var tertiaryRank = tertiaries.Select((weight, index) => (weight, index)).ToDictionary(pair => pair.weight, pair => pair.index + 1);
        if (IgnorableSecondaryBase + (secondaries.Length << SecondaryShift) > ushort.MaxValue || (tertiaries.Length + 1) << TertiaryShift > FirstIgnorableTertiary)
        {
            throw new FormatException($"{RootInput}: {secondaries.Length} secondary and {tertiaries.Length} tertiary weights exceed the weight space");
        }

        var root = new RootOrder { Unicode = unicode };
        foreach (int weight in UpperTertiaries.Where(tertiaryRank.ContainsKey))
        {
            root.UpperTertiaryRanks |= 1u << tertiaryRank[weight];
        }

        Dictionary<int, uint> primaryWeight = AssignPrimaries(raw, root);
        Element Convert(RawElement element) => new(
            element.Primary >= RawFirstTrailing ? (uint)element.Primary << PrimaryShift : element.Primary == 0 ? 0 : primaryWeight[element.Primary],
            SecondaryWeight(element.Secondary == 0 ? 0 : secondaryRank[element.Secondary]),
            (ushort)(element.Tertiary == 0 ? 0 : tertiaryRank[element.Tertiary] << TertiaryShift),
            element.Tertiary != 0 && UpperTertiaries.Contains(element.Tertiary) ? UpperCaseBits : 0);

        foreach ((int[] points, RawElement[] elements) in raw)
        {
            // 입력은 늘 NFD로 바꾼 뒤 찾으므로 분해되는 글자가 든 줄은 쓰이지 않는다.
            if (!unicode.Decompose(points).SequenceEqual(points))
            {
                continue;
            }

            var converted = new List<Element>();
            for (int index = 0; index < elements.Length; ++index)
            {
                RawElement element = elements[index];
                if (element.Primary is < RawFirstImplicit or >= RawFirstTrailing)
                {
                    Element value = Convert(element);
                    if (value.Primary != 0 && value.Secondary != CommonSecondary)
                    {
                        throw new FormatException($"{RootInput}: U+{points[0]:X4} has a primary weight with a variant secondary weight");
                    }

                    if (value != default)
                    {
                        converted.Add(value);
                    }

                    continue;
                }

                // 암시 무게 두 요소([.FB40.…][.CE00.0000.0000])는 글자 하나의 요소다.
                if (index + 1 == elements.Length || elements[index + 1].Secondary != 0 || elements[index + 1].Primary < RawImplicitBlockSize)
                {
                    throw new FormatException($"{RootInput}: U+{points[0]:X4} has a broken implicit weight");
                }

                int point = ((element.Primary & 0x3F) << RawImplicitBlockBits) | (elements[index + 1].Primary & (RawImplicitBlockSize - 1));
                converted.Add(Convert(element with { Primary = 0 }) with { Primary = RootOrder.Implicit(unicode, point).Primary });
                ++index;
            }

            if (!root.Mappings.TryGetValue(points[0], out List<Mapping>? mappings))
            {
                root.Mappings.Add(points[0], mappings = new());
            }

            mappings.Add(new([], points[1..], converted.ToArray()));
        }

        foreach ((int point, List<Mapping> mappings) in root.Mappings)
        {
            if (mappings.Count(mapping => mapping.IsPlain) != 1)
            {
                throw new FormatException($"{RootInput}: U+{point:X4} has contractions but no mapping of its own");
            }

            RootOrder.SortContexts(mappings);
        }

        foreach (Element element in root.Mappings.Values.SelectMany(list => list).SelectMany(mapping => mapping.Elements))
        {
            if (!root.Tertiaries.TryGetValue((element.Primary, element.Secondary), out SortedSet<ushort>? weights))
            {
                root.Tertiaries.Add((element.Primary, element.Secondary), weights = new());
            }

            weights.Add(element.Tertiary);
            if (element.Primary == 0 && element.Secondary != 0)
            {
                root.IgnorableSecondaries.Add(element.Secondary);
            }
        }

        return root;
    }

    // 순위 1이 common이고 나머지는 결합 부호의 무게다(실행 중 풀이도 같은 식이다).
    private static ushort SecondaryWeight(int rank) => rank switch
    {
        0 => 0,
        1 => CommonSecondary,
        _ => (ushort)(IgnorableSecondaryBase + ((rank - 1) << SecondaryShift))
    };

    // 암시 무게의 둘째 요소([.CE00.0000.0000])는 순위에 넣지 않는다.
    private static bool IsWeighted(RawElement element) => element.Primary == 0 || element.Secondary != 0;

    private static RawElement[] ParseRawElements(string text, string line)
    {
        var elements = new List<RawElement>();
        int position = 0;
        while (position < text.Length)
        {
            int end = text.IndexOf(']', position);
            string[] weights = end > position + 2 && text[position] == '[' && text[position + 1] is '.' or '*'
                ? text[(position + 2)..end].Split('.')
                : [];
            if (weights.Length != 3)
            {
                throw new FormatException($"{RootInput}: malformed elements in '{line}'");
            }

            elements.Add(new(ParseHex(weights[0]), ParseHex(weights[1]), ParseHex(weights[2])));
            position = end + 1;
        }

        return elements.ToArray();
    }

    private static int ParseHex(string text) =>
        int.TryParse(text, NumberStyles.AllowHexSpecifier, CultureInfo.InvariantCulture, out int value) && value <= LastPoint
            ? value
            : throw new FormatException($"'{text}' is not a hexadecimal value in range");

    // 첫째 무게에 순위를 준다. 묶음이 시작하는 자리마다 글자 없는 경계 순위를 하나 두어, 묶음 맨 앞에 끼우는 규칙의 무게가 앞 묶음으로
    // 넘어가지 않게 한다.
    private static Dictionary<int, uint> AssignPrimaries(List<(int[] Points, RawElement[] Elements)> raw, RootOrder root)
    {
        // 묶음은 그 첫째 무게가 대표인 글자로 안다. 기호 묶음은 정해진 글자에서 시작한다(UTS #35 5부 "Root Data File Formats").
        var single = new SortedDictionary<int, SortedSet<string>>();
        var plain = new Dictionary<int, int>();
        foreach ((int[] points, RawElement[] elements) in raw)
        {
            foreach (RawElement element in elements.Where(element => element.Primary is > 0 and < RawFirstImplicit && element.Secondary != 0))
            {
                single.TryAdd(element.Primary, new(StringComparer.Ordinal));
            }

            if (points.Length == 1 && elements.Length >= 1 && elements[0].Primary is > 0 and < RawFirstImplicit)
            {
                plain[points[0]] = elements[0].Primary;
                if (elements.Length == 1)
                {
                    single[elements[0].Primary].Add(root.Unicode.Script(points[0]));
                }
            }
        }

        var starts = new Dictionary<int, string>
        {
            [plain['\t']] = "space",
            [plain['_']] = "punct",
            [plain['`']] = "symbol",
            [plain['\u00A4']] = "currency",
            [plain['0']] = "digit",
            [plain['a']] = "Latn"
        };
        int firstLetter = plain['a'];
        var seen = new HashSet<string>(StringComparer.Ordinal);
        var weights = new Dictionary<int, uint>();
        string current = "";
        int rank = 0;
        foreach ((int primary, SortedSet<string> scripts) in single)
        {
            string? started = starts.GetValueOrDefault(primary);
            if (started is null && primary > firstLetter)
            {
                string[] own = scripts.Where(script => script is not ("Zyyy" or "Zinh" or "Zzzz")).Select(GroupOfScript).Distinct().ToArray();
                if (own.Length > 1)
                {
                    throw new FormatException($"{RootInput}: primary {primary:X4} belongs to {string.Join(", ", own)}");
                }

                started = own.Length == 1 && own[0] != current ? own[0] : null;
            }

            if (started is not null)
            {
                if (!seen.Add(started))
                {
                    throw new FormatException($"{RootInput}: the group {started} is not contiguous (primary {primary:X4})");
                }

                CloseGroup(root, rank);
                uint boundary = (uint)++rank << PrimaryShift;
                root.Primaries.Add(boundary);
                root.Groups.Add(new(started, boundary, 0));
                current = started;
            }

            uint weight = (uint)++rank << PrimaryShift;
            weights.Add(primary, weight);
            root.Primaries.Add(weight);
        }

        CloseGroup(root, rank);
        if (rank > LastRootRank || starts.Values.Any(code => !seen.Contains(code)))
        {
            throw new FormatException($"{RootInput}: {rank} primary weights do not fit, or a symbol group is missing");
        }

        root.VariableFirst = root.Groups.Single(group => group.Code == "space").First;
        root.VariableLimit = root.Groups.Single(group => group.Code == "symbol").First;
        foreach ((string code, ImplicitClass first, ImplicitClass limit) in new[]
                 {
                     ("Tang", ImplicitClass.TangutIdeographs, ImplicitClass.Nushu),
                     ("Nshu", ImplicitClass.Nushu, ImplicitClass.KhitanSmallScript),
                     ("Kits", ImplicitClass.KhitanSmallScript, ImplicitClass.Jurchen),
                     ("Jurc", ImplicitClass.Jurchen, ImplicitClass.Seal),
                     ("Seal", ImplicitClass.Seal, ImplicitClass.HanBoundary),
                     ("Hani", ImplicitClass.HanBoundary, ImplicitClass.Unassigned)
                 })
        {
            root.Groups.Add(new(code, ImplicitBase | ((uint)first << ImplicitClassShift), ImplicitBase | ((uint)limit << ImplicitClassShift)));
        }

        root.Primaries.Add(HanBoundary);
        return weights;
    }

    private static void CloseGroup(RootOrder root, int rank)
    {
        if (root.Groups.Count != 0)
        {
            root.Groups[^1] = root.Groups[^1] with { Limit = (uint)(rank + 1) << PrimaryShift };
        }
    }

    // 함께 정렬하는 문자 체계는 묶음 하나다(가나 둘, 한자 셋).
    private static string GroupOfScript(string script) => script switch
    {
        "Kana" or "Hrkt" => "Hira",
        "Hans" or "Hant" => "Hani",
        _ => script
    };
}

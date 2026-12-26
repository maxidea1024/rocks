using System.Globalization;
using System.Text;

namespace Rocks.Tooling.Checks;

public static partial class CollationTables
{
    // 값 칸의 배치다(생성 헤더가 상수로 넘긴다): 시작 20 bit, 개수 11 bit, 문맥 표시 1 bit.
    private const int SpanStartBits = 20;
    private const int SpanCountBits = 11;
    private const uint ContextFlag = 1u << (SpanStartBits + SpanCountBits);

    // 연속 구간 {코드 포인트 21, 증가 1, 개수 10}.
    private const int PointBits = 21;
    private const int RunCountBits = 10;
    private const int MaxRunCount = (1 << RunCountBits) - 1;

    // 루트 요소를 한 칸에 담는 배치다: 첫째 순위 15, 둘째 9, 셋째 5. 맨 위 bit가 켜지면 64 bit 표의 색인이다.
    private const int PackedTertiaryBits = 5;
    private const int PackedSecondaryBits = 9;
    private const int PackedPrimaryBits = 15;
    private const uint UniqueFlag = 1u << 31;

    // 문맥 {글자 시작 20, 앞 문맥 길이 4, 뒤 글자 수 4}.
    private const int ContextLengthBits = 4;

    // 글자마다 줄을 두는 대신 16 bit 자리만 적는 표로 옮길 최소 글자 수다.
    private const int MinOffsetTableCount = 64;
    private const int MaxExamplesPerLanguage = 400;

    private sealed class Pool<T>(int limit, string name)
        where T : struct
    {
        private readonly Dictionary<string, int> _sequences = new(StringComparer.Ordinal);

        public readonly List<T> Items = new();

        /// <summary>values가 놓인 자리다. 같은 열은 한 번만 둔다.</summary>
        public int Add(IReadOnlyList<T> values)
        {
            if (values.Count == 0)
            {
                return 0;
            }

            string key = string.Join(',', values);
            if (!_sequences.TryGetValue(key, out int start))
            {
                start = Items.Count;
                Items.AddRange(values);
                _sequences.Add(key, start);
                if (Items.Count > limit)
                {
                    throw new FormatException($"{LibraryName}: the {name} pool exceeds {limit} entries");
                }
            }

            return start;
        }
    }

    private sealed class Tables(RootOrder root)
    {
        public readonly List<(uint Key, uint Element)> Runs = new();
        public readonly List<(uint Point, uint Value)> Mappings = new();
        public readonly List<(uint Text, uint Elements)> Contexts = new();
        public readonly Pool<uint> Elements = new(1 << SpanStartBits, "element");
        public readonly Pool<uint> ContextPoints = new(1 << SpanStartBits, "context");
        public readonly List<ulong> UniqueElements = new();
        public readonly List<ushort> Offsets = new();
        public readonly List<(uint First, uint Count, uint Primary, uint Start, bool Dense)> OffsetTables = new();
        public readonly List<(uint Start, uint Delta)> ReorderRanges = new();
        private readonly Dictionary<ulong, uint> _uniqueIndex = new();

        public uint Pack(Element element)
        {
            uint primary = element.Primary >> PrimaryShift;
            uint secondary = element.Secondary <= CommonSecondary
                ? (uint)element.Secondary >> SecondaryShift
                : ((uint)(element.Secondary - IgnorableSecondaryBase) >> SecondaryShift) + 1;
            uint tertiary = (uint)element.Tertiary >> TertiaryShift;
            bool upper = tertiary != 0 && (root.UpperTertiaryRanks >> (int)tertiary & 1) != 0;
            bool packed = primary << PrimaryShift == element.Primary && SecondaryWeight((int)secondary) == element.Secondary &&
                tertiary << TertiaryShift == element.Tertiary && element.Case == (upper ? UpperCaseBits : 0) &&
                primary < 1u << PackedPrimaryBits && secondary < 1u << PackedSecondaryBits && tertiary < 1u << PackedTertiaryBits;
            if (packed)
            {
                return ((primary << PackedSecondaryBits | secondary) << PackedTertiaryBits) | tertiary;
            }

            ulong value = ((ulong)element.Primary << 32) | ((ulong)element.Secondary << 16) | element.TertiaryWithCase;
            if (!_uniqueIndex.TryGetValue(value, out uint index))
            {
                index = (uint)UniqueElements.Count;
                UniqueElements.Add(value);
                _uniqueIndex.Add(value, index);
            }

            return UniqueFlag | index;
        }

        public uint Span(IReadOnlyList<Element> elements)
        {
            if (elements.Count >= 1 << SpanCountBits)
            {
                throw new FormatException($"{LibraryName}: a character has {elements.Count} collation elements");
            }

            return ((uint)elements.Count << SpanStartBits) | (uint)Elements.Add(elements.Select(Pack).ToArray());
        }

        public uint Value(List<Mapping> mappings)
        {
            if (mappings.Count == 1 && mappings[0].IsPlain)
            {
                return Span(mappings[0].Elements);
            }

            int start = Contexts.Count;
            foreach (Mapping mapping in mappings)
            {
                if (mapping.Prefix.Length >= 1 << ContextLengthBits || mapping.Suffix.Length >= 1 << ContextLengthBits)
                {
                    throw new FormatException($"{LibraryName}: a collation context is too long");
                }

                int points = ContextPoints.Add(mapping.Prefix.Concat(mapping.Suffix).Select(point => (uint)point).ToArray());
                uint text = ((uint)((mapping.Prefix.Length << ContextLengthBits) | mapping.Suffix.Length) << SpanStartBits) | (uint)points;
                Contexts.Add((text, Span(mapping.Elements)));
            }

            if (mappings.Count >= 1 << SpanCountBits || Contexts.Count >= 1 << SpanStartBits)
            {
                throw new FormatException($"{LibraryName}: too many collation contexts");
            }

            return ContextFlag | ((uint)mappings.Count << SpanStartBits) | (uint)start;
        }

        public int Bytes => Runs.Count * 8 + Mappings.Count * 8 + Contexts.Count * 8 + Elements.Items.Count * 4 + ContextPoints.Items.Count * 4 +
            UniqueElements.Count * 8 + Offsets.Count * 2 + OffsetTables.Count * 16 + ReorderRanges.Count * 8;
    }

    private sealed record LanguageTables(string Id, int Mappings, int MappingCount, int OffsetTables, int OffsetTableCount, int Syllables,
        int SyllableCount, int Reorder, int ReorderCount, RuleSet Rules);

    private static Output Emit(Sources sources, RootOrder root, SortedDictionary<string, Tailoring> tailorings, SortedDictionary<string, string> index)
    {
        var tables = new Tables(root);
        AddRoot(tables, root);
        int rootMappings = tables.Mappings.Count;
        List<(uint First, uint Last, uint Class)> implicitRanges = ImplicitRanges(root.Unicode);
        var languages = tailorings.Select(pair => AddLanguage(tables, root, pair.Key, pair.Value)).ToList();
        var positions = languages.Select((language, position) => (language.Id, position)).ToDictionary(pair => pair.Id, pair => pair.position);
        // 색인 줄은 포인터와 번호다(정렬 때문에 16 byte). 언어 이름 문자열은 다른 CLDR 표와 대부분 겹친다.
        const int LanguageBytes = 32;
        const int IndexBytes = 16;
        int bytes = tables.Bytes + implicitRanges.Count * 12 + languages.Count * LanguageBytes + index.Count * IndexBytes;

        var text = new StringBuilder();
        void Line(string value = "") => text.Append(value).Append('\n');
        void Constant(string type, string name, string value) => Line($"inline constexpr {type} {name} = {value};");
        void Array<T>(string type, string name, IReadOnlyList<T> values, Func<T, string> format, int perLine)
        {
            Line($"inline constexpr {type} {name}[] = {{");
            foreach (T[] chunk in values.Chunk(perLine))
            {
                Line("    " + string.Join(" ", chunk.Select(value => format(value) + ",")));
            }

            Line("};");
        }

        Line("// Generated file. Do not edit by hand: Rocks.ToolTests cldr-collation --root . --write");
        Line($"// CLDR {sources.Manifest.Version}, generator version {Number(GeneratorVersion)}, {Number(bytes)} bytes. Source SHA-256:");
        Line($"//   {RootInput}");
        Line($"//     {sources.Manifest.Files[RootInput]}");
        Line($"//   {RulesDirectory}*{RulesExtension} ({Number(sources.RuleFiles.Count())} files; SHA-256 of the sorted \"name hash\" lines)");
        Line($"//     {sources.RuleFilesHash()}");
        Line("#pragma once");
        Line();
        Line("#include <Base/Types.h>");
        Line();
        Line("namespace rocks::detail::collation {");
        Line();
        Line("// clang-format off");
        Line("// Weights (Docs/Design/Localization section 5.11): a root weight is its rank followed by free low bits that");
        Line("// language rules use. Characters without a mapping get ImplicitBase | class << ImplicitClassShift | code point.");
        Constant("uint32", "PrimaryShift", Number(PrimaryShift));
        Constant("uint32", "SecondaryShift", Number(SecondaryShift));
        Constant("uint32", "TertiaryShift", Number(TertiaryShift));
        Constant("uint32", "CaseShift", Number(CaseShift));
        Constant("uint16", "CommonSecondary", HexValue(CommonSecondary));
        Constant("uint16", "IgnorableSecondaryBase", HexValue(IgnorableSecondaryBase));
        Constant("uint16", "CommonTertiary", HexValue(CommonTertiary));
        Constant("uint32", "UpperTertiaryRanks", HexValue(root.UpperTertiaryRanks));
        Constant("uint32", "ImplicitBase", HexValue(ImplicitBase));
        Constant("uint32", "ImplicitClassShift", Number(ImplicitClassShift));
        Constant("uint32", "UnassignedClass", Number((int)ImplicitClass.Unassigned));
        Constant("uint32", "VariableFirst", HexValue(root.VariableFirst));
        Constant("uint32", "VariableLimit", HexValue(root.VariableLimit));
        Line();
        Line("// Value of a mapping: elements (start, count), or contexts (start, count) when ContextFlag is set.");
        Constant("uint32", "SpanStartBits", Number(SpanStartBits));
        Constant("uint32", "SpanCountBits", Number(SpanCountBits));
        Constant("uint32", "ContextFlag", HexValue(ContextFlag));
        Constant("uint32", "ContextLengthBits", Number(ContextLengthBits));
        Constant("uint32", "PointBits", Number(PointBits));
        Line();
        Line("// Element: packed root ranks, or an index into UniqueElements (primary 32, secondary 16, case 2, tertiary 14)");
        Line("// when UniqueFlag is set.");
        Constant("uint32", "PackedTertiaryBits", Number(PackedTertiaryBits));
        Constant("uint32", "PackedSecondaryBits", Number(PackedSecondaryBits));
        Constant("uint32", "UniqueFlag", HexValue(UniqueFlag));
        Line();
        Line("// Consecutive characters with one element each: first character, whether the primary rank grows by one, count.");
        Line("struct Run {");
        Line("    uint32 key;");
        Line("    uint32 element;");
        Line("};");
        Line();
        Line("struct Mapping {");
        Line("    uint32 point;");
        Line("    uint32 value;");
        Line("};");
        Line();
        Line("// text: start in ContextPoints, number of following characters, number of preceding characters.");
        Line("struct Context {");
        Line("    uint32 text;");
        Line("    uint32 elements;");
        Line("};");
        Line();
        Line("struct ImplicitRange {");
        Line("    uint32 first;");
        Line("    uint32 last;");
        Line("    uint32 implicitClass;");
        Line("};");
        Line();
        Line("// Characters whose only element is primary + offset. Dense: Offsets[start + point - first], 0 for none.");
        Line("// Otherwise count sorted (point - first) values followed by their count offsets.");
        Line("struct OffsetTable {");
        Line("    uint32 first;");
        Line("    uint32 primary;");
        Line("    uint32 start;");
        Line("    uint32 count : 31;");
        Line("    uint32 dense : 1;");
        Line("};");
        Line();
        Line("struct ReorderRange {");
        Line("    uint32 start;");
        Line("    uint32 delta;");
        Line("};");
        Line();
        Line("// Syllables: sorted Han characters, the Hangul syllables whose elements they take, and their secondary offsets.");
        Line("struct Language {");
        Line("    uint32 mappings;");
        Line("    uint32 mappingCount;");
        Line("    uint32 offsetTables;");
        Line("    uint32 syllables;");
        Line("    uint32 reorderRanges;");
        Line("    uint16 offsetTableCount;");
        Line("    uint16 syllableCount;");
        Line("    uint16 reorderRangeCount;");
        Line("    bool upperFirst;");
        Line("    bool caseLevel;");
        Line("    bool backwardsSecondary;");
        Line("    bool shifted;");
        Line("};");
        Line();
        Line($"static_assert(sizeof(Language) == {Number(LanguageBytes)}, \"The table size of the generator must be right\");");
        Line();
        Line("struct LanguageIndex {");
        Line("    const char* key;");
        Line("    uint16 language;");
        Line("};");
        Line();
        Array("Run", "RootRuns", tables.Runs, run => $"{{{HexValue(run.Key)}, {HexValue(run.Element)}}}", 4);
        Constant("usize", "RootRunsCount", Number(tables.Runs.Count));
        Line();
        Line("// The root mappings come first, then the mappings of each language.");
        Array("Mapping", "Mappings", tables.Mappings, mapping => $"{{{HexValue(mapping.Point)}, {HexValue(mapping.Value)}}}", 4);
        Constant("usize", "RootMappingsCount", Number(rootMappings));
        Line();
        Array("Context", "Contexts", tables.Contexts, context => $"{{{HexValue(context.Text)}, {HexValue(context.Elements)}}}", 4);
        Line();
        Array("uint32", "ContextPoints", tables.ContextPoints.Items, HexValue, 10);
        Line();
        Array("uint32", "Elements", tables.Elements.Items, HexValue, 10);
        Line();
        Array("uint64", "UniqueElements", tables.UniqueElements, value => "0x" + value.ToString("X", CultureInfo.InvariantCulture), 5);
        Line();
        Array("uint16", "Offsets", tables.Offsets, value => Number(value), 16);
        Line();
        Array("OffsetTable", "OffsetTables", tables.OffsetTables,
            table => $"{{{HexValue(table.First)}, {HexValue(table.Primary)}, {Number((int)table.Start)}, {Number((int)table.Count)}, {(table.Dense ? 1 : 0)}}}", 2);
        Line();
        Array("ImplicitRange", "ImplicitRanges", implicitRanges,
            range => $"{{{HexValue(range.First)}, {HexValue(range.Last)}, {Number((int)range.Class)}}}", 3);
        Constant("usize", "ImplicitRangesCount", Number(implicitRanges.Count));
        Line();
        Array("ReorderRange", "ReorderRanges", tables.ReorderRanges, range => $"{{{HexValue(range.Start)}, {HexValue(range.Delta)}}}", 4);
        Line();
        Line("inline constexpr Language Languages[] = {");
        foreach (LanguageTables language in languages)
        {
            string flags = string.Join(", ", new[] { language.Rules.UpperFirst, language.Rules.CaseLevel, language.Rules.BackwardsSecondary, language.Rules.Shifted }
                .Select(flag => flag ? "true" : "false"));
            Line($"    {{{Number(language.Mappings)}, {Number(language.MappingCount)}, {Number(language.OffsetTables)}, {Number(language.Syllables)}, " +
                $"{Number(language.Reorder)}, {Number(language.OffsetTableCount)}, {Number(language.SyllableCount)}, {Number(language.ReorderCount)}, {flags}}}, // {language.Id}");
        }

        Line("};");
        Line();
        Line("inline constexpr LanguageIndex LanguageIndexes[] = {");
        foreach ((string key, string id) in index)
        {
            Line($"    {{\"{key}\", {Number(positions[id])}}},");
        }

        Line("};");
        Constant("usize", "LanguageIndexesCount", Number(index.Count));
        Line("// clang-format on");
        Line();
        Line("} // namespace rocks::detail::collation");
        return new(text.ToString(), EmitExamples(sources, tailorings, index), bytes);
    }

    private static string Number(int value) => value.ToString(CultureInfo.InvariantCulture);

    private static string HexValue(uint value) => "0x" + value.ToString("X", CultureInfo.InvariantCulture);

    private static string HexValue(ushort value) => HexValue((uint)value);

    private static void AddRoot(Tables tables, RootOrder root)
    {
        var run = new List<(int Point, uint Element)>();
        bool grows = false;
        void Flush()
        {
            if (run.Count != 0)
            {
                uint key = ((uint)run.Count << (PointBits + 1)) | ((grows ? 1u : 0) << PointBits) | (uint)run[0].Point;
                tables.Runs.Add((key, run[0].Element));
                run.Clear();
                grows = false;
            }
        }

        foreach ((int point, List<Mapping> mappings) in root.Mappings)
        {
            uint element = mappings is [{ IsPlain: true, Elements: [var only] }] ? tables.Pack(only) : UniqueFlag;
            if ((element & UniqueFlag) != 0)
            {
                Flush();
                tables.Mappings.Add(((uint)point, tables.Value(mappings)));
                continue;
            }

            if (run.Count != 0)
            {
                uint step = element - run[^1].Element;
                bool stepGrows = step == 1u << (PackedSecondaryBits + PackedTertiaryBits);
                bool extends = point == run[^1].Point + 1 && run.Count < MaxRunCount && (step == 0 || stepGrows) && (run.Count == 1 || stepGrows == grows);
                if (!extends)
                {
                    Flush();
                }
                else
                {
                    grows = stepGrows;
                }
            }

            run.Add((point, element));
        }

        Flush();
    }

    private static LanguageTables AddLanguage(Tables tables, RootOrder root, string id, Tailoring tailoring)
    {
        var remaining = new SortedDictionary<int, List<Mapping>>(tailoring.Mappings);
        (int syllables, int syllableCount) = AddSyllables(tables, root, remaining);
        int offsetTables = tables.OffsetTables.Count;
        AddOffsetTables(tables, remaining);
        int mappings = tables.Mappings.Count;
        foreach ((int point, List<Mapping> list) in remaining)
        {
            tables.Mappings.Add(((uint)point, tables.Value(list)));
        }

        int reorder = tables.ReorderRanges.Count;
        if (tailoring.Rules.Reorder.Count != 0)
        {
            tables.ReorderRanges.AddRange(ReorderRanges(root, tailoring.Rules.Reorder, id));
        }

        return new(id, mappings, tables.Mappings.Count - mappings, offsetTables, tables.OffsetTables.Count - offsetTables, syllables, syllableCount,
            reorder, tables.ReorderRanges.Count - reorder, tailoring.Rules);
    }

    // 한국어 한자는 한글 음절의 둘째 수준 변형이다("&가<<*伽佳…"). 음절의 요소를 되풀이하지 않고 음절과 자리만 적는다.
    private static (int Start, int Count) AddSyllables(Tables tables, RootOrder root, SortedDictionary<int, List<Mapping>> remaining)
    {
        const int FirstSyllable = 0xAC00;
        const int SyllableCount = 11172;
        var syllables = new Dictionary<string, int>(StringComparer.Ordinal);
        static string Key(IEnumerable<Element> elements) => string.Join(' ', elements);
        List<Mapping> RootMappings(int point) => root.Mappings[point];
        var rows = new List<(int Point, int Syllable, int Offset)>();
        foreach ((int point, List<Mapping> mappings) in remaining)
        {
            if (point > char.MaxValue || mappings is not [{ IsPlain: true, Elements: { Length: > 1 } elements }] ||
                elements[^1].Secondary is <= CommonSecondary or >= IgnorableSecondaryBase)
            {
                continue;
            }

            if (syllables.Count == 0)
            {
                for (int syllable = FirstSyllable; syllable < FirstSyllable + SyllableCount; ++syllable)
                {
                    syllables.TryAdd(Key(Elements(root.Unicode.Decompose([syllable]), RootMappings, root.Unicode)), syllable);
                }
            }

            string key = Key(elements[..^1].Append(elements[^1] with { Secondary = CommonSecondary }));
            if (syllables.TryGetValue(key, out int found))
            {
                rows.Add((point, found, elements[^1].Secondary - CommonSecondary));
            }
        }

        if (rows.Count < MinOffsetTableCount)
        {
            return (0, 0);
        }

        // 실행 코드는 음절을 자모로 나눠 자모마다 요소 하나를 읽는다.
        foreach (int jamo in rows.SelectMany(row => root.Unicode.Decompose([row.Syllable])).Distinct())
        {
            if (RootMappings(jamo) is not [{ IsPlain: true, Elements: [var element] }] || (tables.Pack(element) & UniqueFlag) != 0)
            {
                throw new FormatException($"{LibraryName}: the Hangul letter U+{jamo:X4} does not have a single packed element");
            }
        }

        int start = tables.Offsets.Count;
        tables.Offsets.AddRange(rows.Select(row => (ushort)row.Point));
        tables.Offsets.AddRange(rows.Select(row => (ushort)row.Syllable));
        tables.Offsets.AddRange(rows.Select(row => (ushort)row.Offset));
        rows.ForEach(row => remaining.Remove(row.Point));
        return (start, rows.Count);
    }

    // 중국어·일본어처럼 한 자리 뒤에 한자가 수천 개 이어지면 글자마다 자리 번호만 적는다.
    private static void AddOffsetTables(Tables tables, SortedDictionary<int, List<Mapping>> remaining)
    {
        const int WindowBits = 16;
        const int PageBits = 8;
        const int DensePageRows = 1 << (PageBits - 1);
        const uint OffsetMask = ushort.MaxValue;
        var candidates = new List<(int Point, uint Base, ushort Offset)>();
        foreach ((int point, List<Mapping> mappings) in remaining)
        {
            if (mappings is [{ IsPlain: true, Elements: [{ Secondary: CommonSecondary, Tertiary: CommonTertiary, Case: 0 } element] }] &&
                (element.Primary & OffsetMask) != 0)
            {
                candidates.Add((point, element.Primary & ~OffsetMask, (ushort)(element.Primary & OffsetMask)));
            }
        }

        foreach (var group in candidates.GroupBy(row => (row.Base, Window: row.Point >> WindowBits)).Where(group => group.Count() >= MinOffsetTableCount)
                     .OrderBy(group => group.First().Point))
        {
            // 절반 넘게 찬 쪽(256자)이 이어지는 곳은 번호 하나씩, 나머지는 (글자, 번호) 쌍이 작다.
            var pages = group.GroupBy(row => row.Point >> PageBits).ToDictionary(page => page.Key, page => page.OrderBy(row => row.Point).ToList());
            bool IsDense(int page) => pages.TryGetValue(page, out var rows) && rows.Count > DensePageRows;
            foreach (int first in pages.Keys.Order().Where(page => IsDense(page) && !IsDense(page - 1)))
            {
                Add(Enumerable.Range(first, pages.Count).TakeWhile(IsDense).SelectMany(page => pages[page]).ToList(), dense: true);
            }

            Add(pages.Keys.Order().Where(page => !IsDense(page)).SelectMany(page => pages[page]).ToList(), dense: false);
            void Add(List<(int Point, uint Base, ushort Offset)> rows, bool dense)
            {
                if (rows.Count == 0)
                {
                    return;
                }

                int first = rows[0].Point;
                int count = dense ? rows[^1].Point - first + 1 : rows.Count;
                tables.OffsetTables.Add(((uint)first, (uint)count, group.Key.Base, (uint)tables.Offsets.Count, dense));
                if (dense)
                {
                    var offsets = new ushort[count];
                    rows.ForEach(row => offsets[row.Point - first] = row.Offset);
                    tables.Offsets.AddRange(offsets);
                }
                else
                {
                    tables.Offsets.AddRange(rows.Select(row => (ushort)(row.Point - first)));
                    tables.Offsets.AddRange(rows.Select(row => row.Offset));
                }

                rows.ForEach(row => remaining.Remove(row.Point));
            }
        }
    }

    // reorder: 적지 않은 기호 묶음은 제자리(맨 앞)에, 적은 문자 체계가 그다음, 나머지가 뒤에 온다(5부 "Collation Reordering").
    private static List<(uint Start, uint Delta)> ReorderRanges(RootOrder root, List<string> codes, string id)
    {
        string[] special = ["space", "punct", "symbol", "currency", "digit"];
        var wanted = codes.Select(GroupOfScript).ToList();
        if (wanted.Distinct().Count() != wanted.Count || wanted.Any(code => special.Contains(code) || root.Groups.All(group => group.Code != code)))
        {
            throw new FormatException($"collation {id}: unsupported reorder codes {string.Join(' ', codes)}");
        }

        IEnumerable<Group> ordered = root.Groups.Where(group => special.Contains(group.Code))
            .Concat(wanted.Select(code => root.Groups.Single(group => group.Code == code)))
            .Concat(root.Groups.Where(group => !special.Contains(group.Code) && !wanted.Contains(group.Code)));
        var moved = new SortedDictionary<uint, uint>();
        uint next = root.Groups[0].First;
        foreach (Group group in ordered)
        {
            // 마지막 문자 체계 묶음과 암시 무게 사이의 빈 구간은 묶음 크기에 들지 않는다.
            moved.Add(group.First, unchecked(next - group.First));
            next += group.Limit - group.First;
        }

        var ranges = new List<(uint Start, uint Delta)> { (0, 0) };
        foreach ((uint start, uint delta) in moved.Append(new(UnassignedStart, 0)))
        {
            if (ranges[^1].Delta != delta)
            {
                ranges.Add((start, delta));
            }
        }

        return ranges;
    }

    private static List<(uint First, uint Last, uint Class)> ImplicitRanges(UnicodeProperties unicode)
    {
        var ranges = new List<(uint First, uint Last, uint Class)>();
        for (int point = 0; point <= LastPoint; ++point)
        {
            ImplicitClass own = RootOrder.ClassOf(unicode, point);
            if (own == ImplicitClass.Unassigned)
            {
                continue;
            }

            if (ranges.Count != 0 && ranges[^1].Last == point - 1 && ranges[^1].Class == (uint)own)
            {
                ranges[^1] = ranges[^1] with { Last = (uint)point };
            }
            else
            {
                ranges.Add(((uint)point, (uint)point, (uint)own));
            }
        }

        return ranges;
    }

    // 예마다 관계가 규칙대로인지 본다. 언어의 비교 설정이 규칙에 적은 관계를 바꾸는 쌍은 예에서 뺀다(FollowsSettings).
    private static void CheckExamples(string id, Tailoring tailoring, RootOrder root)
    {
        List<Mapping> Lookup(int point) => tailoring.Mappings.TryGetValue(point, out List<Mapping>? own) ||
            root.Mappings.TryGetValue(point, out own)
                ? own
                : [new([], [], [RootOrder.Implicit(root.Unicode, point)])];
        tailoring.Examples.RemoveAll(example => !FollowsSettings(tailoring.Rules, root, example,
            [.. Elements(example.Left, Lookup, root.Unicode), .. Elements(example.Right, Lookup, root.Unicode)],
            HasSameCase(Elements(example.Left, Lookup, root.Unicode), Elements(example.Right, Lookup, root.Unicode))));

        foreach (Example example in tailoring.Examples)
        {
            List<Element> left = Elements(example.Left, Lookup, root.Unicode);
            List<Element> right = Elements(example.Right, Lookup, root.Unicode);
            int[] orders =
            [
                CompareWeights(left, right, element => element.Primary),
                CompareWeights(left, right, element => element.Secondary),
                CompareWeights(left, right, element => element.Tertiary)
            ];
            int level = Array.FindIndex(orders, order => order != 0);
            if (level != (example.Strength == Strength.Identical ? -1 : (int)example.Strength) || (level >= 0 && orders[level] > 0))
            {
                throw new FormatException($"collation {id}: {Show(example.Left)} and {Show(example.Right)} do not follow their rule ({example.Strength})");
            }
        }
    }

    // 대문자를 앞세우는 언어의 셋째 수준은 적은 차례와 다르다. 대소문자를 따로 보는 언어에서는 "="로 적은 쌍도 대소문자가 다르면
    // 같지 않다. 문장 부호를 건너뛰는 언어에서는 문장 부호가 든 쌍의 순서가 없다.
    private static bool FollowsSettings(RuleSet rules, RootOrder root, Example example, List<Element> elements, bool sameCase)
    {
        if (rules.UpperFirst && example.Strength == Strength.Tertiary)
        {
            return false;
        }

        if ((rules.UpperFirst || rules.CaseLevel) && example.Strength == Strength.Identical && !sameCase)
        {
            return false;
        }

        return !rules.Shifted || !elements.Exists(element => element.Primary >= root.VariableFirst && element.Primary < root.VariableLimit);
    }

    private static bool HasSameCase(List<Element> left, List<Element> right) =>
        left.Select(element => element.Case).SequenceEqual(right.Select(element => element.Case));

    private static string Show(int[] points) => string.Join('+', points.Select(point => "U+" + point.ToString("X4", CultureInfo.InvariantCulture)));

    private static int CompareWeights(List<Element> left, List<Element> right, Func<Element, uint> weight) =>
        left.Select(weight).Where(value => value != 0).ToArray().AsSpan().SequenceCompareTo(right.Select(weight).Where(value => value != 0).ToArray());

    private static string EmitExamples(Sources sources, SortedDictionary<string, Tailoring> tailorings, SortedDictionary<string, string> index)
    {
        var text = new StringBuilder();
        void Line(string value = "") => text.Append(value).Append('\n');
        static string Letter(int point) => point switch
        {
            '"' or '\\' => "\\" + (char)point,
            >= ' ' and <= '~' => ((char)point).ToString(),
            < ' ' => throw new FormatException($"{LibraryName}: an example has a control character"),
            <= char.MaxValue => $"\\u{point:X4}",
            _ => $"\\U{point:X8}"
        };
        static string Literal(int[] points) => string.Concat(points.Select(Letter));
        var keys = index.GroupBy(pair => pair.Value).ToDictionary(group => group.Key, group => group.First().Key, StringComparer.Ordinal);
        Line("// Generated file (tests only). Do not edit by hand: Rocks.ToolTests cldr-collation --root . --write");
        Line($"// CLDR {sources.Manifest.Version}, generator version {Number(GeneratorVersion)}. Languages with more than {Number(MaxExamplesPerLanguage)} relations are sampled evenly.");
        Line("#pragma once");
        Line();
        Line("#include <Base/Types.h>");
        Line();
        Line("namespace rocks::detail::collation_test {");
        Line();
        Line("// clang-format off");
        Line("// Neighbours in the CLDR rules of a language and the first level (0 primary, 1 secondary, 2 tertiary) at which");
        Line("// left sorts before right; EqualLevel when they are equal at every level.");
        Line("inline constexpr uint8 EqualLevel = 3;");
        Line();
        Line("struct Example {");
        Line("    const char* key;");
        Line("    uint8 level;");
        Line("    const char* left;");
        Line("    const char* right;");
        Line("};");
        Line();
        Line("inline constexpr Example Examples[] = {");
        int count = 0;
        foreach ((string id, Tailoring tailoring) in tailorings)
        {
            List<Example> examples = tailoring.Examples;
            int step = Math.Max(1, (examples.Count + MaxExamplesPerLanguage - 1) / MaxExamplesPerLanguage);
            foreach (Example example in examples.Where((_, position) => position % step == 0))
            {
                Line($"    {{\"{keys[id]}\", {Number((int)example.Strength)}, \"{Literal(example.Left)}\", \"{Literal(example.Right)}\"}},");
                ++count;
            }
        }

        Line("};");
        Line($"inline constexpr usize ExamplesCount = {Number(count)};");
        Line("// clang-format on");
        Line();
        Line("} // namespace rocks::detail::collation_test");
        return text.ToString();
    }
}

namespace Rocks.Tooling.Checks;

public static partial class CollationTables
{
    /// <summary>무게 순서의 한 자리다. 첫째 무게마다 자리의 목록이 하나 있고, 규칙이 끼워 넣은 자리는 마지막에 무게를 받는다.</summary>
    private sealed class Node(Strength strength, bool tailored, uint weight)
    {
        public readonly Strength Strength = strength;
        public readonly bool Tailored = tailored;

        /// <summary>루트의 무게다(끼워 넣은 자리는 쓰지 않는다).</summary>
        public readonly uint Weight = weight;

        public Node? Previous;
        public Node? Next;
        public Element Final;
    }

    /// <summary>규칙에서 뽑은 이웃 두 글자의 기대 순서다.</summary>
    private sealed record Example(Strength Strength, int[] Left, int[] Right);

    /// <summary>언어 하나의 결과다. <see cref="Mappings"/>에는 루트와 다른 글자만 있다.</summary>
    private sealed class Tailoring
    {
        public readonly SortedDictionary<int, List<Mapping>> Mappings = new();
        public readonly List<Example> Examples = new();
        public required RuleSet Rules;
    }

    /// <summary>
    /// 언어 규칙을 루트 순서에 얹는다. 뜻은 UTS #35 5부 3절과 ICU의 구현(collationbuilder.cpp)을 따른다: 규칙마다 앞 글자의 자리
    /// 바로 뒤에 새 자리를 끼우고, 모두 끼운 뒤 무게를 매긴다.
    /// </summary>
    private sealed class Builder(string name, RootOrder root, RuleSet rules)
    {
        private readonly SortedDictionary<int, List<Mapping>> _tailored = new();
        private readonly SortedDictionary<uint, Node> _lists = new();
        private List<Element> _elements = new();

        public Tailoring Build()
        {
            foreach (int point in rules.SuppressContractions)
            {
                if (root.Mappings.TryGetValue(point, out List<Mapping>? mappings) && mappings.Count > 1)
                {
                    _tailored[point] = mappings.Where(mapping => mapping.Suffix.Length == 0).ToList();
                }
            }

            foreach (Rule rule in rules.Rules)
            {
                if (rule.Reset)
                {
                    AddReset(rule);
                }
                else
                {
                    AddRelation(rule);
                }
            }

            foreach ((uint primary, Node list) in _lists)
            {
                AssignWeights(primary, list);
            }

            var result = new Tailoring { Rules = rules };
            foreach ((int point, List<Mapping> mappings) in _tailored)
            {
                List<Mapping> final = mappings.Select(mapping => mapping with { Elements = mapping.Elements.Select(Finish).ToArray() }).ToList();
                if (!SameMappings(final, RootMappings(point)))
                {
                    result.Mappings.Add(point, final);
                }
            }

            CollectExamples(result);
            return result;
        }

        private FormatException Error(string message) => new($"collation {name}: {message}");

        private List<Mapping> RootMappings(int point) => root.Mappings.TryGetValue(point, out List<Mapping>? found)
            ? found
            : [new([], [], [RootOrder.Implicit(root.Unicode, point)])];

        private List<Mapping> CurrentMappings(int point) => _tailored.TryGetValue(point, out List<Mapping>? found) ? found : RootMappings(point);

        private static bool SameMappings(List<Mapping> left, List<Mapping> right) => left.Count == right.Count &&
            left.Zip(right).All(pair => pair.First.HasSameContext(pair.Second) && pair.First.Elements.SequenceEqual(pair.Second.Elements));

        private static Element Finish(Element element) =>
            element.Node is { } node ? node.Final with { Case = element.Case } : element;

        private void AddReset(Rule rule)
        {
            _elements = rule.Position switch
            {
                SpecialPosition.None => Elements(root.Unicode.Decompose(rule.Text), CurrentMappings, root.Unicode),
                SpecialPosition.LastTertiaryIgnorable => [default],
                SpecialPosition.FirstSecondaryIgnorable => [FirstSecondaryIgnorable()],
                SpecialPosition.LastSecondaryIgnorable => [LastFrom(new(0, 0, IgnorableTertiary, UpperCaseBits), Strength.Tertiary)],
                // 한자 묶음의 첫 자리다(ICU와 같다 — 루트의 마지막 글자가 아니다).
                _ => [LastFrom(new(HanBoundary, CommonSecondary, CommonTertiary, 0), Strength.Primary)]
            };
            if (rule.Before)
            {
                ResetBefore(rule.Strength);
            }
        }

        // 완전히 무시하는 글자 다음의 첫 셋째 수준 자리다. 앞서 끼운 자리가 있으면 그것이다.
        private Element FirstSecondaryIgnorable()
        {
            Node node = FindRoot(default, Strength.Tertiary);
            return node.Next is { Tailored: true, Strength: Strength.Tertiary } next
                ? Temporary(next, Strength.Tertiary)
                : new(0, 0, IgnorableTertiary, UpperCaseBits);
        }

        // element이거나, 그 뒤에 strength보다 강하지 않은 차이로 앞서 끼운 자리가 있으면 그 마지막이다.
        private Element LastFrom(Element element, Strength strength)
        {
            Node node = FindRoot(element, strength);
            while (node.Next is { } next && next.Strength >= strength)
            {
                node = next;
            }

            return node.Tailored ? Temporary(node, strength) : element;
        }

        private static Element Temporary(Node node, Strength strength) => new(0, 0, 0, 0, node, strength);

        private void ResetBefore(Strength strength)
        {
            Node node = FindNode(strength);
            while (node.Strength > strength)
            {
                node = node.Previous!;
            }

            if (node.Strength == strength && node.Tailored)
            {
                node = node.Previous!;
            }
            else if (strength == Strength.Primary)
            {
                node = LastOf(ListOf(PrimaryBefore(node.Weight)));
            }
            else
            {
                node = FindCommon(node, Strength.Secondary);
                if (strength == Strength.Tertiary)
                {
                    node = FindCommon(node, Strength.Tertiary);
                }

                ushort weight = WeightBefore(node, strength);
                if (node.Strength == strength)
                {
                    // 이 무게의 자리와 바로 앞 무게의 자리 사이다. 앞 무게의 자리가 없으면 만든다.
                    Node previous = node.Previous!;
                    Node at = previous;
                    while (at.Strength > strength || (at.Strength == strength && at.Tailored))
                    {
                        at = at.Previous!;
                    }

                    uint existing = at.Strength < strength ? CommonOf(strength) : at.Weight;
                    node = existing == weight ? previous : InsertAfter(previous, new(strength, false, weight));
                }
                else
                {
                    node = FindWeak(node, weight, strength);
                }

                strength = _elements[^1].Strength;
            }

            _elements[^1] = Temporary(node, strength);
        }

        private static ushort CommonOf(Strength strength) => strength == Strength.Secondary ? CommonSecondary : CommonTertiary;

        private static Node LastOf(Node node)
        {
            while (node.Next is { } next)
            {
                node = next;
            }

            return node;
        }

        private uint PrimaryBefore(uint primary)
        {
            int index = root.Primaries.BinarySearch(primary);
            return index > 0 ? root.Primaries[index - 1] : throw Error($"[before 1] is not possible at the primary weight {primary:X8}");
        }

        // node의 무게(셋째 수준이면 그 무게) 바로 앞에 있는 루트 무게다. 규칙이 만든 자리의 것이면 가장 낮은 자리다.
        private ushort WeightBefore(Node node, Strength level)
        {
            uint tertiary = node.Strength == Strength.Tertiary ? node.Weight : CommonTertiary;
            while (node.Strength > Strength.Secondary)
            {
                node = node.Previous!;
            }

            if (node.Tailored)
            {
                return BeforeWeight;
            }

            uint secondary = node.Strength == Strength.Secondary ? node.Weight : CommonSecondary;
            while (node.Strength > Strength.Primary)
            {
                node = node.Previous!;
            }

            if (node.Tailored)
            {
                return BeforeWeight;
            }

            if (level == Strength.Secondary)
            {
                if (node.Weight == 0)
                {
                    SortedSet<ushort> below = root.IgnorableSecondaries.GetViewBetween(0, (ushort)(secondary - 1));
                    return below.Count != 0 ? below.Max : throw Error("[before 2] is not possible before the first combining mark");
                }

                return secondary == CommonSecondary ? BeforeWeight : throw Error("[before 2] needs a common secondary weight");
            }

            if (tertiary <= BeforeWeight || secondary == 0)
            {
                throw Error("[before 3] is not possible at an ignorable character");
            }

            return root.Tertiaries.TryGetValue((node.Weight, (ushort)secondary), out SortedSet<ushort>? weights) &&
                weights.GetViewBetween(0, (ushort)(tertiary - 1)) is { Count: > 0 } lower
                    ? lower.Max
                    : BeforeWeight;
        }

        private void AddRelation(Rule rule)
        {
            int[] prefix = root.Unicode.Decompose(rule.Prefix);
            int[] text = root.Unicode.Decompose(rule.Text);
            if (rule.Strength != Strength.Identical)
            {
                Node node = FindNode(rule.Strength);
                Element last = _elements[^1];
                if (rule.Strength == Strength.Primary && last is { Node: null, Primary: 0 })
                {
                    throw Error("a primary difference after an ignorable character is not possible");
                }

                node = InsertTailored(node, rule.Strength);
                _elements[^1] = Temporary(node, (Strength)Math.Min((int)rule.Strength, (int)last.Strength));
            }

            SetCase(text);
            var elements = new List<Element>(_elements);
            if (rule.Extension.Length != 0)
            {
                elements.AddRange(Elements(root.Unicode.Decompose(rule.Extension), CurrentMappings, root.Unicode));
            }

            // 루트에서 온 문맥은 남긴 채 이 문맥의 대응만 바꾼다(처음 바꾸는 글자는 루트의 것을 복사한다).
            if (!_tailored.TryGetValue(text[0], out List<Mapping>? mappings))
            {
                _tailored.Add(text[0], mappings = new(RootMappings(text[0])));
            }

            var mapping = new Mapping(prefix, text[1..], elements.Where(element => element != default).ToArray());
            int existing = mappings.FindIndex(mapping.HasSameContext);
            if (existing >= 0)
            {
                mappings[existing] = mapping;
            }
            else
            {
                mappings.Add(mapping);
                RootOrder.SortContexts(mappings);
            }
        }

        // 바꾼 글자의 대소문자는 그 글자의 루트 요소에서 온다. 첫째 무게 수가 다르면 남은 것을 마지막 요소에 모은다.
        private void SetCase(int[] text)
        {
            int tailored = _elements.Count(element => element.Strength == Strength.Primary);
            uint[] own = Elements(text, RootMappings, root.Unicode).Where(element => element.Primary != 0).Select(element => element.Case).ToArray();
            var cases = new uint[tailored];
            for (int index = 0; index < own.Length && tailored != 0; ++index)
            {
                if (index < tailored)
                {
                    cases[index] = own[index];
                }
                else if (own[index] != cases[^1])
                {
                    cases[^1] = MixedCaseBits;
                    break;
                }
            }

            int primary = 0;
            for (int index = 0; index < _elements.Count; ++index)
            {
                Element element = _elements[index];
                _elements[index] = element with
                {
                    Case = element.Strength switch
                    {
                        Strength.Primary => cases[primary++],
                        // 셋째 무게뿐인 요소는 대문자 bit를 가진다(5부 "Case Parameters" — 정렬 요소가 바른 꼴이게).
                        Strength.Tertiary => UpperCaseBits,
                        _ => 0
                    }
                };
            }
        }

        // strength 차이를 만들 기준 자리다. 그보다 약한 끝 요소는 버린다.
        private Node FindNode(Strength strength)
        {
            while (_elements.Count > 1 && _elements[^1].Strength > strength)
            {
                _elements.RemoveAt(_elements.Count - 1);
            }

            if (_elements.Count == 0 || _elements[^1].Strength > strength)
            {
                _elements = [default];
            }

            Element last = _elements[^1];
            if (last.Node is not null)
            {
                return last.Node;
            }

            if (last.Primary >= UnassignedStart && last.Primary < TrailingBase)
            {
                throw Error("a rule is relative to an unassigned character");
            }

            return FindRoot(last, strength);
        }

        private Node ListOf(uint primary)
        {
            if (!_lists.TryGetValue(primary, out Node? node))
            {
                _lists.Add(primary, node = new(Strength.Primary, false, primary));
            }

            return node;
        }

        private Node FindRoot(Element element, Strength strength)
        {
            Node node = ListOf(element.Primary);
            if (strength >= Strength.Secondary)
            {
                node = FindWeak(node, element.Secondary, Strength.Secondary);
            }

            return strength >= Strength.Tertiary ? FindWeak(node, element.Tertiary, Strength.Tertiary) : node;
        }

        // node 아래에서 그 수준의 common 무게를 뜻하는 자리다. 따로 적은 자리가 없으면 node가 곧 common이다.
        private static Node FindCommon(Node node, Strength level)
        {
            if (node.Strength >= level)
            {
                return node;
            }

            for (Node? next = node.Next; next is not null && next.Strength >= level; next = next.Next)
            {
                if (next.Strength == level && !next.Tailored)
                {
                    if (next.Weight == CommonOf(level))
                    {
                        return next;
                    }

                    if (next.Weight > CommonOf(level))
                    {
                        break;
                    }
                }
            }

            return node;
        }

        private static Node FindWeak(Node node, ushort weight, Strength level)
        {
            ushort common = CommonOf(level);
            if (weight == common)
            {
                return FindCommon(node, level);
            }

            // common보다 낮은 자리를 처음 만들면 common 자리도 따로 적어야 그 앞뒤를 가릴 수 있다.
            if (weight != 0 && weight < common && ReferenceEquals(FindCommon(node, level), node))
            {
                Node below = InsertAfter(node, new(level, false, weight));
                InsertAfter(below, new(level, false, common));
                return below;
            }

            while (node.Next is { } next)
            {
                if (next.Strength < level)
                {
                    break;
                }

                if (next.Strength == level && !next.Tailored)
                {
                    if (next.Weight == weight)
                    {
                        return next;
                    }

                    if (next.Weight > weight)
                    {
                        break;
                    }
                }

                node = next;
            }

            return InsertAfter(node, new(level, false, weight));
        }

        private static Node InsertTailored(Node node, Strength strength)
        {
            if (strength >= Strength.Secondary)
            {
                node = FindCommon(node, Strength.Secondary);
            }

            if (strength >= Strength.Tertiary)
            {
                node = FindCommon(node, Strength.Tertiary);
            }

            while (node.Next is { } next && next.Strength > strength)
            {
                node = next;
            }

            return InsertAfter(node, new(strength, true, 0));
        }

        private static Node InsertAfter(Node node, Node added)
        {
            added.Previous = node;
            added.Next = node.Next;
            if (node.Next is not null)
            {
                node.Next.Previous = added;
            }

            node.Next = added;
            return added;
        }

        private void AssignWeights(uint primary, Node list)
        {
            int index = root.Primaries.BinarySearch(primary);
            uint primaryLimit = primary == HanBoundary ? HanBoundary + (1u << ImplicitClassShift) : primary + (1u << PrimaryShift);
            ushort secondary = primary == 0 ? (ushort)0 : CommonSecondary;
            ushort tertiary = primary == 0 ? (ushort)0 : CommonTertiary;
            int secondaryLimit = 0;
            int tertiaryLimit = 0;
            for (Node? node = list.Next; node is not null; node = node.Next)
            {
                if (node.Strength == Strength.Tertiary)
                {
                    if (!node.Tailored)
                    {
                        tertiary = (ushort)node.Weight;
                        tertiaryLimit = 0;
                    }
                    else
                    {
                        if (tertiaryLimit == 0)
                        {
                            (tertiary, tertiaryLimit) = tertiary switch
                            {
                                0 => (FirstIgnorableTertiary, IgnorableTertiary),
                                BeforeWeight => (tertiary, CommonTertiary),
                                _ => (tertiary, tertiary + CommonTertiary)
                            };
                        }

                        tertiary = NextWeight(tertiary, tertiaryLimit, "tertiary");
                    }
                }
                else
                {
                    if (node.Strength == Strength.Secondary)
                    {
                        if (!node.Tailored)
                        {
                            secondary = (ushort)node.Weight;
                            secondaryLimit = 0;
                        }
                        else
                        {
                            if (secondaryLimit == 0)
                            {
                                (secondary, secondaryLimit) = secondary switch
                                {
                                    0 => (IgnorableSecondaryBase, IgnorableSecondaryBase + CommonSecondary),
                                    BeforeWeight => (secondary, CommonSecondary),
                                    CommonSecondary => (secondary, IgnorableSecondaryBase),
                                    _ => (secondary, secondary + CommonSecondary)
                                };
                            }

                            secondary = NextWeight(secondary, secondaryLimit, "secondary");
                        }
                    }
                    else
                    {
                        // 암시 무게(한자 등)와 맨 뒤 글자 사이에는 빈 자리가 없다.
                        if (index < 0 || primary >= TrailingBase || ++primary >= primaryLimit)
                        {
                            throw Error($"there is no room for a primary weight after {list.Weight:X8}");
                        }

                        secondary = CommonSecondary;
                        secondaryLimit = 0;
                    }

                    tertiary = secondary == 0 ? (ushort)0 : CommonTertiary;
                    tertiaryLimit = 0;
                }

                if (node.Tailored)
                {
                    node.Final = new(primary, secondary, tertiary, 0);
                }
            }
        }

        private ushort NextWeight(ushort weight, int limit, string level) =>
            weight + 1 < limit ? (ushort)(weight + 1) : throw Error($"the {level} weights do not fit");

        // 관계마다 앞 글자와의 순서가 시험 자료다. 뒤에 다시 정의된 글자·앞 문맥이 있는 규칙은 두 글자만으로 견줄 수 없어 뺀다.
        private void CollectExamples(Tailoring result)
        {
            string Key(Rule rule) => rule.Prefix + "|" + string.Join(' ', root.Unicode.Decompose(rule.Text));
            var last = new Dictionary<string, Rule>(StringComparer.Ordinal);
            foreach (Rule rule in rules.Rules.Where(rule => !rule.Reset))
            {
                last[Key(rule)] = rule;
            }

            int[]? previous = null;
            bool comparable = false;
            foreach (Rule rule in rules.Rules)
            {
                int[] text = root.Unicode.Decompose(rule.Text);
                if (rule.Reset)
                {
                    // "[before n]"·특수 자리는 앞 글자가 아니라 자리라 첫 관계를 견줄 수 없다.
                    bool usable = !rule.Before && rule.Position == SpecialPosition.None && !last.ContainsKey(Key(rule));
                    previous = usable ? text : null;
                    comparable = usable;
                    continue;
                }

                bool own = rule.Prefix.Length == 0 && ReferenceEquals(last[Key(rule)], rule);
                int[] right = text;
                if (own && comparable && previous is not null && rule.Extension.Length == 0)
                {
                    result.Examples.Add(new(rule.Strength, previous, right));
                }

                previous = own && rule.Extension.Length == 0 ? text : null;
                comparable = previous is not null;
            }
        }
    }

    // 코드 포인트를 정렬 요소로 바꾼다(UCA S2 — TextCollator.cpp와 같은 순서). points는 NFD다.
    private static List<Element> Elements(int[] points, Func<int, List<Mapping>> lookup, UnicodeProperties unicode)
    {
        var elements = new List<Element>();
        var left = new List<int>(points);
        for (int at = 0; at < left.Count; ++at)
        {
            List<Mapping> mappings = lookup(left[at]);
            Mapping match = mappings.First(mapping => EndsWith(left, at, mapping.Prefix) && StartsWith(left, at + 1, mapping.Suffix));
            int end = at + 1 + match.Suffix.Length;

            // 떨어진 결합 부호로 축약을 늘린다: 사이에 같거나 높은 부류의 부호가 없는 것만 가져온다.
            int skipped = 0;
            for (int next = end; next < left.Count; ++next)
            {
                int combining = unicode.CombiningClass(left[next]);
                if (combining == 0)
                {
                    break;
                }

                if (combining != skipped)
                {
                    int[] longer = [.. match.Suffix, left[next]];
                    Mapping? extended = mappings.Find(mapping => mapping.Suffix.SequenceEqual(longer) && mapping.Prefix.SequenceEqual(match.Prefix));
                    if (extended is not null)
                    {
                        match = extended;
                        left.RemoveAt(next--);
                        continue;
                    }
                }

                skipped = combining;
            }

            elements.AddRange(match.Elements);
            at = end - 1;
        }

        return elements;
    }

    private static bool StartsWith(List<int> points, int at, int[] expected) =>
        at + expected.Length <= points.Count && !expected.Where((point, index) => points[at + index] != point).Any();

    private static bool EndsWith(List<int> points, int at, int[] expected) =>
        at >= expected.Length && !expected.Where((point, index) => points[at - expected.Length + index] != point).Any();
}

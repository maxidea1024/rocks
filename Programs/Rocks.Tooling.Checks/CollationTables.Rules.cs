using System.Globalization;
using System.Text;

namespace Rocks.Tooling.Checks;

public static partial class CollationTables
{
    /// <summary>정렬 규칙의 관계 세기다. 작을수록 강하다.</summary>
    private enum Strength
    {
        Primary = 0,
        Secondary = 1,
        Tertiary = 2,
        Identical = 3
    }

    /// <summary>특수 자리(<c>[last regular]</c> 등)다. CLDR 규칙에 나오는 것만 있다.</summary>
    private enum SpecialPosition
    {
        None,
        LastTertiaryIgnorable,
        FirstSecondaryIgnorable,
        LastSecondaryIgnorable,
        LastRegular
    }

    /// <summary>규칙 하나다: 자리 잡기(<see cref="Reset"/>)이거나 관계다.</summary>
    private sealed record Rule(bool Reset, Strength Strength, bool Before, SpecialPosition Position, string Prefix, string Text,
        string Extension);

    /// <summary>한 언어의 규칙과 설정이다.</summary>
    private sealed class RuleSet
    {
        public readonly List<Rule> Rules = new();
        public readonly List<string> Reorder = new();
        public readonly HashSet<int> SuppressContractions = new();
        public bool UpperFirst;
        public bool CaseLevel;
        public bool BackwardsSecondary;
        public bool Shifted;

        /// <summary>글자의 대응 말고도 비교를 바꾸는 설정이 있는지다.</summary>
        public bool ChangesComparison => Reorder.Count != 0 || UpperFirst || CaseLevel || BackwardsSecondary || Shifted;
    }

    /// <summary>LDML 정렬 규칙(UTS #35 5부 3절)을 읽는다. 모르는 설정과 문법은 <see cref="FormatException"/>이다.</summary>
    private sealed class RuleParser(string name, string text, RuleSet output, Func<string, string> import)
    {
        private const char IndexMarker = '\uFDD0';
        private const string SurrogatesNotAllowed = "a surrogate is not a character";
        private int _position;

        public void Parse()
        {
            while (true)
            {
                SkipSpace();
                if (_position == text.Length)
                {
                    return;
                }

                char next = text[_position];
                if (next == '[')
                {
                    ParseSetting(Bracket());
                }
                else if (next == '&')
                {
                    ++_position;
                    ParseReset();
                }
                else if (next is '<' or '=')
                {
                    ParseRelation();
                }
                else
                {
                    throw Error($"unexpected '{next}'");
                }
            }
        }

        private FormatException Error(string message) => new($"collation {name}: {message} at {_position}");

        private void SkipSpace()
        {
            while (_position < text.Length)
            {
                if (IsPatternWhiteSpace(text[_position]))
                {
                    ++_position;
                }
                else if (text[_position] == '#')
                {
                    while (_position < text.Length && text[_position] != '\n')
                    {
                        ++_position;
                    }
                }
                else
                {
                    return;
                }
            }
        }

        // Unicode Pattern_White_Space다(ICU 규칙 파서와 같다). 아랍어 규칙은 읽기 좋게 U+200E를 관계 사이에 넣는다. U+3000 같은
        // 그 밖의 공백은 규칙의 글자다.
        private static bool IsPatternWhiteSpace(char value) =>
            value is (>= '\t' and <= '\r') or ' ' or '\u0085' or '\u200E' or '\u200F' or '\u2028' or '\u2029';

        // '['부터 짝이 맞는 ']'까지다(안쪽 집합의 괄호를 센다). 바깥 괄호는 뺀다.
        private string Bracket()
        {
            int start = _position;
            int depth = 0;
            for (; _position < text.Length; ++_position)
            {
                if (text[_position] == '[')
                {
                    ++depth;
                }
                else if (text[_position] == ']' && --depth == 0)
                {
                    ++_position;
                    return string.Join(' ', text[(start + 1)..(_position - 1)].Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries));
                }
            }

            throw Error("unterminated '['");
        }

        private void ParseSetting(string setting)
        {
            string[] words = setting.Split(' ');
            switch (words[0])
            {
                case "normalization":
                case "optimize":
                case "strength":
                    // 결과를 바꾸지 않는다: 정규화는 늘 하고, optimize는 ICU 표 크기 힌트이고, 수준은 부르는 쪽이 고른다.
                    return;
                case "import":
                    if (words.Length != 2)
                    {
                        throw Error($"malformed import '{setting}'");
                    }

                    new RuleParser(name + "+" + words[1], import(words[1]), output, import).Parse();
                    return;
                case "reorder":
                    if (output.Reorder.Count != 0)
                    {
                        throw Error("reorder is given twice");
                    }

                    output.Reorder.AddRange(words[1..]);
                    return;
                case "suppressContractions":
                    // 규칙을 풀기 전에 한 번 적용하므로 규칙보다 앞에 있어야 한다.
                    if (output.Rules.Count != 0)
                    {
                        throw Error("suppressContractions after a rule");
                    }

                    AddSet(setting["suppressContractions".Length..].Trim());
                    return;
            }

            switch (setting)
            {
                case "caseFirst upper":
                    output.UpperFirst = true;
                    return;
                case "caseLevel on":
                    output.CaseLevel = true;
                    return;
                case "backwards 2":
                    output.BackwardsSecondary = true;
                    return;
                case "alternate shifted":
                    output.Shifted = true;
                    return;
                default:
                    throw Error($"unknown setting '{setting}'");
            }
        }

        // suppressContractions의 집합은 글자 나열("[Ии]")과 구간("[ก-ฮ]")만 쓴다.
        private void AddSet(string set)
        {
            if (!set.StartsWith('[') || !set.EndsWith(']'))
            {
                throw Error($"malformed set '{set}'");
            }

            int[] points = Points(set[1..^1].Replace(" ", ""));
            for (int index = 0; index < points.Length; ++index)
            {
                if (points[index] is '[' or ']' or '\\' or '^' or '&' or '{')
                {
                    throw Error($"unsupported set '{set}'");
                }

                if (index + 2 < points.Length && points[index + 1] == '-')
                {
                    if (points[index + 2] < points[index])
                    {
                        throw Error($"a range of the set '{set}' ends before its start");
                    }

                    for (int point = points[index]; point <= points[index + 2]; ++point)
                    {
                        output.SuppressContractions.Add(point);
                    }

                    index += 2;
                }
                else
                {
                    output.SuppressContractions.Add(points[index]);
                }
            }
        }

        private void ParseReset()
        {
            SkipSpace();
            Strength strength = Strength.Identical;
            bool before = false;
            SpecialPosition position = SpecialPosition.None;
            while (_position < text.Length && text[_position] == '[')
            {
                string bracket = Bracket();
                switch (bracket)
                {
                    case "before 1":
                    case "before 2":
                    case "before 3":
                        before = true;
                        strength = (Strength)(bracket[^1] - '1');
                        break;
                    case "last tertiary ignorable":
                        position = SpecialPosition.LastTertiaryIgnorable;
                        break;
                    case "first secondary ignorable":
                        position = SpecialPosition.FirstSecondaryIgnorable;
                        break;
                    case "last secondary ignorable":
                        position = SpecialPosition.LastSecondaryIgnorable;
                        break;
                    case "last regular":
                        position = SpecialPosition.LastRegular;
                        break;
                    default:
                        throw Error($"unknown reset position '{bracket}'");
                }

                SkipSpace();
            }

            string anchor = position == SpecialPosition.None ? ParseString() : "";
            if (position == SpecialPosition.None && anchor.Length == 0)
            {
                throw Error("empty reset");
            }

            output.Rules.Add(new(true, strength, before, position, "", anchor, ""));
        }

        private void ParseRelation()
        {
            Strength strength;
            if (text[_position] == '=')
            {
                ++_position;
                strength = Strength.Identical;
            }
            else
            {
                int count = 0;
                while (_position < text.Length && text[_position] == '<')
                {
                    ++_position;
                    ++count;
                }

                // 네째 수준은 두지 않으므로 '<<<<'는 '='다(5.11절).
                strength = count switch
                {
                    1 => Strength.Primary,
                    2 => Strength.Secondary,
                    3 => Strength.Tertiary,
                    4 => Strength.Identical,
                    _ => throw Error("too many '<'")
                };
            }

            if (_position < text.Length && text[_position] == '*')
            {
                ++_position;
                ParseStarred(strength);
                return;
            }

            string first = ParseString();
            string prefix = "";
            string extension = "";
            if (_position < text.Length && text[_position] == '|')
            {
                ++_position;
                prefix = NotEmpty(first, "context before '|'");
                first = ParseString();
            }

            if (_position < text.Length && text[_position] == '/')
            {
                ++_position;
                extension = NotEmpty(ParseString(), "expansion after '/'");
            }

            first = NotEmpty(first, "relation");

            // 중국어 규칙은 색인(발음 머리글자)용 자리를 U+FDD0으로 시작하는 가짜 축약으로 둔다. 우리는 색인을 만들지 않는다.
            if (first[0] == IndexMarker)
            {
                return;
            }

            output.Rules.Add(new(false, strength, false, SpecialPosition.None, prefix, first, extension));
        }

        private static bool IsSurrogatePoint(int point) => point is >= 0xD800 and <= 0xDFFF;

        private string NotEmpty(string value, string what) => value.Length != 0 ? value : throw Error($"empty {what}");

        // "<*abc"·"<*a-z": 코드 포인트마다 관계 하나다. 구간은 앞 글자 다음부터 '-' 뒤의 첫 글자까지다(인용한 '-'는 글자다).
        private void ParseStarred(Strength strength)
        {
            void Add(int point) => output.Rules.Add(new(false, strength, false, SpecialPosition.None, "", char.ConvertFromUtf32(point), ""));

            int[] points = Points(NotEmpty(ParseString(), "relation"));
            while (true)
            {
                Array.ForEach(points, Add);
                if (_position == text.Length || text[_position] != '-')
                {
                    return;
                }

                ++_position;
                int previous = points[^1];
                points = Points(NotEmpty(ParseString(), "end of a range"));
                if (points[0] < previous)
                {
                    throw Error("a range ends before its start");
                }

                for (int point = previous + 1; point < points[0]; ++point)
                {
                    Add(IsSurrogatePoint(point) ? throw Error(SurrogatesNotAllowed) : point);
                }
            }
        }

        // 공백이나 문법 글자 앞까지의 글자들이다(ICU parseString과 같다). 뒤의 공백은 건너뛴다.
        private string ParseString()
        {
            SkipSpace();
            var result = new StringBuilder();
            while (_position < text.Length && !IsPatternWhiteSpace(text[_position]))
            {
                string piece = ParsePiece();
                if (piece.Length == 0)
                {
                    break;
                }

                result.Append(piece);
            }

            SkipSpace();
            return result.ToString();
        }

        // 인용하지 않은 ASCII 기호는 모두 문법 글자다(ICU isSyntaxChar와 같다). 글자로 쓰려면 인용하거나 escape한다.
        private static bool IsSyntax(char value) => value is > ' ' and <= '~' && !char.IsAsciiLetterOrDigit(value);

        // 글자 하나(인용·escape 포함)를 읽는다. 문법 글자나 끝이면 빈 문자열이다.
        private string ParsePiece()
        {
            char next = text[_position];
            if (next == '\\')
            {
                return ParseEscape();
            }

            if (next != '\'')
            {
                if (IsSyntax(next))
                {
                    return "";
                }

                int length = char.IsSurrogatePair(text, _position) ? 2 : 1;
                _position += length;
                return text.Substring(_position - length, length);
            }

            // ''는 작은따옴표 하나, '…'는 인용이다(안쪽 ''도 작은따옴표).
            ++_position;
            if (_position < text.Length && text[_position] == '\'')
            {
                ++_position;
                return "'";
            }

            var quoted = new StringBuilder();
            while (_position < text.Length)
            {
                if (text[_position] == '\\')
                {
                    quoted.Append(ParseEscape());
                }
                else if (text[_position] != '\'')
                {
                    quoted.Append(text[_position++]);
                }
                else if (_position + 1 < text.Length && text[_position + 1] == '\'')
                {
                    quoted.Append('\'');
                    _position += 2;
                }
                else
                {
                    ++_position;
                    return quoted.Length != 0 ? quoted.ToString() : throw Error("empty quotation");
                }
            }

            throw Error("unterminated quotation");
        }

        private string ParseEscape()
        {
            char kind = _position + 1 < text.Length ? text[_position + 1] : throw Error("unterminated escape");
            int digits = kind switch
            {
                'u' => 4,
                'U' => 8,
                _ => 0
            };
            if (digits == 0)
            {
                _position += 2;
                return char.IsAsciiLetterOrDigit(kind) ? throw Error($"unknown escape '\\{kind}'") : kind.ToString();
            }

            if (_position + 2 + digits > text.Length ||
                !int.TryParse(text.AsSpan(_position + 2, digits), NumberStyles.HexNumber, CultureInfo.InvariantCulture, out int value))
            {
                throw Error("malformed escape");
            }

            _position += 2 + digits;
            return value is < 0 or > LastPoint || IsSurrogatePoint(value) ? throw Error(SurrogatesNotAllowed) : char.ConvertFromUtf32(value);
        }
    }

    private static int[] Points(string text)
    {
        var points = new List<int>(text.Length);
        for (int index = 0; index < text.Length; ++index)
        {
            int point = char.ConvertToUtf32(text, index);
            points.Add(point);
            index += point > char.MaxValue ? 1 : 0;
        }

        return points.ToArray();
    }
}

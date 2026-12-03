using System.Globalization;
using System.Numerics;

namespace Rocks.MetaCompiler;

/// <summary>
/// 리플렉션 헤더의 정수 상수식을 평가한다(Docs/Design/ReflectionHeaderParser.ko.md 6.1·6.2절 — 열거자 초기값·C 배열 크기). 값은 생성 코드의
/// static_assert가 컴파일러 값과 한 번 더 대조한다.
/// <list type="bullet">
/// <item>받는 것: 10·16·8·2진 정수 리터럴(접미사 u·l·ll·z, 숫자 구분자), 이름(<paramref name="names"/> — 앞 열거자·리플렉션 상수), 괄호, 단항
/// <c>+ - ~ !</c>, 이항 <c>* / % + - &lt;&lt; &gt;&gt; &amp; ^ |</c>(C++ 우선순위), <c>static_cast&lt;정수 형식&gt;(식)</c>, <c>정수 형식{식}</c>·<c>정수 형식(식)</c>,
/// <c>NumericLimits&lt;정수 형식&gt;::Min()</c>·<c>Max()</c>.</item>
/// <item>계산은 정수(BigInteger)로 하고 캐스트는 대상 형식으로 자른다. 0으로 나눔, 음수·폭 이상 시프트, 모르는 이름·구성은 실패다.</item>
/// </list>
/// </summary>
internal static class IntegerConstantEvaluator
{
    // 정수 형식 철자(정규 철자) → (비트 수, 부호)다.
    private static readonly Dictionary<string, (int Bits, bool Signed)> IntegerTypes = new(StringComparer.Ordinal)
    {
        ["signed char"] = (8, true),
        ["unsigned char"] = (8, false),
        ["char"] = (8, true),
        ["short"] = (16, true),
        ["unsigned short"] = (16, false),
        ["int"] = (32, true),
        ["unsigned int"] = (32, false),
        ["long long"] = (64, true),
        ["unsigned long long"] = (64, false),
        ["long"] = (64, true),
        ["unsigned long"] = (64, false),
        ["bool"] = (1, false)
    };

    /// <summary>
    /// tokens를 평가한다. names는 이름 → 값, resolveType은 형식 토큰 → 정규 철자(캐스트·NumericLimits 인자)다. resolveName은 names에 없는 이름(토큰을 이은
    /// 철자, 예: <c>detail::Count</c>)을 찾는다(리플렉션 상수 — 이름 찾기 범위는 호출자가 정한다, 없으면 null).
    /// </summary>
    public static bool TryEvaluate(IReadOnlyList<CppToken> tokens, IReadOnlyDictionary<string, BigInteger> names,
        Func<IReadOnlyList<CppToken>, string?> resolveType, out BigInteger value, out string? error, Func<string, BigInteger?>? resolveName = null)
    {
        var parser = new Parser(tokens, names, resolveType, resolveName);
        try
        {
            value = parser.Expression(0);
            if (!parser.AtEnd)
            {
                throw new FormatException($"unexpected '{parser.Current.Text}'");
            }

            error = null;
            return true;
        }
        catch (FormatException failure)
        {
            value = BigInteger.Zero;
            error = failure.Message;
            return false;
        }
    }

    /// <summary>정수 형식 정규 철자의 값 범위다(정수 형식이 아니면 거짓).</summary>
    public static bool TryGetRange(string spelling, out BigInteger min, out BigInteger max)
    {
        if (!IntegerTypes.TryGetValue(spelling, out (int Bits, bool Signed) type))
        {
            min = max = BigInteger.Zero;
            return false;
        }

        min = type.Signed ? -(BigInteger.One << (type.Bits - 1)) : BigInteger.Zero;
        max = type.Signed ? (BigInteger.One << (type.Bits - 1)) - 1 : (BigInteger.One << type.Bits) - 1;
        return true;
    }

    private sealed class Parser(IReadOnlyList<CppToken> tokens, IReadOnlyDictionary<string, BigInteger> names, Func<IReadOnlyList<CppToken>, string?> resolveType,
        Func<string, BigInteger?>? resolveName)
    {
        private int index;

        public bool AtEnd => index >= tokens.Count;

        public CppToken Current => tokens[index];

        // 우선순위 상승 파서다. 등급: | 1, ^ 2, & 3, << >> 4, + - 5, * / % 6. '>>'는 붙은 '>' 둘이다.
        public BigInteger Expression(int minimum)
        {
            BigInteger left = Unary();
            while (!AtEnd && Operator() is (string op, int level) && level > minimum)
            {
                index += op == ">>" ? 2 : 1;
                BigInteger right = Expression(level);
                left = Apply(op, left, right);
            }

            return left;
        }

        private (string, int)? Operator()
        {
            CppToken token = Current;
            if (token.IsPunctuator(">") && index + 1 < tokens.Count && tokens[index + 1].IsPunctuator(">") && !tokens[index + 1].LeadingSpace)
            {
                return (">>", 4);
            }

            return token.Kind != CppTokenKind.Punctuator ? null : token.Text switch
            {
                "|" => ("|", 1),
                "^" => ("^", 2),
                "&" => ("&", 3),
                "<<" => ("<<", 4),
                "+" or "-" => (token.Text, 5),
                "*" or "/" or "%" => (token.Text, 6),
                _ => null
            };
        }

        private static BigInteger Apply(string op, BigInteger left, BigInteger right)
        {
            switch (op)
            {
                case "|":
                    return left | right;
                case "^":
                    return left ^ right;
                case "&":
                    return left & right;
                case "+":
                    return left + right;
                case "-":
                    return left - right;
                case "*":
                    return left * right;
                case "/" or "%":
                    if (right.IsZero)
                    {
                        throw new FormatException("division by zero");
                    }

                    return op == "/" ? BigInteger.Divide(left, right) : BigInteger.Remainder(left, right);
                default:
                    if (right.Sign < 0 || right >= 64)
                    {
                        throw new FormatException($"shift by {right} is out of range");
                    }

                    return op == "<<" ? left << (int)right : left >> (int)right;
            }
        }

        private BigInteger Unary()
        {
            if (AtEnd)
            {
                throw new FormatException("missing operand");
            }

            CppToken token = Current;
            if (token.Kind == CppTokenKind.Punctuator && token.Text is "+" or "-" or "~" or "!")
            {
                ++index;
                BigInteger operand = Unary();
                return token.Text switch
                {
                    "+" => operand,
                    "-" => -operand,
                    "~" => -operand - 1,
                    _ => operand.IsZero ? BigInteger.One : BigInteger.Zero
                };
            }

            if (token.IsPunctuator("("))
            {
                ++index;
                BigInteger inner = Expression(0);
                Expect(")");
                return inner;
            }

            if (token.Kind == CppTokenKind.Number)
            {
                ++index;
                return Literal(token.Text);
            }

            if (token.IsIdentifier("static_cast"))
            {
                ++index;
                Expect("<");
                string type = TypeUntil(">");
                Expect("(");
                BigInteger operand = Expression(0);
                Expect(")");
                return Cast(type, operand);
            }

            if (token.IsIdentifier("NumericLimits"))
            {
                ++index;
                Expect("<");
                string type = TypeUntil(">");
                Expect("::");
                string member = AtEnd ? "" : Current.Text;
                ++index;
                Expect("(");
                Expect(")");
                (int bits, bool signed) = Integer(type);
                return member switch
                {
                    "Min" => signed ? -(BigInteger.One << (bits - 1)) : BigInteger.Zero,
                    "Max" => signed ? (BigInteger.One << (bits - 1)) - 1 : (BigInteger.One << bits) - 1,
                    _ => throw new FormatException($"NumericLimits::{member} is not supported")
                };
            }

            if (token.Kind == CppTokenKind.Identifier)
            {
                // 형식 이름 + {식}·(식)은 함수형 캐스트다. 그 밖은 이름(앞 열거자·상수)이다.
                int start = index;
                var spelled = new List<CppToken>();
                while (!AtEnd && (Current.Kind == CppTokenKind.Identifier || Current.IsPunctuator("::")))
                {
                    spelled.Add(Current);
                    ++index;
                }

                if (!AtEnd && (Current.IsPunctuator("{") || Current.IsPunctuator("(")) && resolveType(spelled) is string castType && IntegerTypes.ContainsKey(castType))
                {
                    string close = Current.IsPunctuator("{") ? "}" : ")";
                    ++index;
                    BigInteger operand = Expression(0);
                    Expect(close);
                    return Cast(castType, operand);
                }

                string name = string.Concat(spelled.Select(part => part.Text));
                if (names.TryGetValue(name, out BigInteger known) || names.TryGetValue(spelled[^1].Text, out known))
                {
                    return known;
                }

                if (resolveName?.Invoke(name) is BigInteger constant)
                {
                    return constant;
                }

                index = start;
                throw new FormatException($"unknown name '{name}' in a constant expression");
            }

            throw new FormatException($"unexpected '{token.Text}' in a constant expression");
        }

        private string TypeUntil(string close)
        {
            var spelled = new List<CppToken>();
            while (!AtEnd && !Current.IsPunctuator(close))
            {
                spelled.Add(Current);
                ++index;
            }

            Expect(close);
            return resolveType(spelled) ?? throw new FormatException("unknown type in a constant expression: " + string.Join(" ", spelled.Select(part => part.Text)));
        }

        private static BigInteger Cast(string type, BigInteger value)
        {
            (int bits, bool signed) = Integer(type);
            BigInteger modulus = BigInteger.One << bits;
            BigInteger wrapped = ((value % modulus) + modulus) % modulus;
            return signed && wrapped >= modulus >> 1 ? wrapped - modulus : wrapped;
        }

        private static (int Bits, bool Signed) Integer(string type) =>
            IntegerTypes.TryGetValue(type, out (int, bool) shape) ? shape : throw new FormatException($"'{type}' is not an integer type");

        private static BigInteger Literal(string text)
        {
            string digits = text.Replace("'", "", StringComparison.Ordinal).TrimEnd('u', 'U', 'l', 'L', 'z', 'Z');
            try
            {
                if (digits.StartsWith("0x", StringComparison.OrdinalIgnoreCase))
                {
                    return BigInteger.Parse("0" + digits[2..], NumberStyles.AllowHexSpecifier, CultureInfo.InvariantCulture);
                }

                if (digits.StartsWith("0b", StringComparison.OrdinalIgnoreCase))
                {
                    return digits[2..].Aggregate(BigInteger.Zero, (total, bit) => bit is '0' or '1' ? total * 2 + (bit - '0') : throw new FormatException("bad binary literal"));
                }

                if (digits.Length > 1 && digits[0] == '0')
                {
                    return digits[1..].Aggregate(BigInteger.Zero, (total, digit) => digit is >= '0' and <= '7' ? total * 8 + (digit - '0') : throw new FormatException("bad octal literal"));
                }

                return BigInteger.Parse(digits, NumberStyles.None, CultureInfo.InvariantCulture);
            }
            catch (FormatException)
            {
                throw new FormatException($"'{text}' is not an integer literal");
            }
        }

        private void Expect(string punctuator)
        {
            if (AtEnd || !Current.IsPunctuator(punctuator))
            {
                throw new FormatException($"expected '{punctuator}' in a constant expression");
            }

            ++index;
        }
    }
}

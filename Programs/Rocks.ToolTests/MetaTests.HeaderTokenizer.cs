using Rocks.MetaCompiler;

namespace Rocks.ToolTests;

internal static partial class MetaTests
{
    // 리플렉션 헤더 토큰화(Docs/Design/ReflectionHeaderParser.ko.md 7절 HP1). 규칙마다 양성·음성이다.
    private static void RegisterHeaderTokenizer(MetaContext context)
    {
        TestSuite suite = context.Suite;
        static string Spell(IReadOnlyList<CppToken> tokens) => string.Join(" ", tokens.Select(token => token.Text));

        static MetadataException Rejects(string text)
        {
            try
            {
                CppTokenizer.Tokenize("Header.h", text);
            }
            catch (MetadataException error)
            {
                return error;
            }

            throw new InvalidOperationException("tokenizer accepted: " + text);
        }

        suite.Add("Meta.HeaderTokenizerSplitsTokens", () =>
        {
            IReadOnlyList<CppToken> tokens = CppTokenizer.Tokenize("Header.h", "namespace rocks::ui { struct A : public B<C<int>> { int x = a >> 2; }; }");
            Verify.Equal("namespace rocks :: ui { struct A : public B < C < int > > { int x = a > > 2 ; } ; }", Spell(tokens),
                "'>' is always one token (template close and shift are told apart by the parser)");
            Verify.Equal(CppTokenKind.Number, tokens.First(token => token.Text == "2").Kind, "number kind");
            Verify.That(tokens[^7].LeadingSpace && !tokens[^6].LeadingSpace, "'>>' halves: the second '>' has no leading space");
            return Task.CompletedTask;
        });
        suite.Add("Meta.HeaderTokenizerLinesAndSplices", () =>
        {
            // 줄 이음은 토큰을 잇고, 줄 번호는 토큰 첫 글자의 물리 줄이다. \r\n도 줄 하나다.
            string text = "int al\\\npha = 1;\r\n#define X \\\n  y\r\nint z;\n";
            IReadOnlyList<CppToken> tokens = CppTokenizer.Tokenize("Header.h", text);
            Verify.Equal("int alpha = 1 ; # define X y int z ;", Spell(tokens), "splices join tokens");
            CppToken hash = tokens.First(token => token.Text == "#");
            Verify.That(hash.StartOfLine && hash.Line == 3, $"directive starts line 3 (got {hash.Line})");
            CppToken y = tokens.First(token => token.Text == "y");
            Verify.That(!y.StartOfLine && y.Line == 4, "a spliced directive continues the logical line");
            CppToken z = tokens.First(token => token.Text == "z");
            Verify.Equal(5, z.Line, "line after a spliced line");
            Verify.That(tokens.First(token => token.Text == "int" && token.Line == 5).StartOfLine, "first token of a logical line");
            return Task.CompletedTask;
        });
        suite.Add("Meta.HeaderTokenizerComments", () =>
        {
            // 줄 주석은 줄 이음으로 다음 줄까지 이어진다. 주석은 공백이다(앞 공백 표시).
            string text = "a// ROCKS_PROPERTY() \\\nhidden\nb/* ROCKS_CLASS() */c\n/* multi\nline */ d";
            IReadOnlyList<CppToken> tokens = CppTokenizer.Tokenize("Header.h", text);
            Verify.Equal("a b c d", Spell(tokens), "comment text never becomes tokens");
            Verify.That(tokens[2].LeadingSpace, "a block comment counts as whitespace");
            Verify.Equal(5, tokens[3].Line, "line after a multi-line comment");
            Verify.Contains("unterminated block comment", Rejects("a /* open").Message, "unterminated block comment");
            return Task.CompletedTask;
        });
        suite.Add("Meta.HeaderTokenizerLiterals", () =>
        {
            string text = "x(\"a\\\"b\", '\"', '\\'', L\"w\", u8\"u\", R\"tag(raw \"quote\" )\" end)tag\", u8R\"(r)\", 1'000, 0x1F'FFu, 1.5e-3f, \"s\"sv)";
            IReadOnlyList<CppToken> tokens = CppTokenizer.Tokenize("Header.h", text);
            string[] literals = [.. tokens.Where(token => token.Kind is CppTokenKind.String or CppTokenKind.Character or CppTokenKind.Number).Select(token => token.Text)];
            Verify.Equal("\"a\\\"b\"|'\"'|'\\''|L\"w\"|u8\"u\"|R\"tag(raw \"quote\" )\" end)tag\"|u8R\"(r)\"|1'000|0x1F'FFu|1.5e-3f|\"s\"sv",
                string.Join("|", literals), "literal spellings are kept verbatim");
            // 숫자 구분자 뒤의 식별자는 숫자 밖이고, 문자 리터럴로 오인되지 않는다.
            Verify.Equal("int n = 1'000 ; ROCKS_WITH_EDITOR", Spell(CppTokenizer.Tokenize("Header.h", "int n = 1'000; ROCKS_WITH_EDITOR")), "digit separator");
            // raw string 안의 줄 이음은 되돌려진다(글자 그대로).
            CppToken raw = CppTokenizer.Tokenize("Header.h", "R\"(a\\\nb)\"")[0];
            Verify.Equal("R\"(a\\\nb)\"", raw.Text, "splices are reverted inside raw strings");
            Verify.Contains("unterminated string", Rejects("\"open\nx").Message, "string must close on its line");
            Verify.Contains("unterminated character", Rejects("'a").Message, "character must close");
            Verify.Contains("unterminated raw string", Rejects("R\"x(never").Message, "raw string must close");
            Verify.Contains("invalid raw string delimiter", Rejects("R\"a b(x)a b\"").Message, "raw delimiter has no spaces");
            Verify.Contains("cannot start a C++ token", Rejects("int @x;").Message, "unknown character");
            return Task.CompletedTask;
        });
        suite.Add("Meta.HeaderTokenizerLeadingSpaceForStringification", () =>
        {
            // ROCKS_PROPERTY(Category = "A b",ReadOnly) — 문자열화는 토큰 사이 공백을 하나로, 없는 곳은 그대로 둔다.
            IReadOnlyList<CppToken> tokens = CppTokenizer.Tokenize("Header.h", "ROCKS_PROPERTY(Category =   \"A b\",ReadOnly)");
            string joined = string.Concat(tokens.Skip(2).Take(5).Select((token, index) => (index != 0 && token.LeadingSpace ? " " : "") + token.Text));
            Verify.Equal("Category = \"A b\",ReadOnly", joined, "stringification spacing");
            return Task.CompletedTask;
        });
    }
}

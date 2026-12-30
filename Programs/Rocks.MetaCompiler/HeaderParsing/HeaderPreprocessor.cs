namespace Rocks.MetaCompiler;

/// <summary>
/// 리플렉션 헤더의 전처리 지시문을 따라 살아 있는 토큰만 남긴다(Docs/Design/ReflectionHeaderParser.ko.md 7절). 매크로는 펼치지 않고 include는 따라가지
/// 않는다(UE UHT와 같다 — <c>UHT/Parsers/UhtHeaderFileParser.cs:835-1018</c>).
/// <list type="bullet">
/// <item>조건은 지금 clang 앞단의 본 실행과 같은 에디터 조합으로 평가한다: <c>0</c>·<c>1</c>·<c>ROCKS_WITH_EDITOR</c>·<c>ROCKS_WITH_EDITOR_DATA</c>(둘 다 1)와 그
/// 부정·<c>defined(…)</c>만 인식한다.</item>
/// <item>인식하지 못한 조건이 나오면 그 사슬(<c>#if</c>부터 <c>#endif</c>까지 남은 가지 모두)을 건너뛴다. 리플렉션 표지가 그런 블록 안에 있으면 안 된다는
/// 규칙(RMC2501)은 조건 블록 스캔이 따로 판정한다.</item>
/// <item><c>#include</c>·<c>#define</c>·<c>#undef</c>·<c>#pragma</c>·<c>#error</c>·<c>#warning</c>·<c>#line</c>은 토큰에서 뺀다.</item>
/// <item>짝이 맞지 않는 <c>#else</c>·<c>#elif</c>·<c>#endif</c>, 닫히지 않은 <c>#if</c>는 RMC2000이다.</item>
/// </list>
/// </summary>
internal static class HeaderPreprocessor
{
    private enum Condition { True, False, Unknown }

    // 조건 사슬 하나의 상태다. Taken은 앞 가지 중 하나가 참이었는가, Unknown은 사슬을 통째로 건너뛰는가다.
    private sealed class Chain(int line)
    {
        public int Line { get; } = line;

        public bool Active { get; set; }

        public bool Taken { get; set; }

        public bool Unknown { get; set; }

        public bool EditorData { get; set; }

        public bool Editor { get; set; }

        public bool SeenElse { get; set; }
    }

    /// <summary>tokens에서 지시문을 처리해 살아 있는 토큰을 돌려준다.</summary>
    /// <exception cref="MetadataException">짝이 맞지 않는 조건 지시문(RMC2000).</exception>
    public static IReadOnlyList<ActiveToken> Filter(string file, IReadOnlyList<CppToken> tokens)
    {
        var active = new List<ActiveToken>(tokens.Count);
        var chains = new List<Chain>();
        int index = 0;
        while (index < tokens.Count)
        {
            CppToken token = tokens[index];
            if (token.StartOfLine && token.IsPunctuator("#"))
            {
                int end = index + 1;
                while (end < tokens.Count && !tokens[end].StartOfLine)
                {
                    ++end;
                }

                Directive(file, token.Line, tokens, index + 1, end, chains);
                index = end;
                continue;
            }

            if (chains.All(chain => chain.Active))
            {
                Chain? innermost = chains.LastOrDefault(chain => chain.EditorData || chain.Editor);
                active.Add(new(token, innermost?.EditorData ?? false, innermost?.Editor ?? false));
            }

            ++index;
        }

        if (chains.Count != 0)
        {
            throw Error(file, chains[^1].Line, "#if without #endif");
        }

        return active;
    }

    private static void Directive(string file, int line, IReadOnlyList<CppToken> tokens, int start, int end, List<Chain> chains)
    {
        string name = start < end ? tokens[start].Text : "";
        List<CppToken> rest = [.. tokens.Skip(start + 1).Take(end - start - 1)];
        bool parentActive = chains.All(chain => chain.Active);
        switch (name)
        {
            case "if" or "ifdef" or "ifndef":
                {
                    var chain = new Chain(line);
                    Condition condition = name == "if" ? Evaluate(rest) : DefinedCondition(rest, name == "ifndef");
                    Enter(chain, condition, rest, parentActive);
                    chains.Add(chain);
                    break;
                }

            case "elif" or "elifdef" or "elifndef":
                {
                    Chain chain = Top(file, line, chains, name);
                    if (chain.SeenElse)
                    {
                        throw Error(file, line, $"#{name} after #else");
                    }

                    if (chain.Unknown || chain.Taken)
                    {
                        chain.Active = false;
                        chain.EditorData = chain.Editor = false;
                        break;
                    }

                    Condition condition = name == "elif" ? Evaluate(rest) : DefinedCondition(rest, name == "elifndef");
                    Enter(chain, condition, rest, parentActive && chains.Take(chains.Count - 1).All(outer => outer.Active));
                    break;
                }

            case "else":
                {
                    Chain chain = Top(file, line, chains, name);
                    if (chain.SeenElse)
                    {
                        throw Error(file, line, "second #else");
                    }

                    chain.SeenElse = true;
                    chain.EditorData = chain.Editor = false;
                    chain.Active = !chain.Unknown && !chain.Taken && chains.Take(chains.Count - 1).All(outer => outer.Active);
                    chain.Taken = true;
                    break;
                }

            case "endif":
                Top(file, line, chains, name);
                chains.RemoveAt(chains.Count - 1);
                break;
            default:
                // include·define·undef·pragma·error·warning·line과 빈 지시문(#)은 토큰에서 뺀다. 건너뛴 가지의 지시문도 같다.
                break;
        }
    }

    // 사슬의 새 가지에 들어간다. 모르는 조건이면 사슬 전체를 건너뛴다(앞 가지가 이미 참이 아니었을 때만 — 위 elif 처리).
    private static void Enter(Chain chain, Condition condition, IReadOnlyList<CppToken> rest, bool outerActive)
    {
        if (condition == Condition.Unknown)
        {
            chain.Unknown = true;
            chain.Active = false;
            return;
        }

        bool taken = condition == Condition.True;
        chain.Active = taken && outerActive;
        chain.Taken = taken;
        string spelling = string.Join(" ", rest.Select(token => token.Text));
        chain.EditorData = taken && spelling == ConditionalScan.EditorDataCondition;
        chain.Editor = taken && spelling == ConditionalScan.EditorCondition;
    }

    private static Chain Top(string file, int line, List<Chain> chains, string name) =>
        chains.Count != 0 ? chains[^1] : throw Error(file, line, $"#{name} without #if");

    // #ifdef X·#ifndef X: 아는 매크로(에디터 조합의 둘)만 판정한다. 그 밖은 모른다(정의 여부는 include를 따라가야 안다).
    private static Condition DefinedCondition(IReadOnlyList<CppToken> rest, bool negate)
    {
        if (rest.Count != 1 || rest[0].Kind != CppTokenKind.Identifier || !IsEditorMacro(rest[0].Text))
        {
            return Condition.Unknown;
        }

        return negate ? Condition.False : Condition.True;
    }

    // 인식하는 #if 식: 0, 1, ROCKS_WITH_EDITOR, ROCKS_WITH_EDITOR_DATA, defined(X)·defined X(X는 위 둘), 그 앞의 ! 반복, 바깥 괄호.
    private static Condition Evaluate(IReadOnlyList<CppToken> rest)
    {
        int start = 0;
        int end = rest.Count;
        bool negate = false;
        while (true)
        {
            while (end - start >= 2 && rest[start].IsPunctuator("(") && rest[end - 1].IsPunctuator(")"))
            {
                ++start;
                --end;
            }

            if (end - start >= 2 && rest[start].IsPunctuator("!"))
            {
                negate = !negate;
                ++start;
                continue;
            }

            break;
        }

        Condition value = Condition.Unknown;
        if (end - start == 1)
        {
            CppToken only = rest[start];
            value = only.Kind == CppTokenKind.Number && only.Text is "0" or "1" ? (only.Text == "1" ? Condition.True : Condition.False)
                : only.Kind == CppTokenKind.Identifier && IsEditorMacro(only.Text) ? Condition.True
                : Condition.Unknown;
        }
        else if (end - start >= 2 && rest[start].IsIdentifier("defined"))
        {
            List<CppToken> operand = [.. rest.Skip(start + 1).Take(end - start - 1).Where(token => !token.IsPunctuator("(") && !token.IsPunctuator(")"))];
            value = operand.Count == 1 && operand[0].Kind == CppTokenKind.Identifier && IsEditorMacro(operand[0].Text) ? Condition.True : Condition.Unknown;
        }

        return value == Condition.Unknown ? value : (value == Condition.True) != negate ? Condition.True : Condition.False;
    }

    private static bool IsEditorMacro(string name) => name is ConditionalScan.EditorCondition or ConditionalScan.EditorDataCondition;

    private static MetadataException Error(string file, int line, string message) =>
        new MetadataException("reflected header preprocessor: " + message, "RMC2000",
            "Balance the conditional directives of the reflected header.").At(new SourceSite(file, line));
}

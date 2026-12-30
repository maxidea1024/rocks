namespace Rocks.MetaCompiler;

// ReflectionHeaderParser 중 선언 하나의 끝 찾기(ReadDeclaration)와 데이터 멤버 선언자 나누기(SplitDeclarator)다.
internal sealed partial class ReflectionHeaderParser
{
    // 읽은 선언이다. Tokens는 ';'·본문 전까지의 토큰(본문·초기화 목록 제외 — 함수면 매개변수 괄호까지와 그 뒤 한정자), FunctionLike는 초기화식('=') 전에
    // 매개변수 괄호가 왔는가, DeclaratorParen은 그 괄호가 선언자 괄호인가((*fp)(…) 함수 포인터 데이터 멤버), ParameterOpen·ParameterClose는 Tokens 안
    // 매개변수 괄호 자리, HasBody는 함수 본문이 있었는가다.
    // NameIndex는 함수 이름 토큰 자리다(보통 ParameterOpen - 1, 배열 참조·함수 포인터를 돌려주는 함수 `T (&Name(…) …)[N]`는 괄호 안).
    private sealed record Declaration(List<CppToken> Tokens, bool FunctionLike, bool DeclaratorParen, int ParameterOpen, int ParameterClose, bool HasBody,
        int NameIndex = -1)
    {
        public int FunctionNameIndex => NameIndex >= 0 ? NameIndex : ParameterOpen - 1;
    }

    // 데이터 멤버 선언자다. Specifiers는 첫 선언자 이름 앞 토큰(형식), Names는 선언자 이름들(쉼표로 여럿), Extents·BitfieldWidth는 첫 선언자 것이다.
    private sealed record Declarator(List<CppToken> Specifiers, CppToken Name, List<CppToken> Names, List<string> Extents, string? BitfieldWidth);

    /// <summary>
    /// 지금 자리부터 선언 하나를 끝까지 읽는다(<c>;</c> 또는 함수 본문 끝). 규칙:
    /// <list type="bullet">
    /// <item>괄호·대괄호·중괄호 깊이 0의 <c>;</c>에서 끝난다.</item>
    /// <item>깊이 0의 첫 <c>(</c>가 <c>=</c>보다 먼저 오고 그 앞이 식별자·<c>&gt;</c>·<c>~</c>·연산자 이름이면 함수 모양이다. 함수 모양이면 매개변수 괄호 뒤
    /// <c>:</c>(생성자 초기화 목록)를 따라가고, 본문 <c>{</c>를 만나면 본문을 건너뛰고 끝난다(뒤 <c>;</c>도 먹는다). 초기화 목록 안의 <c>a{b}</c>는 본문이 아니다.</item>
    /// <item>함수 모양이 아닌 선언의 <c>{</c>는 중괄호 초기화·람다 본문이다 — 짝을 건너뛰고 계속한다.</item>
    /// </list>
    /// </summary>
    private Declaration ReadDeclaration()
    {
        var collected = new List<CppToken>();
        int start = index;
        int open = -1;
        int close = -1;
        bool sawEquals = false;
        bool declaratorParen = false;
        bool initializerList = false;
        int nameIndex = -1;
        int depth = 0;
        // 초기화식·매개변수 전 꺾쇠 깊이다(Delegate<void()>의 괄호는 함수 괄호가 아니다). operator<·operator>의 철자는 세지 않는다.
        int angle = 0;
        while (!AtEnd)
        {
            CppToken token = Current;
            if (depth == 0 && open < 0 && !sawEquals)
            {
                bool afterOperator = collected.Count != 0 && collected[^1].IsIdentifier("operator");
                if (token.IsPunctuator("<") && !afterOperator)
                {
                    ++angle;
                }
                else if (token.IsPunctuator(">") && angle > 0 && !afterOperator)
                {
                    --angle;
                }
            }

            if (depth == 0 && angle == 0)
            {
                if (token.IsPunctuator(";"))
                {
                    ++index;
                    return new(collected, open >= 0 && !sawEquals, declaratorParen, open, close, false, nameIndex);
                }

                if (token.IsPunctuator("}"))
                {
                    // 바깥 본문의 끝 — 선언이 ';' 없이 끝났다(매크로가 펼친 선언 등). 호출자가 '}'를 처리한다.
                    if (index == start)
                    {
                        throw Error(token.Line, "unexpected '}'");
                    }

                    return new(collected, open >= 0 && !sawEquals, declaratorParen, open, close, false);
                }

                // operator= 의 '='는 초기화식이 아니다.
                if (token.IsPunctuator("=") && open < 0 && !(collected.Count != 0 && collected[^1].IsIdentifier("operator")))
                {
                    sawEquals = true;
                }

                if (token.IsPunctuator("(") && open < 0 && !sawEquals && IsCallableName(collected))
                {
                    open = collected.Count;
                    declaratorParen = At(1).IsPunctuator("*") || At(1).IsPunctuator("&") || At(1).IsPunctuator("^");
                    // `T (&Name(…) …)[N]`·`T (*Name(…))(…)`: 선언자 괄호 안 이름 뒤에 '('가 오면 함수를 돌려주는 함수 선언이다.
                    if (declaratorParen && At(2).Kind == CppTokenKind.Identifier && At(3).IsPunctuator("("))
                    {
                        declaratorParen = false;
                        nameIndex = collected.Count + 2;
                    }
                }

                if (token.IsPunctuator(":") && open >= 0 && close >= 0 && !sawEquals && !initializerList)
                {
                    // 생성자 초기화 목록: 이름(…) 또는 이름{…}의 쉼표 목록 뒤 본문 '{'.
                    initializerList = true;
                    ++index;
                    SkipInitializerList();
                    if (!AtEnd && Current.IsPunctuator("{"))
                    {
                        SkipBalanced();
                        if (!AtEnd && Current.IsPunctuator(";"))
                        {
                            ++index;
                        }

                        return new(collected, true, false, open, close, true, nameIndex);
                    }

                    continue;
                }

                if (token.IsPunctuator("{"))
                {
                    bool body = open >= 0 && close >= 0 && !sawEquals && !declaratorParen;
                    SkipBalanced();
                    if (body)
                    {
                        if (!AtEnd && Current.IsPunctuator(";"))
                        {
                            ++index;
                        }

                        return new(collected, true, false, open, close, true, nameIndex);
                    }

                    // 중괄호 초기화·람다 본문·클래스 정의 뒤: ';'면 끝, 그 밖은 계속(쉼표 선언자·뒤 토큰).
                    if (!AtEnd && Current.IsPunctuator(";"))
                    {
                        ++index;
                        return new(collected, open >= 0 && !sawEquals, declaratorParen, open, close, false);
                    }

                    continue;
                }
            }

            if (token.IsPunctuator("(") || token.IsPunctuator("["))
            {
                ++depth;
            }
            else if (token.IsPunctuator(")") || token.IsPunctuator("]"))
            {
                --depth;
                if (depth < 0)
                {
                    throw Error(token.Line, $"unbalanced '{token.Text}'");
                }

                if (depth == 0 && token.IsPunctuator(")") && open >= 0 && close < 0 && !declaratorParen)
                {
                    close = collected.Count;
                }
            }
            else if (token.IsPunctuator("{"))
            {
                // 괄호 안의 중괄호(기본 인자 T{} 등)는 짝으로 건너뛴다.
                int line = token.Line;
                SkipBalanced();
                collected.Add(new(CppTokenKind.Punctuator, "{}", line, token.LeadingSpace, token.StartOfLine));
                continue;
            }

            collected.Add(token);
            ++index;
        }

        throw Error(collected.Count != 0 ? collected[0].Line : 0, "declaration does not end with ';'");
    }

    // 초기화 목록 항목(이름[::이름][<…>] 다음 (…) 또는 {…})을 쉼표로 건너뛴다. 본문 '{' 앞에서 멈춘다.
    private void SkipInitializerList()
    {
        while (!AtEnd)
        {
            while (!AtEnd && !Current.IsPunctuator("(") && !Current.IsPunctuator("{"))
            {
                ++index;
            }

            if (AtEnd)
            {
                return;
            }

            SkipBalanced();
            if (!AtEnd && Current.IsPunctuator("..."))
            {
                ++index;
            }

            if (!AtEnd && Current.IsPunctuator(","))
            {
                ++index;
                continue;
            }

            return;
        }
    }

    // '(' 앞 토큰이 함수 이름 자리인가: 식별자(키워드 decltype·alignas·noexcept·sizeof·alignof·static_assert·__attribute__ 제외), '>'(템플릿 함수·변환),
    // 연산자 이름(operator 다음 구두점)이다.
    private static bool IsCallableName(List<CppToken> collected)
    {
        if (collected.Count == 0)
        {
            return false;
        }

        CppToken previous = collected[^1];
        if (previous.Kind == CppTokenKind.Identifier)
        {
            return previous.Text is not ("decltype" or "alignas" or "noexcept" or "sizeof" or "alignof" or "static_assert" or "__attribute__" or "__declspec");
        }

        return previous.IsPunctuator(">") || (collected.Count >= 2 && collected[^2].IsIdentifier("operator"));
    }

    // 데이터 멤버 선언 토큰을 형식·선언자로 나눈다. 초기화식('=' 또는 깊이 0 '{}')은 버리고, 쉼표 선언자(allowMany)는 이름만 모은다.
    private Declarator SplitDeclarator(int line, List<CppToken> declaration, bool allowMany = false)
    {
        // 마커 뒤 [[속성]](예: ROCKS_NATIVE() [[maybe_unused]] T name)은 형식 철자가 아니다 — clang 앞단처럼 버린다.
        declaration = WithoutAttributes(declaration);

        // 깊이 0·꺾쇠 0의 쉼표로 선언자를 나눈다. 첫 덩어리에 형식이 있다.
        var pieces = new List<List<CppToken>> { new() };
        int depth = 0;
        int angle = 0;
        bool inInitializer = false;
        foreach (CppToken token in declaration)
        {
            if (depth == 0 && !inInitializer)
            {
                angle += token.IsPunctuator("<") ? 1 : token.IsPunctuator(">") && angle > 0 ? -1 : 0;
            }

            depth += token.IsPunctuator("(") || token.IsPunctuator("[") ? 1 : token.IsPunctuator(")") || token.IsPunctuator("]") ? -1 : 0;
            if (depth == 0 && angle == 0 && token.IsPunctuator(","))
            {
                pieces.Add([]);
                inInitializer = false;
                continue;
            }

            if (depth == 0 && angle == 0 && (token.IsPunctuator("=") || token.IsPunctuator("{}")))
            {
                inInitializer = true;
            }

            if (!inInitializer)
            {
                pieces[^1].Add(token);
            }
        }

        if (pieces.Count > 1 && !allowMany)
        {
            throw Error(line, "one reflection marker annotates exactly one data member");
        }

        (List<CppToken> specifiers, CppToken name, List<string> extents, string? width) = SplitOne(line, pieces[0], requireSpecifiers: true);
        var names = new List<CppToken> { name };
        foreach (List<CppToken> piece in pieces.Skip(1))
        {
            names.Add(SplitOne(line, piece, requireSpecifiers: false).Name);
        }

        return new(specifiers, name, names, extents, width);
    }

    // 선언자 하나: [형식] 이름 [배열…] [: 폭]. 함수 포인터 선언자 (*이름)(…)의 이름은 괄호 안이다.
    private (List<CppToken> Specifiers, CppToken Name, List<string> Extents, string? Width) SplitOne(int line, List<CppToken> piece, bool requireSpecifiers)
    {
        string? width = null;
        int end = piece.Count;
        int depth = 0;
        int angle = 0;
        for (int at = 0; at < piece.Count; ++at)
        {
            CppToken token = piece[at];
            angle += depth == 0 && token.IsPunctuator("<") ? 1 : depth == 0 && token.IsPunctuator(">") && angle > 0 ? -1 : 0;
            depth += token.IsPunctuator("(") || token.IsPunctuator("[") ? 1 : token.IsPunctuator(")") || token.IsPunctuator("]") ? -1 : 0;
            if (depth == 0 && angle == 0 && token.IsPunctuator(":"))
            {
                width = string.Join(" ", piece.Skip(at + 1).Select(part => part.Text));
                end = at;
                break;
            }
        }

        var extents = new List<string>();
        while (end > 0 && piece[end - 1].IsPunctuator("]"))
        {
            int bracket = end - 1;
            int nested = 0;
            for (; bracket >= 0; --bracket)
            {
                nested += piece[bracket].IsPunctuator("]") ? 1 : piece[bracket].IsPunctuator("[") ? -1 : 0;
                if (nested == 0)
                {
                    break;
                }
            }

            if (bracket < 0)
            {
                throw Error(line, "unbalanced '[' in a data member declarator");
            }

            extents.Insert(0, string.Join(" ", piece.Skip(bracket + 1).Take(end - bracket - 2).Select(part => part.Text)));
            end = bracket;
        }

        // 함수 포인터 선언자: … ( * 이름 ) ( … )
        int paren = piece.FindIndex(0, end, token => token.IsPunctuator("("));
        if (paren >= 0 && paren + 2 < end && piece[paren + 1].Text is "*" or "&" or "^" && piece[paren + 2].Kind == CppTokenKind.Identifier)
        {
            return ([.. piece.Take(paren)], piece[paren + 2], extents, width);
        }

        if (end == 0 || piece[end - 1].Kind != CppTokenKind.Identifier)
        {
            throw Error(piece.Count != 0 ? piece[0].Line : line, "data member declaration has no name");
        }

        List<CppToken> specifiers = [.. piece.Take(end - 1)];
        if (requireSpecifiers && specifiers.Count == 0)
        {
            throw Error(piece[end - 1].Line, "data member declaration has no type");
        }

        return (specifiers, piece[end - 1], extents, width);
    }

    // [[…]] 속성 묶음(짝 맞는 대괄호 전체)을 뺀 토큰 목록이다. 속성이 없으면 받은 목록을 그대로 돌려준다.
    private static List<CppToken> WithoutAttributes(List<CppToken> tokens)
    {
        if (!tokens.Where((token, at) => token.IsPunctuator("[") && at + 1 < tokens.Count && tokens[at + 1].IsPunctuator("[")).Any())
        {
            return tokens;
        }

        var kept = new List<CppToken>(tokens.Count);
        int at = 0;
        while (at < tokens.Count)
        {
            if (!(tokens[at].IsPunctuator("[") && at + 1 < tokens.Count && tokens[at + 1].IsPunctuator("[")))
            {
                kept.Add(tokens[at]);
                ++at;
                continue;
            }

            int depth = 0;
            do
            {
                depth += tokens[at].IsPunctuator("[") ? 1 : tokens[at].IsPunctuator("]") ? -1 : 0;
                ++at;
            }
            while (at < tokens.Count && depth > 0);
        }

        return kept;
    }
}

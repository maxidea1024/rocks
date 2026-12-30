using System.Globalization;

namespace Rocks.MetaCompiler;

// 편집 조건 후위 연산이다(런타임 Meta/EditorMetadata.h EditConditionOpCode와 같은 이름·순서 — Docs/Design/EditorMetadata 3.3절).
internal enum EditConditionOpCode
{
    LoadField,
    CallFunction,
    PushBool,
    PushInt,
    PushUInt,
    PushFloat,
    PushEnum,
    PushNull,
    Equal,
    NotEqual,
    Less,
    LessEqual,
    Greater,
    GreaterEqual,
    BitTest,
    Not,
    And,
    Or,
}

// 후위 연산 하나다. FieldId·FunctionId는 32자리 16진 ID, Number는 PushInt·PushUInt·PushFloat의 정규 숫자 토큰이거나 PushEnum의 10진 값이다.
// Float32면 PushFloat 값을 float로 반올림한다(Float32 필드와 비교 — 3.6절).
internal sealed record EditConditionOp(EditConditionOpCode Code)
{
    public string? FieldId { get; init; }

    public string? FunctionId { get; init; }

    // CallFunction 조회 시작 타입 ID다(멤버 함수는 식을 가진 필드를 선언한 타입, static은 Type::의 Type).
    public string? FunctionTypeId { get; init; }

    public bool StaticCall { get; init; }

    public bool Boolean { get; init; }

    public string Number { get; init; } = "";

    public bool Float32 { get; init; }
}

// 컴파일한 편집 조건이다. Fields는 식이 읽는 필드(중복 없음, 처음 나온 순서), HasCalls는 함수 호출이 있는지다(인라인 토글 판정 — 3.5절).
internal sealed record CompiledEditCondition(IReadOnlyList<EditConditionOp> Ops, IReadOnlyList<FieldModel> Fields, bool HasCalls)
{
    // 식이 bool 필드 하나만 읽고 함수를 부르지 않으면 그 필드다(UE GetSingleBoolProperty — 3.5절).
    public FieldModel? SingleBool => !HasCalls && Fields.Count == 1 && Fields[0].Kind == "Bool" ? Fields[0] : null;
}

// 편집 조건 식(EnableIf·ShowIf — Docs/Design/EditorMetadata 3.2·3.6절)을 파싱·형식 검사해 후위 표로 만든다. 오류는 RMC3410(구문)·
// RMC3411(이름)·RMC3412(형식)이다. 같은 입력이면 같은 표다(검증과 생성이 따로 부르고, 파생 모듈이 descriptor 원문으로 다시 부른다).
internal static class EditConditionCompiler
{
    private static readonly string[] Comparisons = ["==", "!=", "<", "<=", ">", ">="];

    // owner는 필드를 선언한 타입(기반 포함 필드 표 — owner.Fields), field는 식을 가진 필드, key는 "EnableIf"·"ShowIf"(진단용)다.
    public static CompiledEditCondition Compile(ClassModel owner, FieldModel field, string key, string text, Func<string, ClassModel> find,
        Func<string, ClassModel?> tryFind)
    {
        string where = $"{field.Owner}::{field.Name} {key}";
        List<Token> tokens = Tokenize(text, where);
        Parser parser = new(tokens, where);
        Node root = parser.ParseExpression();
        parser.ExpectEnd();
        Emitter emitter = new(owner, field, where, find, tryFind);
        Shape shape = emitter.Emit(root);
        if (shape is not (Shape.Bool or Shape.BitResult))
        {
            throw new MetadataException($"{where}: the expression must be a condition (bool), not a lone value", "RMC3412",
                "Compare the value, for example count > 0 or mode == Mode::Fast (Docs/Design/EditorMetadata section 3.2).");
        }

        if (emitter.Ops.Count > EditorSpecifiers.MaxEditConditionOps)
        {
            throw new MetadataException($"{where}: the expression compiles to {emitter.Ops.Count} operations (at most {EditorSpecifiers.MaxEditConditionOps})", "RMC3412");
        }

        return new(emitter.Ops, emitter.Fields, emitter.HasCalls);
    }

    private enum TokenKind
    {
        Identifier,
        Number,
        Symbol,
        End,
    }

    private sealed record Token(TokenKind Kind, string Text, int Column);

    private static List<Token> Tokenize(string text, string where)
    {
        List<Token> tokens = [];
        int position = 0;
        while (position < text.Length)
        {
            char c = text[position];
            int column = position + 1;
            if (c == ' ')
            {
                ++position;
                continue;
            }

            // '::' 뒤는 숫자로 시작하는 이름(열거자 도구 이름 8BitData)도 이름이다(3.6절).
            bool afterScope = tokens.Count != 0 && tokens[^1] is { Kind: TokenKind.Symbol, Text: "::" };
            if (char.IsAsciiLetter(c) || c == '_' || (afterScope && char.IsAsciiDigit(c)))
            {
                int start = position;
                while (position < text.Length && (char.IsAsciiLetterOrDigit(text[position]) || text[position] == '_'))
                {
                    ++position;
                }

                tokens.Add(new(TokenKind.Identifier, text[start..position], column));
                continue;
            }

            if (char.IsAsciiDigit(c) || (c == '-' && position + 1 < text.Length && char.IsAsciiDigit(text[position + 1])))
            {
                int start = position++;
                while (position < text.Length && (char.IsAsciiLetterOrDigit(text[position]) || text[position] == '.' ||
                    (text[position] is '+' or '-' && text[position - 1] is 'e' or 'E')))
                {
                    ++position;
                }

                string number = text[start..position];
                if (!EditorSpecifiers.IsNumberToken(number))
                {
                    throw Syntax(where, column, $"'{number}' is not a decimal number");
                }

                tokens.Add(new(TokenKind.Number, number, column));
                continue;
            }

            string two = position + 1 < text.Length ? text.Substring(position, 2) : "";
            if (two is "&&" or "||" or "==" or "!=" or "<=" or ">=" or "::")
            {
                tokens.Add(new(TokenKind.Symbol, two, column));
                position += 2;
                continue;
            }

            if (c is '(' or ')' or '!' or '&' or '<' or '>')
            {
                tokens.Add(new(TokenKind.Symbol, c.ToString(), column));
                ++position;
                continue;
            }

            throw Syntax(where, column, $"unexpected character '{c}'");
        }

        tokens.Add(new(TokenKind.End, "", text.Length + 1));
        return tokens;
    }

    private static MetadataException Syntax(string where, int column, string message) =>
        new($"{where}: column {column}: {message}", "RMC3410",
            "Use the edit condition grammar: fields, Function(), Type::Function(), numbers, true, false, null, Enum::Value, ! && || & == != < <= > >= and parentheses (Docs/Design/EditorMetadata section 3.2).");

    private abstract record Node(int Column);

    private sealed record NameNode(string Name, int Column) : Node(Column);

    private sealed record CallNode(string? Type, string Name, int Column) : Node(Column);

    private sealed record EnumNode(string Type, string Enumerator, int Column) : Node(Column);

    private sealed record NumberNode(string Token, int Column) : Node(Column);

    private sealed record BoolNode(bool Value, int Column) : Node(Column);

    private sealed record NullNode(int Column) : Node(Column);

    private sealed record NotNode(Node Operand, int Column) : Node(Column);

    private sealed record BinaryNode(string Operator, Node Left, Node Right, int Column) : Node(Column);

    // 3.2절 문법의 재귀 하강 파서다. 비교는 사슬로 잇지 않고, '&'는 단항 둘 사이에만 온다(그 결과와 비교를 섞으면 RMC3412).
    private sealed class Parser(List<Token> tokens, string where)
    {
        private int index;

        private Token Current => tokens[index];

        public void ExpectEnd()
        {
            if (Current.Kind != TokenKind.End)
            {
                throw Syntax(where, Current.Column, $"unexpected '{Current.Text}'");
            }
        }

        public Node ParseExpression()
        {
            Node left = ParseAnd();
            while (IsSymbol("||"))
            {
                int column = Current.Column;
                ++index;
                left = new BinaryNode("||", left, ParseAnd(), column);
            }

            return left;
        }

        private Node ParseAnd()
        {
            Node left = ParseBitTest();
            while (IsSymbol("&&"))
            {
                int column = Current.Column;
                ++index;
                left = new BinaryNode("&&", left, ParseBitTest(), column);
            }

            return left;
        }

        private Node ParseBitTest()
        {
            Node left = ParseComparison();
            if (!IsSymbol("&"))
            {
                return left;
            }

            int column = Current.Column;
            if (left is BinaryNode)
            {
                throw new MetadataException($"{where}: column {column}: '&' cannot take a comparison; write (field & Enum::Value) alone", "RMC3412");
            }

            ++index;
            Node right = ParseUnary();
            if (Comparisons.Contains(Current.Text) && Current.Kind == TokenKind.Symbol)
            {
                throw new MetadataException($"{where}: column {Current.Column}: the result of '&' cannot be compared; use it as a condition or negate it with !", "RMC3412");
            }

            return new BinaryNode("&", left, right, column);
        }

        private Node ParseComparison()
        {
            Node left = ParseUnary();
            if (Current.Kind != TokenKind.Symbol || !Comparisons.Contains(Current.Text))
            {
                return left;
            }

            string op = Current.Text;
            int column = Current.Column;
            ++index;
            Node right = ParseUnary();
            if (Current.Kind == TokenKind.Symbol && Comparisons.Contains(Current.Text))
            {
                throw Syntax(where, Current.Column, "comparisons cannot be chained; join them with && or ||");
            }

            return new BinaryNode(op, left, right, column);
        }

        private Node ParseUnary()
        {
            if (IsSymbol("!"))
            {
                int column = Current.Column;
                ++index;
                return new NotNode(ParseUnary(), column);
            }

            return ParsePrimary();
        }

        private Node ParsePrimary()
        {
            Token token = Current;
            switch (token.Kind)
            {
                case TokenKind.Number:
                    ++index;
                    return new NumberNode(token.Text, token.Column);
                case TokenKind.Symbol when token.Text == "(":
                    {
                        ++index;
                        Node inner = ParseExpression();
                        Expect(")");
                        return inner;
                    }
                case TokenKind.Identifier:
                    {
                        List<string> parts = [token.Text];
                        ++index;
                        while (IsSymbol("::"))
                        {
                            ++index;
                            if (Current.Kind != TokenKind.Identifier)
                            {
                                throw Syntax(where, Current.Column, "expected a name after '::'");
                            }

                            parts.Add(Current.Text);
                            ++index;
                        }

                        if (IsSymbol("("))
                        {
                            ++index;
                            Expect(")");
                            return new CallNode(parts.Count == 1 ? null : string.Join("::", parts.Take(parts.Count - 1)), parts[^1], token.Column);
                        }

                        if (parts.Count != 1)
                        {
                            return new EnumNode(string.Join("::", parts.Take(parts.Count - 1)), parts[^1], token.Column);
                        }

                        return token.Text switch
                        {
                            "true" => new BoolNode(true, token.Column),
                            "false" => new BoolNode(false, token.Column),
                            "null" => new NullNode(token.Column),
                            _ => new NameNode(token.Text, token.Column),
                        };
                    }
                default:
                    throw Syntax(where, token.Column, token.Kind == TokenKind.End ? "the expression ends early" : $"unexpected '{token.Text}'");
            }
        }

        private bool IsSymbol(string text) => Current.Kind == TokenKind.Symbol && Current.Text == text;

        private void Expect(string text)
        {
            if (!IsSymbol(text))
            {
                throw Syntax(where, Current.Column, $"expected '{text}'");
            }

            ++index;
        }
    }

    // 식 조각의 형식이다. BitResult는 '&' 결과(조건으로만 쓴다 — 비교 불가).
    private enum Shape
    {
        Bool,
        BitResult,
        Value,
    }

    // 비교 피연산자 원자의 분류다.
    private enum AtomKind
    {
        BoolValue,
        Signed,
        Unsigned,
        Real,
        Enum,
        FlagsEnum,
        Reference,
        BoolLiteral,
        NumberLiteral,
        EnumLiteral,
        NullLiteral,
    }

    private sealed record Atom(AtomKind Kind, Node Node, FieldModel? Field = null, ClassModel? Enum = null)
    {
        public bool IsLiteral => Kind is AtomKind.BoolLiteral or AtomKind.NumberLiteral or AtomKind.EnumLiteral or AtomKind.NullLiteral;
    }

    private sealed class Emitter(ClassModel owner, FieldModel field, string where, Func<string, ClassModel> find, Func<string, ClassModel?> tryFind)
    {
        public List<EditConditionOp> Ops { get; } = [];

        public List<FieldModel> Fields { get; } = [];

        public bool HasCalls { get; private set; }

        public Shape Emit(Node node)
        {
            switch (node)
            {
                case BinaryNode { Operator: "&&" or "||" } logical:
                    {
                        RequireCondition(Emit(logical.Left), logical.Left);
                        RequireCondition(Emit(logical.Right), logical.Right);
                        Ops.Add(new(logical.Operator == "&&" ? EditConditionOpCode.And : EditConditionOpCode.Or));
                        return Shape.Bool;
                    }
                case NotNode not:
                    RequireCondition(Emit(not.Operand), not.Operand);
                    Ops.Add(new(EditConditionOpCode.Not));
                    return Shape.Bool;
                case BinaryNode { Operator: "&" } bit:
                    EmitBitTest(bit);
                    return Shape.BitResult;
                case BinaryNode comparison:
                    EmitComparison(comparison);
                    return Shape.Bool;
                default:
                    {
                        Atom atom = Classify(node);
                        if (atom.IsLiteral)
                        {
                            throw Type(node, "a literal alone is not a condition");
                        }

                        EmitAtom(atom, null);
                        return atom.Kind == AtomKind.BoolValue ? Shape.Bool : Shape.Value;
                    }
            }
        }

        private void RequireCondition(Shape shape, Node node)
        {
            if (shape == Shape.Value)
            {
                throw Type(node, "a non-bool value cannot be used as a condition; compare it");
            }
        }

        private MetadataException Type(Node node, string message) =>
            new($"{where}: column {node.Column}: {message}", "RMC3412", "Docs/Design/EditorMetadata sections 3.2 and 3.6.");

        private MetadataException Unknown(Node node, string message) =>
            new($"{where}: column {node.Column}: {message}", "RMC3411", "Docs/Design/EditorMetadata section 3.2.");

        private void EmitBitTest(BinaryNode bit)
        {
            Atom left = Classify(bit.Left);
            if (left.Kind != AtomKind.FlagsEnum)
            {
                throw Type(bit, "'&' needs a Flags enum field on the left");
            }

            if (bit.Right is not EnumNode literal)
            {
                throw Type(bit, "'&' needs an enumerator (Enum::Value) on the right");
            }

            EnumeratorModel value = ResolveEnumerator(literal, left.Enum!);
            if (value.Value == 0)
            {
                throw Type(literal, $"testing against {literal.Type}::{literal.Enumerator} (value 0) is always false");
            }

            EmitAtom(left, null);
            Ops.Add(new(EditConditionOpCode.PushEnum) { Number = value.Value.ToString(CultureInfo.InvariantCulture) });
            Ops.Add(new(EditConditionOpCode.BitTest));
        }

        private void EmitComparison(BinaryNode comparison)
        {
            Atom left = Classify(comparison.Left);
            Atom right = Classify(comparison.Right);
            if (left.IsLiteral && right.IsLiteral)
            {
                throw Type(comparison, "comparing two literals is a constant");
            }

            Atom value = left.IsLiteral ? right : left;
            Atom other = left.IsLiteral ? left : right;
            bool equality = comparison.Operator is "==" or "!=";
            bool allowed = value.Kind switch
            {
                AtomKind.BoolValue => equality && other.Kind is AtomKind.BoolValue or AtomKind.BoolLiteral,
                AtomKind.Signed or AtomKind.Unsigned or AtomKind.Real => other.Kind == value.Kind || other.Kind == AtomKind.NumberLiteral,
                AtomKind.Enum => equality && (other.Kind == AtomKind.EnumLiteral || (other.Kind == AtomKind.Enum && other.Enum!.Name == value.Enum!.Name)),
                AtomKind.Reference => equality && other.Kind == AtomKind.NullLiteral,
                _ => false,
            };
            if (!allowed)
            {
                string hint = value.Kind switch
                {
                    AtomKind.FlagsEnum => "a Flags enum field is tested with field & Enum::Value",
                    AtomKind.Reference => "a reference field compares only with == null or != null",
                    AtomKind.BoolValue => "a bool compares only with == or != against true, false or another bool",
                    AtomKind.Enum => "an enum compares only with == or != against a value of the same enum",
                    _ => "the operands do not match",
                };
                throw Type(comparison, $"{comparison.Operator} cannot compare these operands: {hint}");
            }

            EmitAtom(left, right);
            EmitAtom(right, left);
            Ops.Add(new(comparison.Operator switch
            {
                "==" => EditConditionOpCode.Equal,
                "!=" => EditConditionOpCode.NotEqual,
                "<" => EditConditionOpCode.Less,
                "<=" => EditConditionOpCode.LessEqual,
                ">" => EditConditionOpCode.Greater,
                _ => EditConditionOpCode.GreaterEqual,
            }));
        }

        // atom을 쌓는다. 리터럴의 형식은 상대(partner) 필드가 정한다.
        private void EmitAtom(Atom atom, Atom? partner)
        {
            switch (atom.Kind)
            {
                case AtomKind.BoolValue or AtomKind.Signed or AtomKind.Unsigned or AtomKind.Real or AtomKind.Enum or AtomKind.FlagsEnum or AtomKind.Reference:
                    if (atom.Field is FieldModel read)
                    {
                        Ops.Add(new(EditConditionOpCode.LoadField) { FieldId = read.Id });
                        if (!Fields.Contains(read))
                        {
                            Fields.Add(read);
                        }
                    }
                    else
                    {
                        EmitCall((CallNode)atom.Node);
                    }

                    return;
                case AtomKind.BoolLiteral:
                    Ops.Add(new(EditConditionOpCode.PushBool) { Boolean = ((BoolNode)atom.Node).Value });
                    return;
                case AtomKind.NullLiteral:
                    Ops.Add(new(EditConditionOpCode.PushNull));
                    return;
                case AtomKind.EnumLiteral:
                    {
                        EnumeratorModel value = ResolveEnumerator((EnumNode)atom.Node, partner!.Enum!);
                        Ops.Add(new(EditConditionOpCode.PushEnum) { Number = value.Value.ToString(CultureInfo.InvariantCulture) });
                        return;
                    }
                case AtomKind.NumberLiteral:
                    EmitNumber((NumberNode)atom.Node, partner!.Field!);
                    return;
            }
        }

        private void EmitNumber(NumberNode literal, FieldModel target)
        {
            string kind = target.Kind;
            if (SignedKinds.Contains(kind) || UnsignedKinds.Contains(kind))
            {
                if (!EditorSpecifiers.IsIntegerToken(literal.Token) ||
                    !decimal.TryParse(literal.Token, NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture, out decimal value) ||
                    !SchemaValidator.FitsEditInteger(value, kind))
                {
                    throw Type(literal, $"{literal.Token} is not an integer value of the {kind} field {target.Name}");
                }

                Ops.Add(new(SignedKinds.Contains(kind) ? EditConditionOpCode.PushInt : EditConditionOpCode.PushUInt) { Number = literal.Token });
                return;
            }

            double real = EditorSpecifiers.ParseReal(literal.Token);
            if (double.IsInfinity(real) || (kind == "Float32" && float.IsInfinity((float)real)))
            {
                throw Type(literal, $"{literal.Token} is out of the {kind} range");
            }

            Ops.Add(new(EditConditionOpCode.PushFloat) { Number = literal.Token, Float32 = kind == "Float32" });
        }

        private static readonly string[] SignedKinds = ["Int8", "Int16", "Int32", "Int64"];
        private static readonly string[] UnsignedKinds = ["UInt8", "UInt16", "UInt32", "UInt64"];

        private void EmitCall(CallNode call)
        {
            FunctionModel function = ResolveCall(call);
            HasCalls = true;
            string typeId = call.Type is null ? owner.Id : tryFind(call.Type)!.Id;
            Ops.Add(new(EditConditionOpCode.CallFunction) { FunctionId = function.Id, FunctionTypeId = typeId, StaticCall = function.IsStatic });
        }

        private FunctionModel ResolveCall(CallNode call)
        {
            string written = call.Type is null ? call.Name : $"{call.Type}::{call.Name}";
            if (call.Type is null && owner.IsStruct)
            {
                throw Unknown(call, $"{written}(): a struct member's condition calls only static functions (Type::Function())");
            }

            if (call.Type is not null && tryFind(call.Type) is not { IsEnum: false })
            {
                throw Unknown(call, $"{call.Type} is not a reflected class or struct visible to this module");
            }

            FunctionModel? function = SchemaValidator.ResolveEditorOptions(owner, written, tryFind);
            if (function is null)
            {
                throw Unknown(call, $"{written}() names no reflected function");
            }

            if ((call.Type is not null && !function.IsStatic) || !function.Spec.Pure || function.Parameters.Count != 0 || function.Spec.EditorOnly ||
                function.ReturnsResult || function.Result is not { Kind: "Bool" })
            {
                throw Unknown(call, $"{written}() must be a ROCKS_FUNCTION(Pure) without parameters returning bool (not EditorOnly{(call.Type is not null ? ", static" : "")})");
            }

            return function;
        }

        private Atom Classify(Node node)
        {
            switch (node)
            {
                case BoolNode:
                    return new(AtomKind.BoolLiteral, node);
                case NullNode:
                    return new(AtomKind.NullLiteral, node);
                case NumberNode:
                    return new(AtomKind.NumberLiteral, node);
                case EnumNode:
                    return new(AtomKind.EnumLiteral, node);
                case CallNode call:
                    ResolveCall(call);
                    return new(AtomKind.BoolValue, node);
                case NameNode name:
                    return ClassifyField(name);
                default:
                    throw Type(node, "comparison operands must be fields, Function() calls or literals (parenthesize only single operands)");
            }
        }

        private Atom ClassifyField(NameNode name)
        {
            FieldModel? target = owner.Fields.FirstOrDefault(candidate =>
                string.Equals(candidate.Spec.ToolName.Length != 0 ? candidate.Spec.ToolName : candidate.Name, name.Name, StringComparison.Ordinal));
            if (target is null)
            {
                throw Unknown(name, $"{name.Name} names no field (tool name) of {owner.Name}");
            }

            if (target.Name == field.Name && target.Owner == field.Owner)
            {
                throw Unknown(name, $"{name.Name} refers to the field itself; a disabled or hidden field could not be turned back on");
            }

            string kind = target.Kind;
            if (target.IsEvent || target.HasElement)
            {
                throw Type(name, $"{name.Name} is {(target.IsEvent ? "an event" : "a container")} and cannot be used in an edit condition");
            }

            if (kind == "Bool")
            {
                return new(AtomKind.BoolValue, name, target);
            }

            if (kind == "Enum" && target.Reference is string enumName)
            {
                ClassModel type = find(enumName);
                return new(type.FlagsEnum ? AtomKind.FlagsEnum : AtomKind.Enum, name, target, type);
            }

            if (kind is "ObjectReference" or "WeakObjectReference" or "SoftObjectReference" or "ClassReference")
            {
                return new(AtomKind.Reference, name, target);
            }

            if (SignedKinds.Contains(kind))
            {
                return new(AtomKind.Signed, name, target);
            }

            if (UnsignedKinds.Contains(kind))
            {
                return new(AtomKind.Unsigned, name, target);
            }

            if (kind is "Float32" or "Float64")
            {
                return new(AtomKind.Real, name, target);
            }

            throw Type(name, $"{name.Name} ({kind}) cannot be used in an edit condition; use bool, number, enum or reference fields");
        }

        // enum 리터럴의 타입 이름은 도구 이름·C++ 정규 이름·한정하지 않은 C++ 이름 중 하나, 열거자는 도구 이름이다(3.6절).
        private EnumeratorModel ResolveEnumerator(EnumNode literal, ClassModel type)
        {
            string shortName = type.Name.Contains("::", StringComparison.Ordinal) ? type.Name[(type.Name.LastIndexOf("::", StringComparison.Ordinal) + 2)..] : type.Name;
            if (literal.Type != type.EffectiveToolName && literal.Type != type.Name && literal.Type != shortName)
            {
                throw Type(literal, $"{literal.Type}::{literal.Enumerator} is not a value of the compared enum {type.Name}");
            }

            return type.Enumerators.FirstOrDefault(value =>
                    string.Equals(value.ToolName.Length != 0 ? value.ToolName : value.Name, literal.Enumerator, StringComparison.Ordinal))
                ?? throw Unknown(literal, $"{literal.Enumerator} is not an enumerator (tool name) of {type.Name}");
        }
    }
}

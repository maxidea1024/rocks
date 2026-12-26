using Rocks.MetaCompiler;

namespace Rocks.ToolTests;

internal static partial class MetaTests
{
    // 리플렉션 헤더 선언 파서(Docs/Design/ReflectionHeaderParser.ko.md 7절 HP1). 저장소 전체 대조(identity inventory와 같음)는 HP5 shadow가 빌드로 하고,
    // 여기서는 규칙마다 양성·음성을 고정한다.
    private static void RegisterHeaderParser(MetaContext context)
    {
        TestSuite suite = context.Suite;
        static MetadataException Rejects(string text)
        {
            try
            {
                ReflectionHeaderParser.Parse("Header.h", text);
            }
            catch (MetadataException error)
            {
                return error;
            }

            throw new InvalidOperationException("parser accepted: " + text);
        }

        suite.Add("Meta.HeaderParserFindsDeclarations", () =>
        {
            const string text = """
                #pragma once
                #include <Meta/Annotations.h>
                namespace rocks::sample {
                inline namespace v1 {
                // ROCKS_CLASS() in a comment is not a marker
                ROCKS_CLASS(Abstract, Version = 2)
                class ROCKS_SAMPLE_API Door final : public Actor {
                    ROCKS_GENERATED_BODY()

                public:
                    explicit Door(Allocator& allocator) noexcept : Actor(allocator), name{allocator}, list(allocator) {
                        if (true) { }
                    }

                    ROCKS_FUNCTION(Pure)
                    bool IsOpen() const noexcept;
                    ROCKS_FUNCTION() static Result<void> Open(ObjectHandle opener, const String& reason = String{}) noexcept { return {}; }
                    ROCKS_SETTER(SetWidth, width)
                    using Actor::Actor;
                    void Helper() noexcept;
                    static constexpr int32 Limit = 4;

                    ROCKS_STRUCT()
                    struct Hinge {
                        ROCKS_GENERATED_BODY()
                        ROCKS_PROPERTY() float angle = 0;
                    };

                private:
                    ROCKS_PROPERTY(Category = "A b",ReadOnly) String name;
                    ROCKS_PROPERTY()
                    float width = 1.5f;
                    ROCKS_NATIVE() Delegate<void(int32)> changed;
                    [[no_unique_address]] ROCKS_NATIVE() Empty empty;
                    ROCKS_PROPERTY() uint8 flags : 1 = 0;
                    ROCKS_PROPERTY() int32 grid[2][MaterialCount];
                #if ROCKS_WITH_EDITOR_DATA
                    ROCKS_PROPERTY(EditorOnly) String sourcePath;
                #endif
                #if 0
                    ROCKS_PROPERTY() int32 removed;
                #endif
                    int32 forgotten = 0, other{1};
                    class Waker;
                    struct ROCKS_SAMPLE_API Opaque;
                    struct Opaque* held = nullptr;
                };

                ROCKS_ENUM(Flags)
                enum class Mode : uint8 {
                    None = 0,
                    Fast ROCKS_ENUMERATOR(Name = "fast") = 1 << 2,
                    Slow,
                };
                }
                }
                """;
            IReadOnlyList<ParsedType> types = ReflectionHeaderParser.Parse("Door.h", text);
            Verify.Equal("rocks::sample::v1::Door|rocks::sample::v1::Door::Hinge|rocks::sample::v1::Mode", string.Join("|", types.Select(type => type.QualifiedName)),
                "types in declaration order with namespaces, inline namespace and outer class");
            ParsedType door = types[0];
            Verify.That(door.Kind == ParsedTypeKind.Class && door.Arguments == "Abstract, Version = 2" && door.ApiMacro == "ROCKS_SAMPLE_API" && door.Final &&
                door.MarkerLine == 6 && door.Line == 7, "class marker, API macro, final and lines");
            Verify.That(door.Bases.Count == 1 && door.Bases[0].Access == "public" && string.Join(" ", door.Bases[0].TypeTokens.Select(token => token.Text)) == "Actor",
                "base list");
            Verify.Equal(1, door.GeneratedBodyLines.Count, "generated body");
            Verify.Equal("name|width|changed|empty|flags|grid|sourcePath", string.Join("|", door.Members.Select(member => member.Name)),
                "annotated members in order (the #if 0 member is gone, the attribute does not hide a member)");
            ParsedMember name = door.Members[0];
            Verify.That(name.Arguments == "Category = \"A b\",ReadOnly" && name.Access == "private", "stringified marker arguments keep the spacing rule");
            ParsedMember width = door.Members[1];
            Verify.That(width.Line == 31 && width.NameLine == 32, "marker line and name line differ when the marker stands alone");
            Verify.That(door.Members[2].Native && string.Join(" ", door.Members[2].TypeTokens.Select(token => token.Text)) == "Delegate < void ( int32 ) >",
                "a template argument's parentheses do not make a function");
            Verify.That(door.Members[4].BitfieldWidth == "1" && string.Join("|", door.Members[5].Extents) == "2|MaterialCount", "bitfield width and extents");
            Verify.That(door.Members[6].EditorDataBlock && !door.Members[0].EditorDataBlock, "editor data block flag");
            Verify.Equal("IsOpen|Open", string.Join("|", door.Functions.Select(function => function.Name)), "reflected functions");
            ParsedFunction open = door.Functions[1];
            Verify.That(open.Static && open.HasBody && open.Parameters.Count == 2 && door.Functions[0].NameLine == 16 && door.Functions[0].Line == 15,
                "function shape and lines");
            Verify.That(door.Accessors.Count == 1 && door.Accessors[0].Setter && door.Accessors[0].Field == "width", "accessor");
            Verify.Equal("forgotten|other|held", string.Join("|", door.UnannotatedDataMembers.Select(member => member.Name)),
                "unannotated non-static data members (constructors, using, static members, functions and nested declarations without a body are not data)");
            ParsedType mode = types[2];
            Verify.That(mode.Kind == ParsedTypeKind.Enum && mode.Keyword == "enum class" && string.Join(" ", mode.Underlying.Select(token => token.Text)) == "uint8",
                "enum keyword and underlying");
            Verify.Equal("None|Fast|Slow", string.Join("|", mode.Enumerators.Select(item => item.Name)), "enumerators");
            Verify.That(mode.Enumerators[1].Arguments == "Name = \"fast\"" && string.Join(" ", mode.Enumerators[1].Initializer.Select(token => token.Text)) == "1 << 2" &&
                mode.Enumerators[2].Initializer.Count == 0, "enumerator marker and initializer");
            return Task.CompletedTask;
        });
        suite.Add("Meta.HeaderParserDropsAttributesAfterMarker", () =>
        {
            const string text = """
                ROCKS_CLASS()
                class Mesh : public Object {
                    ROCKS_GENERATED_BODY()
                private:
                    ROCKS_NATIVE() [[maybe_unused]] Config baseline {};
                    ROCKS_NATIVE() [[maybe_unused]] bool hasBaseline = false;
                    ROCKS_PROPERTY() [[deprecated("x")]] int32 grid[2];
                };
                """;
            ParsedType mesh = ReflectionHeaderParser.Parse("Mesh.h", text)[0];
            Verify.Equal("baseline|hasBaseline|grid", string.Join("|", mesh.Members.Select(member => member.Name)), "members behind attributes");
            Verify.Equal("Config|bool|int32", string.Join("|", mesh.Members.Select(member => string.Join(" ", member.TypeTokens.Select(token => token.Text)))),
                "an attribute after the marker is not part of the type spelling (the clang front end drops it too)");
            Verify.Equal("2", string.Join("|", mesh.Members[2].Extents), "array extents still read after the attribute is dropped");
            return Task.CompletedTask;
        });
        suite.Add("Meta.HeaderParserRejectsUnsupportedShapes", () =>
        {
            Verify.Contains("must be followed by a class or struct definition", Rejects("ROCKS_CLASS() int x;").Message, "marker without definition");
            Verify.Contains("must be followed by a complete class or struct definition", Rejects("ROCKS_STRUCT() struct Forward;").Message, "marker on a declaration");
            Verify.Contains("cannot mark a template", Rejects("ROCKS_CLASS() template <class T> class Box {};").Message, "template");
            Verify.Contains("outside a reflected class", Rejects("struct Plain { ROCKS_PROPERTY() int x; };").Message, "member marker outside a reflected type");
            Verify.Contains("exactly one data member", Rejects("ROCKS_STRUCT() struct S { ROCKS_PROPERTY() int a, b; };").Message, "one field per marker");
            Verify.Contains("not a function", Rejects("ROCKS_STRUCT() struct S { ROCKS_PROPERTY() int Get() noexcept; };").Message, "PROPERTY on a function");
            Verify.Contains("member function declaration", Rejects("ROCKS_CLASS() class C : public Object { ROCKS_FUNCTION() int value; };").Message, "FUNCTION on data");
            Verify.Contains("static data member", Rejects("ROCKS_STRUCT() struct S { ROCKS_PROPERTY() static int x; };").Message, "static member");
            Verify.Contains("must be followed by '('", Rejects("ROCKS_STRUCT struct S {};").Message, "marker without arguments");
            Verify.Contains("#if without #endif", Rejects("#if ROCKS_WITH_EDITOR_DATA\nint x;").Message, "unbalanced conditional");
            Verify.Contains("#endif without #if", Rejects("#endif").Message, "stray #endif");
            Verify.Contains("unbalanced '}'", Rejects("namespace a { } }").Message, "stray brace");
            return Task.CompletedTask;
        });
        suite.Add("Meta.HeaderParserConditionalBlocks", () =>
        {
            const string text = """
                #if defined(SOME_PLATFORM)
                struct OnlyThere { int y; };
                #else
                struct Elsewhere { int z; };
                #endif
                #if !ROCKS_WITH_EDITOR
                ROCKS_STRUCT() struct Hidden { ROCKS_GENERATED_BODY() };
                #else
                ROCKS_STRUCT() struct Shown { ROCKS_GENERATED_BODY() };
                #endif
                #ifdef ROCKS_WITH_EDITOR_DATA
                ROCKS_STRUCT() struct AlsoShown { ROCKS_GENERATED_BODY() };
                #endif
                """;
            IReadOnlyList<ParsedType> types = ReflectionHeaderParser.Parse("Blocks.h", text);
            Verify.Equal("Shown|AlsoShown", string.Join("|", types.Select(type => type.QualifiedName)),
                "editor combination: negated editor conditions are false, unknown chains are skipped entirely");
            return Task.CompletedTask;
        });

        // 리플렉션 상수(6.2절): namespace 범위 선언의 한정 이름·형식 토큰·식 토큰·이름 줄. 클래스 범위·형식 누락은 RMC2000이다.
        suite.Add("Meta.HeaderParserReadsReflectedConstants", () =>
        {
            const string text = """
                namespace rocks::sample {
                ROCKS_CONSTANT inline constexpr uint32 Slots = 4;
                namespace detail {
                ROCKS_CONSTANT inline constexpr usize Doubled =
                    Slots * 2;
                }
                }
                """;
            IReadOnlyList<ParsedConstant> constants = ReflectionHeaderParser.ParseHeader("Constants.h", text).Constants;
            Verify.Equal("rocks::sample::Slots|rocks::sample::detail::Doubled", string.Join("|", constants.Select(constant => constant.QualifiedName)), "qualified names");
            Verify.Equal("rocks::sample::detail", constants[1].Scope, "namespace scope");
            Verify.Equal("usize", string.Join(" ", constants[1].TypeTokens.Select(token => token.Text)), "type tokens");
            Verify.Equal("Slots * 2", string.Join(" ", constants[1].Initializer.Select(token => token.Text)), "initializer tokens");
            Verify.Equal(4, constants[1].Line, "name line");
            Verify.That(Rejects("ROCKS_STRUCT() struct S { ROCKS_GENERATED_BODY()\nROCKS_CONSTANT inline constexpr int32 N = 1; };").Message.Contains("namespace scope",
                StringComparison.Ordinal), "class scope constant");
            Verify.That(Rejects("ROCKS_CONSTANT constexpr int32 N = 1;").Message.Contains("inline constexpr", StringComparison.Ordinal), "missing inline");
            Verify.That(Rejects("ROCKS_CONSTANT inline constexpr N = 1;").Message.Contains("ROCKS_CONSTANT must be", StringComparison.Ordinal), "missing type");
            return Task.CompletedTask;
        });

        // interface(2.6절): ROCKS_INTERFACE 종류, 멤버 함수의 virtual·= 0·소멸자(~로 시작하는 선언), 같은 헤더의 비리플렉션 레코드·클래스 템플릿 이름(2.3절).
        suite.Add("Meta.HeaderParserReadsInterfacesAndPlainRecords", () =>
        {
            const string text = """
                namespace rocks::sample {
                struct Marker {};
                template <class T> struct Tag {};
                template <> struct Tag<int> {};
                ROCKS_INTERFACE(NativeOnly)
                class IUse {
                    ROCKS_GENERATED_BODY()
                public:
                    virtual int32 Use() noexcept = 0;
                    void Helper() noexcept {}
                protected:
                    ~IUse() = default;
                };
                }
                """;
            ParsedHeader header = ReflectionHeaderParser.ParseAll("Interface.h", text);
            ParsedType type = header.Types.Single();
            Verify.Equal(ParsedTypeKind.Interface, type.Kind, "interface kind");
            ParsedMemberFunction use = type.OtherFunctions.Single(function => function.Name == "Use");
            Verify.That(use.Virtual && use.Pure && !use.Destructor && use.Access == "public", "pure virtual function");
            ParsedMemberFunction helper = type.OtherFunctions.Single(function => function.Name == "Helper");
            Verify.That(!helper.Virtual && !helper.Pure, "inline nonvirtual function");
            ParsedMemberFunction destructor = type.OtherFunctions.Single(function => function.Destructor);
            Verify.That(destructor.Access == "protected" && !destructor.Virtual, "protected nonvirtual destructor");
            Verify.Equal("rocks::sample::Marker", string.Join("|", header.PlainRecords), "plain records");
            Verify.Equal("rocks::sample::Tag", string.Join("|", header.PlainTemplates), "primary class templates only");
            return Task.CompletedTask;
        });
    }
}

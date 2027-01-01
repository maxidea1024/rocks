using System.Buffers.Binary;
using System.Text;
using System.Text.Json;
using Rocks.Tooling.Checks;

namespace Rocks.ToolTests;

// Monolithic object에서 export 누락을 찾는 검사다(Docs/Design/BuildTargets 3.8절 BS8d9). object는 시험이 직접 만들어 컴파일러가 필요 없다.
internal static class ModularExportTests
{
    private const string Library = "Engine/Source/Runtime/Library/";
    private const string TestSource = Library + "Tests/LibraryTests.cpp";

    private sealed record Symbol(string Name, int Section, uint Value = 0, byte Class = 2, int Auxiliary = 0);

    public static void Register(TestSuite suite)
    {
        suite.Add("ModularExports.SymbolNames", () =>
        {
            (string Symbol, string? Expected)[] cases =
            [
                ("?MakeBmpFromDib@platform@rocks@@YA?AV?$Result@X@2@V?$Span@$$CBE@2@@Z", "rocks::platform MakeBmpFromDib"),
                ("?TryAdd@NetActorDependencies@net@rocks@@QEAA?AV?$Result@X@3@UObjectHandle@3@0@Z", "rocks::net::NetActorDependencies TryAdd"),
                ("??0ReferencedMeshInput@mesh_cook@rocks@@QEAA@XZ", "rocks::mesh_cook::ReferencedMeshInput ReferencedMeshInput"),
                ("??1ReferencedMeshInput@mesh_cook@rocks@@QEAA@XZ", "rocks::mesh_cook::ReferencedMeshInput ~ReferencedMeshInput"),
                ("??4Value@rocks@@QEAAAEAU01@$$QEAU01@@Z", "rocks::Value operator"),
                ("?logFastMinimum@rocks@@3EA", "rocks logFastMinimum"),
                // 이미 나온 이름은 번호로 가리킨다.
                ("?Same@0rocks@@YAXXZ", "rocks::Same Same"),
                // 템플릿, 이름 없는 네임스페이스, 함수 안, 컴파일러가 만든 것이다.
                ("??$Make@H@rocks@@YAXXZ", null),
                ("?Size@?$Array@H@rocks@@QEBA_KXZ", null),
                ("?Local@?A0x1234ABCD@rocks@@YAXXZ", null),
                ("?value@?1??Get@rocks@@YAHXZ@4HA", null),
                ("??_7Object@rocks@@6B@", null),
                // 네임스페이스 밖의 이름과 C 이름, 잘린 이름이다.
                ("?Global@@YAXXZ", null),
                ("memcpy", null),
                ("?Cut@rocks", null),
                ("?", null)
            ];
            foreach ((string symbol, string? expected) in cases)
            {
                Verify.Equal(expected, CoffSymbols.Member(symbol) is (string scope, string name) ? scope + " " + name : null, symbol);
            }
        });
        suite.Add("ModularExports.HeaderDeclarations", () =>
        {
            const string header = """
                #pragma once
                #define IGNORED(x) \
                    class ROCKS_LIBRARY_API x {
                // class ROCKS_LIBRARY_API Comment;
                /* ROCKS_LIBRARY_API void Block();
                */
                namespace rocks { class Forward; }
                extern "C" { ROCKS_LIBRARY_API void Plain(); }
                namespace rocks::library {
                constexpr char Quote = '"', Brace = '{'; constexpr int Big = 1'000;
                ROCKS_LIBRARY_API Result<Array<int>> Free(Span<const uint8> bytes, Options options = {},
                                                          int last = 3) noexcept;
                Result<void(int)> Hidden(int value);
                [[nodiscard]] ROCKS_LIBRARY_API extern uint8 global;
                inline int Body() { if (true) { return Hidden(1); } return 2; }
                enum class Mode : uint8 { A, B };
                ROCKS_STRUCT(Category = "A;B{")
                struct [[nodiscard]] ROCKS_LIBRARY_API alignas(16) Whole final : public Base<int> {
                    ROCKS_GENERATED_BODY()

                public:
                    explicit Whole(int value);
                    struct Inner { void Call(); };
                };
                template <class T, class U = Array<T>> class Box { void Put(T value); };
                template <> struct Box<int> { void Put(int value); };
                class Partial {
                public:
                    Partial() noexcept : a_{1}, b_(2) { Run(); }
                    ROCKS_LIBRARY_API ~Partial();
                    ROCKS_LIBRARY_API Partial& operator=(Partial&& other) noexcept;
                    ROCKS_PROPERTY(Min = 1) int count = 1;
                    decltype(1) Typed() const;
                    Partial(const Partial&) = delete; Partial(int) = default;
                    friend ROCKS_LIBRARY_API void Near(Partial& value);
                private:
                    int a_{0};
                };
                } // namespace rocks::library
                """;
            var found = HeaderDeclarations.Read(header);
            string Lines(bool exported) => string.Join('\n', found.Where(item => item.Exported == exported)
                .Select(item => $"{item.Line} {(item.IsType ? "type " : "")}{item.Name}"));
            Verify.Equal(string.Join('\n', "8 Plain", "11 rocks::library::Free", "14 rocks::library::global", "18 type rocks::library::Whole",
                "30 rocks::library::Partial::~Partial", "31 rocks::library::Partial::operator", "35 rocks::library::Near"), Lines(true), "exported declarations");
            string hidden = Lines(false);
            foreach (string name in new[] { "7 type rocks::Forward", "13 rocks::library::Hidden", "22 rocks::library::Whole::Whole", "23 type rocks::library::Whole::Inner",
                "23 rocks::library::Whole::Inner::Call", "25 rocks::library::Box::Put", "26 rocks::library::Box<>::Put", "32 rocks::library::Partial::count",
                "33 rocks::library::Partial::Typed" })
            {
                Verify.That(hidden.Split('\n').Contains(name), $"missing '{name}' in:\n{hidden}");
            }
        });
        suite.Add("ModularExports.MonolithicCode", () =>
        {
            const string text = "a\n#if ROCKS_MONOLITHIC && X\n#include <b.h>\nb\n#if Y\nc\n#endif\n#else\nd\n#endif\n#if !ROCKS_MONOLITHIC\ne\n#else\nf\n#endif\n#if Z\ng\n#else\nh\n#endif\n" +
                "#if ROCKS_MONOLITHIC || Z\ni\n#endif\n";
            string kept = ModularExportCheck.WithoutMonolithicCode(text);
            Verify.Equal("adeghi", string.Concat(kept.Split('\n').Where(line => !line.StartsWith('#'))), "kept code");
            Verify.Equal(text.Count(letter => letter == '\n'), kept.Count(letter => letter == '\n'), "line numbers");
            Verify.That(!kept.Contains("b.h"), "includes of the removed branch");
        });
        foreach (bool big in new[] { false, true })
        {
            suite.Add("ModularExports.FindsMissingExports" + (big ? "InBigObjects" : ""), () => FindsMissingExports(big));
        }

        suite.Add("ModularExports.RejectsAnUnfinishedBuild", () =>
        {
            using TemporaryDirectory temp = new();
            string output = Build(temp, false, ("Library", Library + "Private/A.cpp", []));
            File.Delete(temp.FilePath("out/target/obj/Library/u1/0.obj"));
            Verify.Throws<InvalidDataException>(() => ModularExportCheck.Verify(temp.Root, output, new HashSet<string>(), 2));
            File.WriteAllBytes(temp.FilePath("out/target/obj/Library/u1/0.obj"), [.. "BC"u8, 0xC0, 0xDE, .. new byte[64]]);
            Verify.Throws<InvalidDataException>(() => ModularExportCheck.Verify(temp.Root, output, new HashSet<string>(), 2));
            // 차례로 실패한 빌드, 계획만 세운 빌드, 컴파일한 것이 없는 빌드다.
            foreach ((string succeeded, string planOnly) in new[] { ("false", "false"), ("true", "true"), ("true", "false") })
            {
                temp.Write("out/target/action-report.json", $"{{\"Succeeded\":{succeeded},\"PlanOnly\":{planOnly},\"Actions\":[]}}");
                Verify.Throws<InvalidDataException>(() => ModularExportCheck.Verify(temp.Root, output, new HashSet<string>(), 2));
            }
        });
    }

    private static void FindsMissingExports(bool big)
    {
        const string hidden = "?Hidden@library@rocks@@YAXXZ";
        const string free = "?Free@library@rocks@@YAXXZ";
        const string whole = "?Run@Whole@library@rocks@@QEAAXXZ";
        const string inner = "?Call@Inner@Whole@library@rocks@@QEAAXXZ";
        const string mixed = "?Mixed@library@rocks@@YAXH@Z";
        const string undeclared = "?Undeclared@library@rocks@@YAXXZ";
        const string generated = "?RegisterLibraryTypes@rocks@@YAXXZ";
        const string inside = "?Inside@library@rocks@@YAXXZ";
        const string shared = "?Shared@library@rocks@@YAXXZ";
        using TemporaryDirectory temp = new();
        temp.Write(Library + "Private/Library.h", """
            namespace rocks::library {
            ROCKS_LIBRARY_API void Free();
            void Hidden();
            void Inside();
            void Shared();
            ROCKS_LIBRARY_API void Mixed();
            void Mixed(int value);
            class ROCKS_LIBRARY_API Whole {
                void Run();
                struct Inner {
                    void Call();
                };
            };
            }
            """);
        temp.Write("out/target/Generated/Library/Library.generated.h", "namespace rocks { ROCKS_LIBRARY_API void RegisterLibraryTypes(); }\n");
        string[] all = [hidden, free, whole, inner, mixed, undeclared, generated, shared];
        string output = Build(temp, big,
            ("Library", Library + "Private/A.cpp", [.. all.Select(name => new Symbol(name, 1)), new(inside, 0)]),
            // 같은 모듈의 다른 object가 정의한다.
            ("Library", Library + "Private/B.cpp", [new(inside, 1)]),
            // 부가 레코드, 정적 심볼, 공용 심볼, 이 타깃에 정의가 없는 심볼은 세지 않는다.
            ("Tests", TestSource, [new(".text", 1, Class: 3, Auxiliary: 1), .. all.Select(name => new Symbol(name, 0)), new(shared, 2), new("memcpy", 0),
                new("?Missing@library@rocks@@YAXXZ", 0), new(inside, 0, Class: 3), new("?common@library@rocks@@3HA", 0, Value: 4)]));
        // 지난 빌드의 object는 action-report.json에 없으므로 읽지 않는다.
        File.WriteAllBytes(temp.FilePath("out/target/obj/Tests/u1/stale.obj"), Object(big, [new(inside, 0)]));

        ModularExportCheck.Result result = ModularExportCheck.Verify(temp.Root, output, new HashSet<string>(), 2);
        Verify.Equal(3, result.Objects, "objects");
        Verify.Equal(7, result.Crossing, "crossing symbols");
        string failures = string.Join('\n', result.Failures);
        Verify.Equal(2, result.Failures.Count, failures);
        Verify.Contains(Library + "Private/Library.h:3: modular-export: rocks::library::Hidden is defined in module Library and used by module Tests (" + TestSource +
            "), but its declaration has no ROCKS_LIBRARY_API", failures, "a function without the macro");
        Verify.Contains("Library.h:11: modular-export: rocks::library::Whole::Inner::Call", failures, "the macro of the outer class does not reach a nested class");
        string notes = string.Join('\n', result.Notes);
        Verify.Contains("only some overloads are exported: rocks::library::Mixed", notes, "overloads");
        Verify.Contains("1 symbol(s) not judged, no header declares it: rocks::library::Undeclared", notes, "a symbol without a declaration");

        // 시험 도우미 헤더의 inline 코드가 써도 찾는다. 선언한 헤더만으로는 쓰는 것이 아니다.
        string support = Library + "Tests/LibraryTestSupport.h";
        temp.Write(TestSource, "");
        temp.Write(support, "// Call\n#define CALL Inner().Call()\ninline void Support() { Hidden(); }");
        File.AppendAllLines(Path.Combine(output, "obj/Tests/u1/2.obj.deps"), ["00 " + temp.FilePath(Library + "Private/Library.h"), "00 " + temp.FilePath(support)]);
        Verify.Contains("(" + support + ")", ModularExportCheck.Verify(temp.Root, output, new HashSet<string>(), 2).Failures.Single().ToString(), "a test support header");
        // 묶음에 Modular에서 빼는 시험이 섞이면, 이름이 같은 것만으로는 쓰는 소스로 보지 않는다. 헤더를 직접 include해야 한다.
        var first = new HashSet<string> { Path.GetFullPath(temp.FilePath(Library + "Private/First.cpp")) };
        temp.Write(TestSource, "Hidden();");
        ModularExportCheck.Result mixedBatch = ModularExportCheck.Verify(temp.Root, output, first, 2);
        Verify.Equal(0, mixedBatch.Failures.Count, "a common name in a mixed batch");
        Verify.Contains("only objects with Monolithic-only code use it: rocks::library::Hidden", string.Join('\n', mixedBatch.Notes), "the reason is told");
        temp.Write(TestSource, "#include <Library/Private/Library.h>\nHidden();");
        Verify.Equal(1, ModularExportCheck.Verify(temp.Root, output, first, 2).Failures.Count, "a direct include in a mixed batch");
        temp.Write(support, "");
        // Modular에서 컴파일하지 않는 시험만 쓰면 위반이 아니다.
        ModularExportCheck.Result skipped = ModularExportCheck.Verify(temp.Root, output, new HashSet<string> { Path.GetFullPath(temp.FilePath(TestSource)) }, 2);
        Verify.Equal(0, skipped.Failures.Count, string.Join('\n', skipped.Failures));
        temp.Write(TestSource, "#if ROCKS_MONOLITHIC\nHidden(); Inner().Call();\n#endif\n");
        ModularExportCheck.Result guarded = ModularExportCheck.Verify(temp.Root, output, new HashSet<string>(), 2);
        Verify.Equal(0, guarded.Failures.Count, string.Join('\n', guarded.Failures));
        // 안쪽 클래스의 멤버는 클래스 이름이 없으면 같은 이름의 다른 함수일 수 있다.
        temp.Write(TestSource, "Call();");
        Verify.Equal(0, ModularExportCheck.Verify(temp.Root, output, new HashSet<string>(), 2).Failures.Count, "a name shared with a nested class member");
        temp.Write(TestSource, "Hidden(); Inner().Call();");
        temp.Write(Library + "Private/Library.h", """
            namespace rocks::library {
            ROCKS_LIBRARY_API void Hidden();
            class Whole { struct ROCKS_LIBRARY_API Inner { void Call(); }; };
            }
            """);
        Verify.Equal(0, ModularExportCheck.Verify(temp.Root, output, new HashSet<string>(), 1).Failures.Count, "no failures after the fix");
    }

    // 모듈마다 object를 쓰고 빌드 출력 폴더를 돌려준다.
    private static string Build(TemporaryDirectory temp, bool big, params (string Module, string Source, Symbol[] Symbols)[] objects)
    {
        string output = temp.FilePath("out/target");
        // object를 만들지 않는 action도 있다.
        var actions = new List<object> { new { Module = "Library", Kind = "Archive", OutputPath = Path.Combine(output, "lib", "Library.lib") } };
        for (int index = 0; index < objects.Length; ++index)
        {
            (string module, string source, Symbol[] symbols) = objects[index];
            string path = Path.Combine(output, "obj", module, "u1", index + ".obj");
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllBytes(path, Object(big, symbols));
            // 유니티 묶음처럼 생성한 소스, 심볼을 쓰지 않는 소스, 쓰는 소스의 차례다.
            string unity = Path.Combine(output, "Unity", module, index + ".cpp");
            string first = temp.FilePath(Library + "Private/First.cpp");
            temp.Write("out/target/Unity/" + module + "/" + index + ".cpp", "");
            temp.Write(Library + "Private/First.cpp", "");
            temp.Write(source, "Hidden(); Inner().Call(); Mixed(1);");
            File.WriteAllLines(path + ".deps", ["rocks-dependency-record 1", "00 " + unity, "00 " + first, "00 " + temp.FilePath(source)]);
            actions.Add(new { Module = module, Kind = "Compile", OutputPath = path });
        }

        temp.Write("out/target/action-report.json", JsonSerializer.Serialize(new { Succeeded = true, PlanOnly = false, Actions = actions }));
        return output;
    }

    // 섹션 없이 심볼 테이블과 문자열 테이블만 있는 COFF object다.
    private static byte[] Object(bool big, Symbol[] symbols)
    {
        int headerSize = big ? 56 : 20;
        int recordSize = big ? 20 : 18;
        var table = new List<byte>();
        var strings = new List<byte> { 0, 0, 0, 0 };
        foreach (Symbol symbol in symbols)
        {
            byte[] record = new byte[recordSize];
            byte[] name = Encoding.ASCII.GetBytes(symbol.Name);
            if (name.Length <= 8)
            {
                name.CopyTo(record, 0);
            }
            else
            {
                BinaryPrimitives.WriteInt32LittleEndian(record.AsSpan(4), strings.Count);
                strings.AddRange(name);
                strings.Add(0);
            }

            BinaryPrimitives.WriteUInt32LittleEndian(record.AsSpan(8), symbol.Value);
            if (big)
            {
                BinaryPrimitives.WriteInt32LittleEndian(record.AsSpan(12), symbol.Section);
            }
            else
            {
                BinaryPrimitives.WriteInt16LittleEndian(record.AsSpan(12), (short)symbol.Section);
            }

            record[recordSize - 2] = symbol.Class;
            record[recordSize - 1] = (byte)symbol.Auxiliary;
            table.AddRange(record);
            // 부가 레코드는 심볼이 아니다. 심볼로 읽으면 드러나게 외부 심볼처럼 채운다.
            table.AddRange(Enumerable.Repeat((byte)2, recordSize * symbol.Auxiliary));
        }

        byte[] header = new byte[headerSize];
        int count = symbols.Sum(symbol => 1 + symbol.Auxiliary);
        if (big)
        {
            BinaryPrimitives.WriteUInt16LittleEndian(header.AsSpan(2), 0xFFFF);
            BinaryPrimitives.WriteUInt16LittleEndian(header.AsSpan(4), 2);
            BinaryPrimitives.WriteUInt16LittleEndian(header.AsSpan(6), 0x8664);
            BinaryPrimitives.WriteInt32LittleEndian(header.AsSpan(48), headerSize);
            BinaryPrimitives.WriteInt32LittleEndian(header.AsSpan(52), count);
        }
        else
        {
            BinaryPrimitives.WriteUInt16LittleEndian(header, 0x8664);
            BinaryPrimitives.WriteInt32LittleEndian(header.AsSpan(8), headerSize);
            BinaryPrimitives.WriteInt32LittleEndian(header.AsSpan(12), count);
        }

        byte[] text = [.. strings];
        BinaryPrimitives.WriteInt32LittleEndian(text, text.Length);
        return [.. header, .. table, .. text];
    }
}

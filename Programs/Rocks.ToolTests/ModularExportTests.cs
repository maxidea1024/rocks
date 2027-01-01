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
                "30 rocks::library::Partial::~Partial", "31 rocks::library::Partial::operator", "34 rocks::library::Near"), Lines(true), "exported declarations");
            string hidden = Lines(false);
            foreach (string name in new[] { "7 type rocks::Forward", "13 rocks::library::Hidden", "22 rocks::library::Whole::Whole", "23 type rocks::library::Whole::Inner",
                "23 rocks::library::Whole::Inner::Call", "25 rocks::library::Box::Put", "26 rocks::library::Box<>::Put", "32 rocks::library::Partial::count",
                "33 rocks::library::Partial::Typed" })
            {
                Verify.That(hidden.Split('\n').Contains(name), $"missing '{name}' in:\n{hidden}");
            }
        });
        foreach (bool big in new[] { false, true })
        {
            suite.Add("ModularExports.FindsMissingExports" + (big ? "InBigObjects" : ""), () => FindsMissingExports(big));
        }

        suite.Add("ModularExports.RejectsAnUnfinishedBuild", () =>
        {
            using TemporaryDirectory temp = new();
            string database = Build(temp, false, ("Library", Library + "Private/A.cpp", []));
            File.Delete(temp.FilePath("out/target/obj/Library/u1/0.obj"));
            Verify.Throws<InvalidDataException>(() => ModularExportCheck.Verify(temp.Root, database, 2));
            File.WriteAllBytes(temp.FilePath("out/target/obj/Library/u1/0.obj"), [.. "BC"u8, 0xC0, 0xDE, .. new byte[64]]);
            Verify.Throws<InvalidDataException>(() => ModularExportCheck.Verify(temp.Root, database, 2));
            temp.Write("out/target/compile_commands.json", "[]");
            Verify.Throws<InvalidDataException>(() => ModularExportCheck.Verify(temp.Root, database, 2));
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
        string database = Build(temp, big,
            ("Library", Library + "Private/A.cpp", [.. all.Select(name => new Symbol(name, 1)), new(inside, 0)]),
            // 같은 모듈의 다른 object가 정의한다.
            ("Library", Library + "Private/B.cpp", [new(inside, 1)]),
            // 부가 레코드, 정적 심볼, 공용 심볼, 이 타깃에 정의가 없는 심볼은 세지 않는다.
            ("Tests", TestSource, [new(".text", 1, Class: 3, Auxiliary: 1), .. all.Select(name => new Symbol(name, 0)), new(shared, 2), new("memcpy", 0),
                new("?Missing@library@rocks@@YAXXZ", 0), new(inside, 0, Class: 3), new("?common@library@rocks@@3HA", 0, Value: 4)]));
        // 지난 빌드의 object는 compile DB에 없으므로 읽지 않는다.
        File.WriteAllBytes(temp.FilePath("out/target/obj/Tests/u1/stale.obj"), Object(big, [new(inside, 0)]));

        ModularExportCheck.Result result = ModularExportCheck.Verify(temp.Root, database, 2);
        Verify.Equal(3, result.Objects, "objects");
        Verify.Equal(7, result.Crossing, "crossing symbols");
        string failures = string.Join('\n', result.Failures);
        Verify.Equal(2, result.Failures.Count, failures);
        Verify.Contains(Library + "Private/Library.h:3: modular-export: rocks::library::Hidden is defined in module Library and used by module Tests (" + TestSource +
            "), but its declaration has no ROCKS_LIBRARY_API", failures, "a function without the macro");
        Verify.Contains("Library.h:11: modular-export: rocks::library::Whole::Inner::Call", failures, "the macro of the outer class does not reach a nested class");
        string notes = string.Join('\n', result.Notes);
        Verify.Contains("only some declarations of rocks::library::Mixed are exported", notes, "overloads");
        Verify.Contains("no header declares 1 symbol(s) that cross modules: rocks::library::Undeclared", notes, "a symbol without a declaration");

        StringWriter output = new();
        StringWriter error = new();
        Verify.Equal(1, ModularExportCheck.Run(temp.Root, database, 1, output, error), "exit code with failures");
        Verify.Contains("rocks::library::Hidden", error.ToString(), "failures are written");
        Verify.Contains("modular-exports: 2 missing export(s)", output.ToString(), "the summary is written");
        temp.Write(Library + "Private/Library.h", """
            namespace rocks::library {
            ROCKS_LIBRARY_API void Hidden();
            class Whole { struct ROCKS_LIBRARY_API Inner { void Call(); }; };
            }
            """);
        Verify.Equal(0, ModularExportCheck.Run(temp.Root, database, 1, output, error), "exit code after the fix");
    }

    // 모듈마다 object를 쓰고 compile DB의 경로를 돌려준다.
    private static string Build(TemporaryDirectory temp, bool big, params (string Module, string Source, Symbol[] Symbols)[] objects)
    {
        var entries = new List<object>();
        for (int index = 0; index < objects.Length; ++index)
        {
            (string module, string source, Symbol[] symbols) = objects[index];
            string path = temp.FilePath($"out/target/obj/{module}/u1/{index}.obj");
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllBytes(path, Object(big, symbols));
            entries.Add(new { directory = temp.Root, file = source, output = path, arguments = new[] { "clang-cl", "/c" } });
        }

        temp.Write("out/target/compile_commands.json", JsonSerializer.Serialize(entries));
        return temp.FilePath("out/target/compile_commands.json");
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

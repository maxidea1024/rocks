using System.Text;
using Rocks.Build;

/// <summary>
/// 리플렉션 헤더 탐색(ReflectionHeaderScan)의 표지 판정을 파일에서 검사한다. 파일 byte 거르기(표지 낱말이 없으면 문자열로 바꾸지 않는다 —
/// Docs/Design/BuildReuse 9.2절)가 표지를 놓치지 않는지, 주석·전처리 줄 안의 낱말은 표지가 아닌지, UTF-8 BOM·UTF-16 BOM 헤더도 같은
/// 판정인지 본다.
/// </summary>
internal static class ReflectionHeaderScanTests
{
    public static void Run(string root, Action<string> pass)
    {
        string module = Path.Combine(root, "reflection-scan", "Module");
        string include = Directory.CreateDirectory(Path.Combine(module, "Public")).FullName;
        var cases = new (string Name, byte[] Bytes, bool Reflected, bool ShaderParameters)[]
        {
            ("Class.h", Utf8("#pragma once\nROCKS_CLASS()\nclass A {};\n"), true, false),
            ("Constant.h", Utf8("ROCKS_CONSTANT\nconstexpr int Value = 1;\n"), true, false),
            ("Bom.h", [0xEF, 0xBB, 0xBF, .. Utf8("ROCKS_STRUCT()\nstruct B {};\n")], true, false),
            ("Wide.h", [.. Encoding.Unicode.GetPreamble(), .. Encoding.Unicode.GetBytes("ROCKS_ENUM()\nenum class C {};\n")], true, false),
            ("Comment.h", Utf8("// ROCKS_CLASS()\n/* ROCKS_STRUCT() */\nclass D {};\n"), false, false),
            ("Define.h", Utf8("#define MAKE ROCKS_CLASS()\\\n  ROCKS_STRUCT()\nstruct E {};\n"), false, false),
            ("Middle.h", Utf8("int x; ROCKS_CLASS()\n"), false, false),
            ("Plain.h", Utf8("#pragma once\nstruct F {};\n"), false, false),
            ("Parameters.h", Utf8("ROCKS_SHADER_PARAMETERS(G)\n"), false, true)
        };
        foreach ((string name, byte[] bytes, _, _) in cases)
        {
            File.WriteAllBytes(Path.Combine(include, name), bytes);
        }

        string[] reflected = [.. ReflectionHeaderScan.Discover(module, [include], []).Select(header => header.Include)];
        string[] expected = [.. cases.Where(item => item.Reflected).Select(item => item.Name).Order(StringComparer.Ordinal)];
        Check(reflected.SequenceEqual(expected), "reflection headers: " + string.Join(",", reflected) + " instead of " + string.Join(",", expected));
        string[] parameters = [.. ReflectionHeaderScan.DiscoverShaderParameters(module, [include], []).Select(header => header.Include)];
        Check(parameters.SequenceEqual(["Parameters.h"]), "shader parameter headers: " + string.Join(",", parameters));
        foreach ((string name, byte[] bytes, bool isReflected, _) in cases)
        {
            using var reader = new StreamReader(new MemoryStream(bytes), Encoding.UTF8, detectEncodingFromByteOrderMarks: true);
            Check(ReflectionHeaderScan.HasMarkup(reader.ReadToEnd()) == isReflected, "HasMarkup must agree with the file scan for " + name);
        }

        Snapshot(root);
        pass("reflection header scan: byte filter keeps markup, comments and directives are not markup, UTF-8 and UTF-16 BOM, shader parameters");
    }

    // 소스 트리 기억(SourceTreeSnapshot)은 읽은 때의 트리만 보여 주고, 입력이 다른 찾기의 결과를 섞지 않으며, 기억 없이 찾은 것과 같다.
    private static void Snapshot(string root)
    {
        string module = Path.Combine(root, "source-snapshot", "Module");
        string first = Directory.CreateDirectory(Path.Combine(module, "Public")).FullName;
        string second = Directory.CreateDirectory(Path.Combine(module, "Private", "Deep")).FullName;
        string marked = Path.Combine(first, "Marked.h");
        File.WriteAllText(marked, "ROCKS_CLASS()\nclass A {};\n");
        File.WriteAllText(Path.Combine(second, "Hidden.h"), "ROCKS_CLASS()\nclass B {};\n");
        File.WriteAllText(Path.Combine(second, "b.cpp"), "");
        File.WriteAllText(Path.Combine(module, "a.cpp"), "");
        File.WriteAllText(Path.Combine(module, "a.cppm"), "");
        string hidden = Path.Combine(module, "Private");

        var snapshot = new SourceTreeSnapshot();
        string Found(IReadOnlyList<string> publics, IReadOnlyList<string> privates, SourceTreeSnapshot? tree) =>
            string.Join(",", ReflectionHeaderScan.Discover(module, publics, privates, tree).Select(header => header.Include + ":" + header.Private));
        foreach (SourceTreeSnapshot? tree in new[] { null, snapshot, snapshot })
        {
            Check(Found([first], [hidden], tree) == "Deep/Hidden.h:True,Marked.h:False", "both directories: " + Found([first], [hidden], tree));
            Check(Found([hidden], [first], tree) == "Deep/Hidden.h:False,Marked.h:True", "swapped visibility is another search");
            Check(Found([first, hidden], [], tree) == "Deep/Hidden.h:False,Marked.h:False", "the public and private lists do not run together");
            Check(ReflectionHeaderScan.DiscoverShaderParameters(module, [first], [hidden], tree).Count == 0, "the wanted mark is part of the search");
            Check(ReflectionHeaderScan.MarkedOutside(module, [first], [], tree).SequenceEqual([Path.Combine(second, "Hidden.h")]) &&
                ReflectionHeaderScan.MarkedOutside(module, [first], [hidden], tree).Count == 0, "the excluded folders are part of the search");
        }

        string[] listed = [.. Directory.GetFiles(module, "*.cpp", SearchOption.AllDirectories).Order(StringComparer.Ordinal)];
        Check(snapshot.FilesUnder(module, ".cpp").SequenceEqual(listed) && listed.Length == 2, "FilesUnder matches Directory.GetFiles");
        SourceDirectory listing = snapshot.Directory(module)!;
        Check(listing.HasFile("a.cpp") && !listing.HasFile("Public") && listing.HasDirectory("Public") && !listing.HasDirectory("a.cpp") &&
            snapshot.Directory(Path.Combine(module, "Missing")) is null, "files and directories are kept apart");

        // 미리 읽은 기억도 같은 결과를 내고, 들어가지 않을 폴더의 헤더는 뒤의 찾기가 읽는다. 읽지 못하는 헤더의 오류는 찾기가 낸다.
        var ahead = new SourceTreeSnapshot();
        ReflectionHeaderScan.ReadAhead([module, Path.Combine(module, "Missing")], [second], ahead);
        string changed = Path.Combine(second, "Hidden.h");
        string content = File.ReadAllText(changed);
        File.WriteAllText(marked, "class A {};\n");
        File.WriteAllText(changed, "class B {};\n");
        Check(Found([first], [hidden], ahead) == "Marked.h:False", "read ahead covers the module folder and stops at the excluded one: " +
            Found([first], [hidden], ahead));
        File.WriteAllText(marked, "ROCKS_CLASS()\nclass A {};\n");
        File.WriteAllText(changed, content);
        if (OperatingSystem.IsWindows())
        {
            var locked = new SourceTreeSnapshot();
            using FileStream holder = new(marked, FileMode.Open, FileAccess.Read, FileShare.None);
            ReflectionHeaderScan.ReadAhead([module], [], locked);
            bool failed = false;
            try
            {
                Found([first], [hidden], locked);
            }
            catch (IOException error)
            {
                failed = error.Message.Contains("Marked.h", StringComparison.Ordinal);
            }

            Check(failed, "a header that cannot be read fails in the search");
        }

        // 폴더 목록만 미리 읽은 것도 같다. 들어가지 않은 폴더는 물을 때 읽는다. 없는 시작 폴더는 넘어간다.
        var folders = new SourceTreeSnapshot();
        folders.ReadAhead([module, Path.Combine(module, "Missing")], (directory, listed, child) => child != "Deep");
        string early = Path.Combine(hidden, "early.cpp");
        string late = Path.Combine(second, "late.cpp");
        File.WriteAllText(early, "");
        File.WriteAllText(late, "");
        IReadOnlyList<string> sources = folders.FilesUnder(module, ".cpp");
        Check(!sources.Contains(early) && sources.Contains(late), "folders are read ahead except the ones that were not entered: " + string.Join(", ", sources));
        File.Delete(early);
        File.Delete(late);

        // 계획이 물을 소스를 미리 읽은 것도 같다. 읽지 못한 소스의 오류는 물을 때 나고, 미리 읽지 않은 소스는 물을 때 읽는다.
        string plain = Path.Combine(module, "plain.cc");
        string defines = Path.Combine(module, "defines.cc");
        string later = Path.Combine(module, "later.cc");
        File.WriteAllText(plain, "#include <a.h>\n#define A 1\n");
        File.WriteAllText(defines, "#define A 1\n#include <a.h>\n");
        File.WriteAllText(later, "");
        var planned = new SourceTreeSnapshot();
        planned.ReadSources([plain, defines, Path.Combine(module, "missing.cc")], [plain, defines, Path.Combine(module, "missing.cc")]);
        long length = new FileInfo(plain).Length;
        File.WriteAllText(plain, "#define A 1\n#include <a.h>\n// changed\n");
        File.WriteAllText(later, "#define A 1\n#include <a.h>\n");
        Check(!planned.DefinesBeforeFirstInclude(plain) && planned.DefinesBeforeFirstInclude(defines) && planned.DefinesBeforeFirstInclude(later) &&
            planned.Length(plain) == length && planned.Length(later) == new FileInfo(later).Length, "sources read ahead answer what was read");
        foreach (Action ask in new Action[] { () => planned.Length(Path.Combine(module, "missing.cc")), () => planned.DefinesBeforeFirstInclude(Path.Combine(module, "missing.cc")) })
        {
            bool failed = false;
            try
            {
                ask();
            }
            catch (FileNotFoundException)
            {
                failed = true;
            }

            Check(failed, "a missing source fails when it is asked for");
        }

        foreach (string source in new[] { plain, defines, later })
        {
            File.Delete(source);
        }

        // 읽은 뒤의 변경은 이 기억에 보이지 않고, 새 기억에는 보인다.
        File.WriteAllText(marked, "class A {};\n");
        File.WriteAllText(Path.Combine(module, "c.cpp"), "");
        Check(Found([first], [], snapshot) == "Marked.h:False" && snapshot.FilesUnder(module, ".cpp").Count == 2, "a snapshot keeps the tree it read");
        Check(Found([first], [], new()) == "" && Found([first], [], null) == "" && new SourceTreeSnapshot().FilesUnder(module, ".cpp").Count == 3,
            "a new snapshot reads the changed tree");
    }

    private static byte[] Utf8(string text) => new UTF8Encoding(false).GetBytes(text);

    private static void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}

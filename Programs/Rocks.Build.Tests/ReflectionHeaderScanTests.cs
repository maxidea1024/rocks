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
        RememberedMarks(root);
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

        // 읽은 뒤의 변경은 이 기억에 보이지 않고, 새 기억에는 보인다.
        File.WriteAllText(marked, "class A {};\n");
        File.WriteAllText(Path.Combine(module, "c.cpp"), "");
        Check(Found([first], [], snapshot) == "Marked.h:False" && snapshot.FilesUnder(module, ".cpp").Count == 2, "a snapshot keeps the tree it read");
        Check(Found([first], [], new()) == "" && Found([first], [], null) == "" && new SourceTreeSnapshot().FilesUnder(module, ".cpp").Count == 3,
            "a new snapshot reads the changed tree");
    }

    // 표지는 파일 정체로 기억한다. 정체가 그대로면 열지 않고, 크기·수정 시각·파일 하나라도 달라지면 다시 읽는다.
    private static void RememberedMarks(string root)
    {
        string module = Path.Combine(root, "remembered-marks");
        string directory = Directory.CreateDirectory(Path.Combine(module, "Public")).FullName;
        string header = Path.Combine(directory, "Marked.h");
        const string marked = "ROCKS_CLASS()\nclass A {};\n";
        string plain = "class A {};".PadRight(marked.Length);
        DateTime written = DateTime.UtcNow.AddHours(-1);
        void Write(string text, DateTime time)
        {
            File.WriteAllText(header, text);
            File.SetLastWriteTimeUtc(header, time);
        }

        int Count() => ReflectionHeaderScan.Discover(module, [directory], [], new SourceTreeSnapshot()).Count;
        Write(marked, written);
        Check(Count() == 1, "the marked header is found");
        Write(plain, written);
        bool identified = FileIdentity.TryGet(header, out _);
        Check(Count() == (identified ? 1 : 0), "an unchanged identity is not read again");
        Write(plain, written.AddSeconds(1));
        Check(Count() == 0, "a new time reads the header again");
        Write(marked + "\n", written.AddSeconds(1));
        Check(Count() == 1, "a new size reads the header again");

        // 같은 크기와 시각의 다른 파일로 바꿔 놓은 것이다.
        string other = Path.Combine(directory, "other.tmp");
        File.WriteAllText(other, plain + "\n");
        File.SetLastWriteTimeUtc(other, written.AddSeconds(1));
        File.Move(other, header, overwrite: true);
        Check(Count() == 0, "another file in its place is read");

        // 방금 쓴 파일은 기억하지 않는다. 시각의 같은 눈금 안에 같은 크기로 다시 쓰면 정체가 그대로이기 때문이다. 눈금의 운에 기대지 않게 시각을
        // 앞날로 고정한다(정체의 시각은 플랫폼마다 세는 기준 연도가 다르다).
        DateTime now = DateTime.UtcNow.AddMinutes(10);
        Write(marked, now);
        Check(Count() == 1, "a header written just now");
        Write(plain, now);
        Check(Count() == 0, "a header written just now is not remembered");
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

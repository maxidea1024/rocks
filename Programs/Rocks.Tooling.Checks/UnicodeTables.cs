using System.Globalization;
using System.Security.Cryptography;
using System.Text;
using Rocks.Tooling.Common;

namespace Rocks.Tooling.Checks;

/// <summary>
/// Unicode 데이터(UCD, <c>Core/Source/ThirdParty/UnicodeData</c>)에서 Core의 정규화·case folding·대소문자 바꾸기·General_Category·
/// Default_Ignorable·Script 표(<see cref="OutputPath"/>)를 만든다. 결과는 결정적이다(정렬된 순회·고정 서식·LF). 정책 검사
/// <c>unicode-tables</c>는 저장소의 파일이 지금 원본으로 만든 결과와 byte 단위로 같은지 본다.
/// 설계: Docs/Design/CoreDataFoundations.ko.md 1.3절.
/// </summary>
public static class UnicodeTables
{
    public const string LibraryName = "UnicodeData";
    public const string OutputPath = "Core/Source/Runtime/Core/Private/Text/UnicodeTables.generated.h";
    public const int GeneratorVersion = 4;

    // Script 값 수의 상한이다(레코드의 Script 색인은 8비트 — bit 17–24).
    private const int MaxScripts = 256;
    private const byte NoDirection = 0;
    private const byte LeftToRightLetter = 1;
    private const byte RightToLeftLetter = 2;
    private const int WordBits = 32;
    private const int ScriptShift = 17;
    private const int ScriptCodeLength = 4;
    private const int ScriptMask = MaxScripts - 1;
    private const string UnknownScriptCode = "Zzzz";
    private const string UnknownScriptName = "Unknown";
    private const string ScriptsMissingLine = "# @missing: 0000..10FFFF; Unknown";
    private const int ScriptCodesPerLine = 16;

    // 대소문자 바꾸기 속성의 레코드 자리다(Script 색인 뒤).
    private const int CasedShift = 25;
    private const int CaseIgnorableShift = 26;
    private const int SoftDottedShift = 27;

    // SpecialCasing.txt에서 조건이 붙은 줄이다("코드;소문자;제목;대문자;조건"). CaseMapping.cpp가 코드로 쓰므로 목록이 바뀌면
    // 생성을 멈춘다.
    private static readonly string[] ConditionalCasings =
    [
        "03A3;03C2;03A3;03A3;Final_Sigma",
        "0307;0307;;;lt After_Soft_Dotted",
        "0049;0069 0307;0049;0049;lt More_Above",
        "004A;006A 0307;004A;004A;lt More_Above",
        "012E;012F 0307;012E;012E;lt More_Above",
        "00CC;0069 0307 0300;00CC;00CC;lt",
        "00CD;0069 0307 0301;00CD;00CD;lt",
        "0128;0069 0307 0303;0128;0128;lt",
        "0130;0069;0130;0130;tr",
        "0130;0069;0130;0130;az",
        "0307;;0307;0307;tr After_I",
        "0307;;0307;0307;az After_I",
        "0049;0131;0049;0049;tr Not_Before_Dot",
        "0049;0131;0049;0049;az Not_Before_Dot",
        "0069;0069;0130;0130;tr",
        "0069;0069;0130;0130;az"
    ];

    private const int CodePointCount = 0x110000;
    private const int BlockShift = 8;
    private const int BlockSize = 1 << BlockShift;

    // GeneralCategory 열거 순서(Core/Text/Unicode.h와 같다).
    private static readonly string[] Categories =
    [
        "Lu", "Ll", "Lt", "Lm", "Lo", "Mn", "Mc", "Me", "Nd", "Nl", "No", "Pc", "Pd", "Ps", "Pe", "Pi", "Pf", "Po",
        "Sm", "Sc", "Sk", "So", "Zs", "Zl", "Zp", "Cc", "Cf", "Cs", "Co", "Cn"
    ];

    private static readonly string[] Inputs =
    [
        "UnicodeData.txt", "DerivedNormalizationProps.txt", "CompositionExclusions.txt", "CaseFolding.txt",
        "DerivedCoreProperties.txt", "Scripts.txt", "PropertyValueAliases.txt", "SpecialCasing.txt", "PropList.txt"
    ];

    /// <summary>원본에서 생성한 헤더 텍스트다. 원본이 계약과 다르면(<see cref="FormatException"/>) 표를 만들지 않는다.</summary>
    public static string Generate(string root)
    {
        (string version, SortedDictionary<string, string> hashes, Dictionary<string, string[]> texts) = ReadInputs(root, Inputs);
        var data = new Data();
        ParseUnicodeData(texts["UnicodeData.txt"], data);
        ParseNormalizationProps(texts["DerivedNormalizationProps.txt"], data);
        ParseCaseFolding(texts["CaseFolding.txt"], data);
        ParseBinaryProperty(texts["DerivedCoreProperties.txt"], "Default_Ignorable_Code_Point", data.DefaultIgnorable);
        ParseBinaryProperty(texts["DerivedCoreProperties.txt"], "Cased", data.Cased);
        ParseBinaryProperty(texts["DerivedCoreProperties.txt"], "Case_Ignorable", data.CaseIgnorable);
        ParseBinaryProperty(texts["PropList.txt"], "Soft_Dotted", data.SoftDotted);
        ParseSpecialCasing(texts["SpecialCasing.txt"], data);
        CheckCompositionExclusions(texts["CompositionExclusions.txt"], data);
        ParseScripts(texts["Scripts.txt"], texts["PropertyValueAliases.txt"], data);
        return Emit(version, hashes, data);
    }

    /// <summary>다른 생성기가 쓰는 속성이다(<see cref="UnicodeProperties"/>).</summary>
    internal static UnicodeProperties LoadProperties(string root)
    {
        (_, _, Dictionary<string, string[]> texts) = ReadInputs(root, Inputs);
        var data = new Data();
        ParseUnicodeData(texts["UnicodeData.txt"], data);
        ParseScripts(texts["Scripts.txt"], texts["PropertyValueAliases.txt"], data);
        var unified = new bool[CodePointCount];
        ParseBinaryProperty(texts["PropList.txt"], "Unified_Ideograph", unified);
        return new(data.CombiningClass, data.Decomposition, data.Script, data.ScriptCodes, unified);
    }

    /// <summary>names의 원본을 manifest의 해시와 견주고 줄로 나눈다(<see cref="UnicodeBlockTableGenerator"/>도 쓴다).</summary>
    internal static (string Version, SortedDictionary<string, string> Hashes, Dictionary<string, string[]> Texts) ReadInputs(
        string root, IReadOnlyList<string> names)
    {
        string library = Path.Combine(Path.GetFullPath(root), ThirdPartyManifest.CoreThirdPartyRoot, LibraryName);
        ThirdPartyManifest manifest = ThirdPartyManifest.Read(library);
        if (manifest.Kind != ThirdPartyKind.Data)
        {
            throw new FormatException($"{LibraryName}: manifest must be a data library");
        }

        string upstream = Path.Combine(library, manifest.UpstreamDirectory);
        var hashes = new SortedDictionary<string, string>(StringComparer.Ordinal);
        var texts = new Dictionary<string, string[]>(StringComparer.Ordinal);
        foreach (string name in names)
        {
            byte[] bytes = File.ReadAllBytes(Path.Combine(upstream, name));
            string hash = Convert.ToHexStringLower(SHA256.HashData(bytes));
            if (!manifest.Files.TryGetValue(name, out string? listed) || listed != hash)
            {
                throw new FormatException($"{LibraryName}: {name} differs from the manifest SHA-256");
            }

            hashes[name] = hash;
            texts[name] = new UTF8Encoding(false, true).GetString(bytes).Split('\n');
        }

        return (manifest.Version, hashes, texts);
    }

    /// <summary>저장소의 생성 파일이 원본으로 만든 결과와 같은지 본다(rule id <c>unicode-tables</c>).</summary>
    public static IReadOnlyList<CheckFailure> Check(string root)
    {
        string library = Path.Combine(Path.GetFullPath(root), ThirdPartyManifest.CoreThirdPartyRoot, LibraryName);
        if (!Directory.Exists(library))
        {
            return [];
        }

        string expected;
        try
        {
            expected = Generate(root);
        }
        catch (Exception error) when (error is FormatException or IOException)
        {
            return [new(OutputPath, 0, "unicode-tables", error.Message)];
        }

        string path = Path.Combine(Path.GetFullPath(root), OutputPath);
        if (!File.Exists(path))
        {
            return [new(OutputPath, 0, "unicode-tables", "generated Unicode tables are missing (run unicode-tables --write)")];
        }

        return File.ReadAllText(path, new UTF8Encoding(false)) == expected
            ? []
            : [new(OutputPath, 0, "unicode-tables", "generated Unicode tables are stale or edited (run unicode-tables --write)")];
    }

    /// <summary>생성 결과를 쓴다(write가 false면 차이만 보고). 바뀌었으면 true다.</summary>
    public static bool Run(string root, bool write)
    {
        string expected = Generate(root);
        string path = Path.Combine(Path.GetFullPath(root), OutputPath);
        if (File.Exists(path) && File.ReadAllText(path, new UTF8Encoding(false)) == expected)
        {
            return false;
        }

        if (write)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            string temporary = path + ".tmp";
            File.WriteAllText(temporary, expected, new UTF8Encoding(false));
            File.Move(temporary, path, overwrite: true);
        }

        return true;
    }

    private sealed class Data
    {
        public readonly byte[] Category = Enumerable.Repeat((byte)(Categories.Length - 1), CodePointCount).ToArray();
        public readonly byte[] CombiningClass = new byte[CodePointCount];
        public readonly Dictionary<int, int[]> Decomposition = new();   // 정규 분해 1단계(호환 분해 제외)
        public readonly bool[] FullCompositionExclusion = new bool[CodePointCount];
        public readonly byte[] NfcQuickCheck = new byte[CodePointCount];  // 0 Yes, 1 No, 2 Maybe
        public readonly byte[] NfdQuickCheck = new byte[CodePointCount];  // 0 Yes, 1 No
        public readonly SortedDictionary<int, int> SimpleFolding = new();
        public readonly bool[] DefaultIgnorable = new bool[CodePointCount];
        public readonly SortedDictionary<int, int> SimpleUpper = new();
        public readonly SortedDictionary<int, int> SimpleLower = new();
        public readonly SortedDictionary<int, int[]> FullUpper = new();   // 단순 대응과 다른 것만(조건 없는 줄)
        public readonly SortedDictionary<int, int[]> FullLower = new();
        public readonly bool[] Cased = new bool[CodePointCount];
        public readonly bool[] CaseIgnorable = new bool[CodePointCount];
        public readonly bool[] SoftDotted = new bool[CodePointCount];
        public readonly byte[] Script = new byte[CodePointCount];          // ScriptCodes 색인(0은 Zzzz)
        public readonly List<string> ScriptCodes = new();
        public readonly byte[] LetterDirection = new byte[CodePointCount]; // 글자(L*)의 강한 방향: 0 없음, 1 왼쪽부터, 2 오른쪽부터
        public bool[] ScriptRightToLeft = [];                              // ScriptCodes와 같은 순서
    }

    internal static IEnumerable<string[]> Records(string[] lines)
    {
        foreach (string raw in lines)
        {
            int comment = raw.IndexOf('#');
            string line = (comment >= 0 ? raw[..comment] : raw).Trim();
            if (line.Length != 0)
            {
                yield return line.Split(';').Select(field => field.Trim()).ToArray();
            }
        }
    }

    private static int Hex(string text)
    {
        int value = int.Parse(text, NumberStyles.HexNumber, CultureInfo.InvariantCulture);
        if (value < 0 || value >= CodePointCount)
        {
            throw new FormatException($"code point {text} out of range");
        }

        return value;
    }

    internal static (int First, int Last) Range(string text)
    {
        int dots = text.IndexOf("..", StringComparison.Ordinal);
        (int first, int last) = dots < 0 ? (Hex(text), Hex(text)) : (Hex(text[..dots]), Hex(text[(dots + 2)..]));
        if (first > last)
        {
            throw new FormatException($"code point range {text} is reversed");
        }

        return (first, last);
    }

    private static void ParseUnicodeData(string[] lines, Data data)
    {
        int? rangeFirst = null;
        foreach (string[] fields in Records(lines))
        {
            if (fields.Length < 15)
            {
                throw new FormatException("UnicodeData.txt: malformed line");
            }

            int code = Hex(fields[0]);
            int category = System.Array.IndexOf(Categories, fields[2]);
            if (category < 0)
            {
                throw new FormatException($"UnicodeData.txt: unknown General_Category {fields[2]}");
            }

            byte combining = byte.Parse(fields[3], CultureInfo.InvariantCulture);
            if (fields[1].EndsWith(", First>", StringComparison.Ordinal))
            {
                rangeFirst = code;
                continue;
            }

            int first = code;
            if (fields[1].EndsWith(", Last>", StringComparison.Ordinal))
            {
                first = rangeFirst ?? throw new FormatException("UnicodeData.txt: range Last without First");
                rangeFirst = null;
            }

            // Bidi_Class(필드 4)의 강한 방향이다(UAX #9 — L, R·AL).
            byte direction = fields[2][0] != 'L' ? NoDirection : fields[4] switch
            {
                "L" => LeftToRightLetter,
                "R" or "AL" => RightToLeftLetter,
                _ => NoDirection,
            };
            for (int point = first; point <= code; ++point)
            {
                data.Category[point] = (byte)category;
                data.CombiningClass[point] = combining;
                data.LetterDirection[point] = direction;
            }

            if (fields[5].Length != 0 && !fields[5].StartsWith('<'))
            {
                data.Decomposition[code] = CodePoints(fields[5]);
            }

            // 구간으로 적은 문자(한자 등)에는 대소문자 대응이 없다.
            if ((fields[12].Length != 0 || fields[13].Length != 0) && first != code)
            {
                throw new FormatException($"UnicodeData.txt: the range ending at U+{code:X4} has case mappings");
            }

            if (fields[12].Length != 0)
            {
                data.SimpleUpper.Add(code, Hex(fields[12]));
            }

            if (fields[13].Length != 0)
            {
                data.SimpleLower.Add(code, Hex(fields[13]));
            }
        }
    }

    private static void ParseNormalizationProps(string[] lines, Data data)
    {
        foreach (string[] fields in Records(lines))
        {
            (int first, int last) = Range(fields[0]);
            for (int point = first; point <= last; ++point)
            {
                switch (fields[1])
                {
                    case "Full_Composition_Exclusion":
                        data.FullCompositionExclusion[point] = true;
                        break;
                    case "NFC_QC":
                        data.NfcQuickCheck[point] = fields[2] switch
                        {
                            "N" => 1,
                            "M" => 2,
                            _ => throw new FormatException("NFC_QC: unknown value " + fields[2])
                        };
                        break;
                    case "NFD_QC":
                        data.NfdQuickCheck[point] = fields[2] == "N" ? (byte)1 : throw new FormatException("NFD_QC: unknown value " + fields[2]);
                        break;
                }
            }
        }
    }

    private static void ParseCaseFolding(string[] lines, Data data)
    {
        foreach (string[] fields in Records(lines))
        {
            if (fields[1] is "C" or "S")
            {
                data.SimpleFolding.Add(Hex(fields[0]), Hex(fields[2]));
            }
        }
    }

    // "구간 ; 속성" 줄에서 그 이진 속성을 읽는다. 한 줄도 없으면 이름이 틀렸거나 원본이 바뀐 것이다.
    private static void ParseBinaryProperty(string[] lines, string property, bool[] values)
    {
        bool found = false;
        foreach (string[] fields in Records(lines))
        {
            if (fields[1] != property)
            {
                continue;
            }

            found = true;
            (int first, int last) = Range(fields[0]);
            for (int point = first; point <= last; ++point)
            {
                values[point] = true;
            }
        }

        if (!found)
        {
            throw new FormatException($"the property {property} is not listed");
        }
    }

    // 전체 대소문자 대응이다. 줄은 "코드; 소문자; 제목; 대문자; (조건;)"이고 끝에 빈 field가 하나 있다.
    private static void ParseSpecialCasing(string[] lines, Data data)
    {
        var conditional = new List<string>();
        foreach (string[] fields in Records(lines))
        {
            if (fields.Length is not (5 or 6) || fields[^1].Length != 0)
            {
                throw new FormatException("SpecialCasing.txt: malformed line " + string.Join(';', fields));
            }

            if (fields.Length == 6)
            {
                conditional.Add(string.Join(';', fields.Take(5)));
                continue;
            }

            int code = Hex(fields[0]);
            AddFullMapping(code, CodePoints(fields[1]), data.SimpleLower, data.FullLower);
            AddFullMapping(code, CodePoints(fields[3]), data.SimpleUpper, data.FullUpper);
        }

        if (!conditional.Order(StringComparer.Ordinal).SequenceEqual(ConditionalCasings.Order(StringComparer.Ordinal)))
        {
            throw new FormatException("SpecialCasing.txt: the conditional mappings differ from the ones CaseMapping.cpp implements");
        }
    }

    private static void AddFullMapping(int code, int[] mapping, SortedDictionary<int, int> simple, SortedDictionary<int, int[]> full)
    {
        if (mapping.Length == 0)
        {
            throw new FormatException($"SpecialCasing.txt: U+{code:X4} has an empty unconditional mapping");
        }

        int single = simple.TryGetValue(code, out int mapped) ? mapped : code;
        if (mapping.Length != 1 || mapping[0] != single)
        {
            full.Add(code, mapping);
        }
    }

    private static int[] CodePoints(string text) =>
        text.Split(' ', StringSplitOptions.RemoveEmptyEntries).Select(Hex).ToArray();

    private static bool IsScriptCodeForm(string code) =>
        code.Length == ScriptCodeLength && code[0] is >= 'A' and <= 'Z' && code.Skip(1).All(letter => letter is >= 'a' and <= 'z');

    // Script 속성(UAX #24): Scripts.txt의 긴 이름을 PropertyValueAliases.txt `sc` 줄의 ISO 15924 code로 바꾼다.
    // 색인 0은 Zzzz(@missing 기본값 Unknown)이고 그 뒤는 code의 byte 순이다.
    private static void ParseScripts(string[] scriptLines, string[] aliasLines, Data data)
    {
        var codes = new Dictionary<string, string>(StringComparer.Ordinal);
        var shortCodes = new HashSet<string>(StringComparer.Ordinal);
        foreach (string[] fields in Records(aliasLines))
        {
            if (fields[0] != "sc")
            {
                continue;
            }

            // code는 ISO 15924 꼴(ASCII 대문자 하나와 소문자 셋)이어야 생성 표의 4 byte 간격과 byte 순 정렬이 맞는다.
            if (fields.Length < 3 || !IsScriptCodeForm(fields[1]))
            {
                throw new FormatException("PropertyValueAliases.txt: malformed sc line " + string.Join(';', fields));
            }

            if (!codes.TryAdd(fields[2], fields[1]) || !shortCodes.Add(fields[1]))
            {
                throw new FormatException("PropertyValueAliases.txt: duplicate sc line " + string.Join(';', fields));
            }
        }

        if (!codes.TryGetValue(UnknownScriptName, out string? unknown) || unknown != UnknownScriptCode)
        {
            throw new FormatException($"PropertyValueAliases.txt: {UnknownScriptName} must be sc {UnknownScriptCode}");
        }

        if (scriptLines.Count(line => line.TrimEnd('\r') == ScriptsMissingLine) != 1)
        {
            throw new FormatException("Scripts.txt: the @missing default must be one line '0000..10FFFF; Unknown'");
        }

        var ranges = new List<(int First, int Last, string Code)>();
        foreach (string[] fields in Records(scriptLines))
        {
            if (fields.Length != 2)
            {
                throw new FormatException("Scripts.txt: malformed line " + string.Join(';', fields));
            }

            if (!codes.TryGetValue(fields[1], out string? code))
            {
                throw new FormatException("Scripts.txt: unknown Script value " + fields[1]);
            }

            if (code == UnknownScriptCode)
            {
                throw new FormatException("Scripts.txt: Unknown must not be listed");
            }

            (int first, int last) = Range(fields[0]);
            ranges.Add((first, last, code));
        }

        data.ScriptCodes.Add(UnknownScriptCode);
        data.ScriptCodes.AddRange(ranges.Select(range => range.Code).Distinct().Order(StringComparer.Ordinal));
        if (data.ScriptCodes.Count > MaxScripts)
        {
            throw new FormatException($"Scripts.txt: more than {MaxScripts} Script values");
        }

        var index = data.ScriptCodes.Select((code, position) => (code, position))
            .ToDictionary(pair => pair.code, pair => (byte)pair.position, StringComparer.Ordinal);
        var assigned = new bool[CodePointCount];
        foreach ((int first, int last, string code) in ranges)
        {
            for (int point = first; point <= last; ++point)
            {
                if (assigned[point])
                {
                    throw new FormatException($"Scripts.txt: U+{point:X4} is listed twice");
                }

                assigned[point] = true;
                data.Script[point] = index[code];
            }
        }

        FindScriptDirections(data);
    }

    // 문자 체계의 방향이다: 강한 방향이 오른쪽부터인 글자가 든 문자 체계(ICU uscript_isRightToLeft와 같은 뜻). 한 문자 체계에 두
    // 방향의 글자가 섞이면 방향을 하나로 말할 수 없으므로 실패한다(지금 원본에는 없다).
    private static void FindScriptDirections(Data data)
    {
        var directions = new byte[data.ScriptCodes.Count];
        for (int point = 0; point < CodePointCount; ++point)
        {
            byte direction = data.LetterDirection[point];
            int script = data.Script[point];
            if (direction == NoDirection || data.ScriptCodes[script] is UnknownScriptCode or "Zyyy" or "Zinh")
            {
                continue;
            }

            if (directions[script] != NoDirection && directions[script] != direction)
            {
                throw new FormatException($"UnicodeData.txt: the letters of {data.ScriptCodes[script]} have both directions (U+{point:X4})");
            }

            directions[script] = direction;
        }

        data.ScriptRightToLeft = directions.Select(direction => direction == RightToLeftLetter).ToArray();
    }

    // Full_Composition_Exclusion = CompositionExclusions ∪ singleton 분해 ∪ 비시작 문자 분해여야 한다(UAX #15).
    private static void CheckCompositionExclusions(string[] lines, Data data)
    {
        var derived = new HashSet<int>();
        foreach (string[] fields in Records(lines))
        {
            (int first, int last) = Range(fields[0]);
            for (int point = first; point <= last; ++point)
            {
                derived.Add(point);
            }
        }

        foreach ((int code, int[] mapping) in data.Decomposition)
        {
            if (mapping.Length == 1 || data.CombiningClass[code] != 0 || data.CombiningClass[mapping[0]] != 0)
            {
                derived.Add(code);
            }
        }

        for (int point = 0; point < CodePointCount; ++point)
        {
            if (data.FullCompositionExclusion[point] != derived.Contains(point))
            {
                throw new FormatException($"Full_Composition_Exclusion disagrees with the derivation at U+{point:X4}");
            }
        }
    }

    private static int[] FullDecomposition(Data data, int code)
    {
        if (!data.Decomposition.TryGetValue(code, out int[]? mapping))
        {
            return [code];
        }

        return mapping.SelectMany(point => FullDecomposition(data, point)).ToArray();
    }

    private static string Emit(string version, IReadOnlyDictionary<string, string> hashes, Data data)
    {
        // 코드 포인트별 속성: (ccc, category, NFC_QC, NFD_QC, Default_Ignorable)의 고유 조합 표 + 2단계 색인.
        var records = new List<uint>();
        var recordIndex = new Dictionary<uint, ushort>();
        var blocks = new List<ushort[]>();
        var blockIndex = new Dictionary<string, ushort>(StringComparer.Ordinal);
        var stage1 = new ushort[CodePointCount >> BlockShift];
        for (int block = 0; block < stage1.Length; ++block)
        {
            var values = new ushort[BlockSize];
            for (int offset = 0; offset < BlockSize; ++offset)
            {
                int point = (block << BlockShift) | offset;
                uint record = (uint)data.CombiningClass[point] | ((uint)data.Category[point] << 8) |
                              ((uint)data.NfcQuickCheck[point] << 13) | ((uint)data.NfdQuickCheck[point] << 15) |
                              (data.DefaultIgnorable[point] ? 1u << 16 : 0u) | ((uint)data.Script[point] << ScriptShift) |
                              (data.Cased[point] ? 1u << CasedShift : 0u) | (data.CaseIgnorable[point] ? 1u << CaseIgnorableShift : 0u) |
                              (data.SoftDotted[point] ? 1u << SoftDottedShift : 0u);
                if (!recordIndex.TryGetValue(record, out ushort index))
                {
                    index = checked((ushort)records.Count);
                    records.Add(record);
                    recordIndex.Add(record, index);
                }

                values[offset] = index;
            }

            string key = string.Join(',', values);
            if (!blockIndex.TryGetValue(key, out ushort id))
            {
                id = checked((ushort)blocks.Count);
                blocks.Add(values);
                blockIndex.Add(key, id);
            }

            stage1[block] = id;
        }

        // 정규 분해(완전 분해, Hangul 제외): 코드 포인트 정렬 색인 + 펼친 배열.
        var decompositionKeys = data.Decomposition.Keys.Order().ToArray();
        var decompositionData = new List<int>();
        var decompositionEntries = new List<(int Code, int Offset, int Length)>();
        foreach (int code in decompositionKeys)
        {
            int[] full = FullDecomposition(data, code);
            decompositionEntries.Add((code, decompositionData.Count, full.Length));
            decompositionData.AddRange(full);
        }

        // 정규 합성 쌍: 1단계 두 문자 분해 중 Full_Composition_Exclusion이 아닌 것.
        var compositions = data.Decomposition.Where(pair => pair.Value.Length == 2 && !data.FullCompositionExclusion[pair.Key])
            .Select(pair => (Key: ((ulong)(uint)pair.Value[0] << 21) | (uint)pair.Value[1], Composite: pair.Key))
            .OrderBy(pair => pair.Key).ToArray();

        string[] foldingRanges = MappingRanges(data.SimpleFolding);
        string[] upperRanges = MappingRanges(data.SimpleUpper);
        string[] lowerRanges = MappingRanges(data.SimpleLower);

        int maximumExpansion = decompositionEntries.Count == 0 ? 1 : decompositionEntries.Max(entry => entry.Length);
        var text = new StringBuilder();
        void Line(string value = "") => text.Append(value).Append('\n');
        Line("// Generated file. Do not edit by hand: Rocks.ToolTests unicode-tables --root . --write");
        Line($"// Unicode {version}, generator version {GeneratorVersion}. Source SHA-256:");
        foreach ((string name, string hash) in hashes)
        {
            Line($"//   {name} {hash}");
        }

        Line("#pragma once");
        Line();
        Line("#include <Base/Types.h>");
        Line();
        Line("namespace rocks::detail::unicode {");
        Line();
        Line($"inline constexpr char UnicodeVersion[] = \"{version}\";");
        Line($"inline constexpr uint32 MaxDecompositionLength = {maximumExpansion};");
        Line();
        Line("// Code point property records: bits 0-7 combining class, 8-12 GeneralCategory,");
        Line("// 13-14 NFC_QC (0 Yes, 1 No, 2 Maybe), 15 NFD_QC (0 Yes, 1 No), 16 Default_Ignorable,");
        Line($"// {ScriptShift}-{ScriptShift + 7} Script (ScriptCodes index), {CasedShift} Cased, {CaseIgnorableShift} Case_Ignorable,");
        Line($"// {SoftDottedShift} Soft_Dotted.");
        Line("// clang-format off");
        EmitArray(text, "uint32", "PropertyRecords", records.Select(value => value.ToString(CultureInfo.InvariantCulture)), 8);
        Line($"// Stage-1 index: code point >> {BlockShift} -> block number.");
        EmitArray(text, "uint16", "PropertyStage1", stage1.Select(value => value.ToString(CultureInfo.InvariantCulture)), 16);
        Line($"// Property record number per block ({BlockSize} entries each).");
        Line($"// Entry o of block b = PropertyBlocks[b * {BlockSize} + o].");
        EmitArray(text, "uint16", "PropertyBlocks", blocks.SelectMany(block => block).Select(value => value.ToString(CultureInfo.InvariantCulture)), 16);
        Line("// Canonical decomposition index (by code point): { code point, DecompositionData offset, length }.");
        Line("// Hangul syllables are algorithmic.");
        Line("struct DecompositionEntry {");
        Line("    uint32 codePoint;");
        Line("    uint32 offset;");
        Line("    uint32 length;");
        Line("};");
        EmitArray(text, "DecompositionEntry", "DecompositionEntries",
            decompositionEntries.Select(entry => $"{{0x{entry.Code:X}, {entry.Offset}, {entry.Length}}}"), 3);
        EmitArray(text, "uint32", "DecompositionData", decompositionData.Select(value => $"0x{value:X}"), 8);
        Line("// Canonical composition pairs (by key): key = (first character << 21) | second character.");
        Line("struct CompositionEntry {");
        Line("    uint64 key;");
        Line("    uint32 composite;");
        Line("};");
        EmitArray(text, "CompositionEntry", "CompositionEntries",
            compositions.Select(entry => $"{{0x{entry.Key:X}ull, 0x{entry.Composite:X}}}"), 3);
        Line("// Simple case folding ranges: code points in first..last at stride intervals are shifted by delta.");
        Line("struct CaseRange {");
        Line("    uint32 first;");
        Line("    uint32 last;");
        Line("    uint32 stride;");
        Line("    int32 delta;");
        Line("};");
        EmitArray(text, "CaseRange", "FoldingRanges", foldingRanges, 3);
        Line("// Simple uppercase and lowercase mappings (UnicodeData.txt), in the same form.");
        EmitArray(text, "CaseRange", "UpperRanges", upperRanges, 3);
        EmitArray(text, "CaseRange", "LowerRanges", lowerRanges, 3);
        Line("// Full mappings without a condition (SpecialCasing.txt) that differ from the simple ones, by code");
        Line("// point: { code point, CaseSequences offset, length }.");
        Line("struct FullCaseEntry {");
        Line("    uint32 codePoint;");
        Line("    uint16 offset;");
        Line("    uint16 length;");
        Line("};");
        var sequences = new List<int>();
        EmitFullMappings(text, "FullUpperEntries", data.FullUpper, sequences);
        EmitFullMappings(text, "FullLowerEntries", data.FullLower, sequences);
        EmitArray(text, "uint32", "CaseSequences", sequences.Select(value => $"0x{value:X}"), 8);
        Line($"// Script values as ISO 15924 codes, {ScriptCodeLength} characters each: index 0 is {UnknownScriptCode} (Unknown),");
        Line("// the rest are in byte order.");
        Line("inline constexpr char ScriptCodes[] =");
        for (int at = 0; at < data.ScriptCodes.Count; at += ScriptCodesPerLine)
        {
            string chunk = string.Concat(data.ScriptCodes.Skip(at).Take(ScriptCodesPerLine));
            bool last = at + ScriptCodesPerLine >= data.ScriptCodes.Count;
            Line($"    \"{chunk}\"{(last ? ";" : "")}");
        }

        Line($"inline constexpr usize ScriptCodeCount = {data.ScriptCodes.Count};");
        Line($"inline constexpr usize ScriptCodeLength = {ScriptCodeLength};");
        Line("// Scripts whose letters run right to left (Bidi_Class R or AL): bit n of word n / 32 is ScriptCodes[n].");
        EmitArray(text, "uint32", "RightToLeftScripts",
            data.ScriptRightToLeft.Chunk(WordBits)
                .Select(chunk => $"0x{chunk.Select((set, bit) => set ? 1u << bit : 0u).Aggregate(0u, (word, value) => word | value):X8}u"), 8);
        Line($"inline constexpr uint32 ScriptShift = {ScriptShift};");
        Line($"inline constexpr uint32 ScriptMask = 0x{ScriptMask:X}u;");
        Line($"inline constexpr uint32 CasedShift = {CasedShift};");
        Line($"inline constexpr uint32 CaseIgnorableShift = {CaseIgnorableShift};");
        Line($"inline constexpr uint32 SoftDottedShift = {SoftDottedShift};");
        Line("// clang-format on");
        Line();
        Line("} // namespace rocks::detail::unicode");
        return text.ToString();
    }

    // 코드 포인트 하나를 하나로 바꾸는 대응의 구간 {first, last, stride, delta}다. 같은 차이로 stride 1 또는 2씩 이어지는 항목을 묶는다.
    private static string[] MappingRanges(SortedDictionary<int, int> mapping)
    {
        var ranges = new List<(int First, int Last, int Stride, int Delta)>();
        foreach ((int code, int mapped) in mapping)
        {
            int delta = mapped - code;
            if (ranges.Count != 0)
            {
                var last = ranges[^1];
                bool single = last.First == last.Last;
                int stride = single ? code - last.Last : last.Stride;
                if (last.Delta == delta && (stride is 1 or 2) && code - last.Last == stride)
                {
                    ranges[^1] = (last.First, code, stride, delta);
                    continue;
                }
            }

            ranges.Add((code, code, 1, delta));
        }

        return ranges.Select(range => $"{{0x{range.First:X}, 0x{range.Last:X}, {range.Stride}, {range.Delta}}}").ToArray();
    }

    // 전체 대응의 색인을 쓰고 글자는 sequences 뒤에 붙인다.
    private static void EmitFullMappings(StringBuilder text, string name, SortedDictionary<int, int[]> mappings, List<int> sequences)
    {
        var entries = new List<string>();
        foreach ((int code, int[] mapping) in mappings)
        {
            entries.Add($"{{0x{code:X}, {checked((ushort)sequences.Count)}, {mapping.Length}}}");
            sequences.AddRange(mapping);
        }

        EmitArray(text, "FullCaseEntry", name, entries, 3);
    }

    private static void EmitArray(StringBuilder text, string type, string name, IEnumerable<string> values, int perLine)
    {
        string[] items = values.ToArray();
        text.Append($"inline constexpr {type} {name}[] = {{\n");
        for (int index = 0; index < items.Length; index += perLine)
        {
            text.Append("    ").Append(string.Join(", ", items.Skip(index).Take(perLine))).Append(",\n");
        }

        text.Append("};\n");
        text.Append($"inline constexpr usize {name}Count = {items.Length};\n\n");
    }
}

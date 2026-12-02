using Rocks.Build.Cli;

namespace Rocks.Build.IntegrationTests;

// 메타 앞단 모드 선택과 shadow 대조다(Docs/Design/ReflectionHeaderParser.ko.md HP5).
internal static class MetadataFrontEndTests
{
    public static void Run()
    {
        // 모드: 없으면 기본, 세 값은 그대로, 모르는 값은 조용히 넘기지 않는다.
        Require(MetadataFrontEnds.Parse(null) == MetadataFrontEnds.Default && MetadataFrontEnds.Parse("") == MetadataFrontEnds.Default, "default front end");
        Require(MetadataFrontEnds.Parse("clang") == MetadataFrontEnd.Clang && MetadataFrontEnds.Parse("header") == MetadataFrontEnd.Header &&
            MetadataFrontEnds.Parse("shadow") == MetadataFrontEnd.Shadow, "front end names");
        // 빌드 기본은 새 앞단, 검증(test) 기본은 shadow다(HPD15). 값이 있으면 기본보다 앞선다.
        Require(MetadataFrontEnds.Default == MetadataFrontEnd.Header && MetadataFrontEnds.VerificationDefault == MetadataFrontEnd.Shadow, "defaults");
        Require(MetadataFrontEnds.Parse(null, MetadataFrontEnds.VerificationDefault) == MetadataFrontEnd.Shadow &&
            MetadataFrontEnds.Parse("header", MetadataFrontEnds.VerificationDefault) == MetadataFrontEnd.Header, "fallback");
        try
        {
            MetadataFrontEnds.Parse("Header");
            throw new InvalidOperationException("unknown front end accepted");
        }
        catch (InvalidOperationException error) when (error.Message.Contains(MetadataFrontEnds.Variable, StringComparison.Ordinal))
        {
        }

        // shadow 인자: 출력 네 곳만 바꾸고 계측·의존 기록·덤프·앞단 인자를 빼고 --frontend=header를 붙인다.
        List<string> shadow = MetadataFrontEnds.ShadowArguments(
            ["tool.dll", "--module", "M", "--output-root", "o", "--descriptor", "d", "--binding-schema", "b", "--identity-inventory", "i", "--phase-report", "p",
                "--dependency-record", "r", "--frontend-dump", "f", "--frontend=clang", "--input", "h"],
            "O", "D", "B", "I");
        Require(shadow.SequenceEqual(["tool.dll", "--module", "M", "--output-root", "O", "--descriptor", "D", "--binding-schema", "B", "--identity-inventory", "I",
            "--input", "h", "--frontend=header"]), "shadow arguments: " + string.Join(' ', shadow));

        // 대조: 같으면 null, 내용·한쪽에만 있는 파일·파일 쌍 차이는 첫 차이를 알린다.
        string root = Path.Combine(Path.GetTempPath(), "rocks-frontend-" + Guid.NewGuid().ToString("N"));
        try
        {
            string clang = Path.Combine(root, "clang");
            string header = Path.Combine(root, "header");
            Directory.CreateDirectory(Path.Combine(clang, "Public"));
            Directory.CreateDirectory(Path.Combine(header, "Public"));
            File.WriteAllText(Path.Combine(clang, "Public", "A.h"), "same");
            File.WriteAllText(Path.Combine(header, "Public", "A.h"), "same");
            File.WriteAllText(Path.Combine(root, "c.json"), "{}");
            File.WriteAllText(Path.Combine(root, "h.json"), "{}");
            (string, string)[] roots = [(clang, header)];
            (string, string)[] files = [(Path.Combine(root, "c.json"), Path.Combine(root, "h.json"))];
            Require(MetadataFrontEnds.FirstDifference(roots, files) is null, "identical outputs");
            File.WriteAllText(Path.Combine(header, "Public", "A.h"), "other");
            Require(MetadataFrontEnds.FirstDifference(roots, files)?.Contains("A.h differs", StringComparison.Ordinal) == true, "content difference");
            File.WriteAllText(Path.Combine(header, "Public", "A.h"), "same");
            File.WriteAllText(Path.Combine(clang, "Public", "B.h"), "only clang");
            Require(MetadataFrontEnds.FirstDifference(roots, files)?.Contains("no header front end counterpart", StringComparison.Ordinal) == true, "missing file");
            File.Delete(Path.Combine(clang, "Public", "B.h"));
            File.WriteAllText(Path.Combine(root, "h.json"), "{ }");
            Require(MetadataFrontEnds.FirstDifference(roots, files)?.Contains("c.json differs", StringComparison.Ordinal) == true, "file pair difference");
        }
        finally
        {
            Directory.Delete(root, true);
        }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}

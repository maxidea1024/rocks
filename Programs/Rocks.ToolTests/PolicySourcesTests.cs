using System.Text;
using Rocks.Tooling.Checks;

namespace Rocks.ToolTests;

// 정책 검사가 파일을 나눠 읽어도(PolicySources) 저마다 읽을 때와 같은 결과를 내는지 본다.
internal static class PolicySourcesTests
{
    private const string Module = "Core/Source/Runtime/Core/Private/";

    public static void Register(TestSuite suite)
    {
        // 프로세스에서 하나만 켤 수 있으므로 한 시험 안에서 차례로 본다.
        suite.Add("PolicySources.SharedReadsGiveTheSameFailures", () =>
        {
            using TemporaryDirectory temp = new();
            temp.Write(Module + "Plain.cpp", "#include <vector>\r\nstd::string a;\r\n// std::list\r\nint b = __builtin_ctz(4);\r\n");
            File.WriteAllBytes(temp.FilePath(Module + "Bom.cpp"), [0xEF, 0xBB, 0xBF, .. "#include <map>\n"u8]);
            File.WriteAllBytes(temp.FilePath(Module + "Wide.cpp"), [0xFF, 0xFE, .. Encoding.Unicode.GetBytes("std::set<int> a;\n")]);
            temp.Write("Core/Source/Runtime/Core/obj/Generated.cpp", "#include <vector>\n");
            temp.Write("Engine/Source/Runtime/Engine/Public/Engine/A.h", "#pragma once\n#include <deque>\nstatic int a = 1;\n");
            temp.Write("Programs/Tool/Main.cpp", "#ifdef _WIN32\n#endif\n");

            string expected = Failures(temp.Root);
            Verify.Contains("Plain.cpp:1", expected, "the input breaks the rules");
            Verify.Contains("Bom.cpp", expected, "a file with a UTF-8 mark is read");
            Verify.Contains("Wide.cpp", expected, "a UTF-16 file is read");
            Verify.That(!expected.Contains("Generated.cpp", StringComparison.Ordinal), "an output folder was scanned");
            using TemporaryDirectory other = new();
            other.Write(Module + "Other.cpp", "#include <list>\n");
            using (PolicySources.Share(temp.Root))
            {
                Verify.Equal(expected, Failures(temp.Root), "shared reads");
                // 기억하는 동안의 변경은 보이지 않고, 다른 루트는 기억하지 않는다.
                temp.Write(Module + "Plain.cpp", "int a;\n");
                Verify.Equal(expected, Failures(temp.Root), "a file is read once");
                Verify.Contains("Other.cpp", Failures(other.Root), "another root");
                other.Write(Module + "Other.cpp", "int a;\n");
                Verify.Equal("", Failures(other.Root), "another root is not remembered");
                Exception? second = null;
                try
                {
                    PolicySources.Share(other.Root).Dispose();
                }
                catch (InvalidOperationException error)
                {
                    second = error;
                }

                Verify.That(second is not null, "a second share was accepted");
            }

            Verify.That(!Failures(temp.Root).Contains("Plain.cpp", StringComparison.Ordinal), "contents outlived the share");
            File.WriteAllBytes(temp.FilePath(Module + "Broken.cpp"), [0x61, 0xFF, 0xFF, 0x0A]);
            Verify.That(RejectsBytes(temp.Root), "invalid UTF-8 was accepted");
            using (PolicySources.Share(temp.Root))
            {
                Verify.That(RejectsBytes(temp.Root), "invalid UTF-8 was accepted from shared bytes");
            }
        });
    }

    private static string Failures(string root) => string.Join('\n', PolicyChecks.Runtime(root).Concat(PolicyChecks.PlatformBoundary(root))
        .Concat(PolicyChecks.CompilerBuiltins(root)).Concat(PolicyChecks.PublicHeaderStaticStorage(root)));

    private static bool RejectsBytes(string root)
    {
        try
        {
            PolicyChecks.Runtime(root);
            return false;
        }
        catch (DecoderFallbackException)
        {
            return true;
        }
    }
}

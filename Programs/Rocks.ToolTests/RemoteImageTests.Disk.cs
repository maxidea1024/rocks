using System.Net;
using System.Net.Sockets;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

internal static partial class RemoteImageTests
{
    private const string DiskPath = "/asset?access=fixture-secret";

    private const string Tag = "W/\"image,revision-1\"";

    private const string Modified = "Mon, 01 Dec 2025 08:15:00 GMT";

    private const string Fresh = "Cache-Control: public, max-age=300\r\n";

    private const string Revalidate = "Cache-Control: no-cache\r\n";

    private sealed record DiskCase(string Name, string[] Pixels, int[] Requests);

    private static void RegisterDiskTests(TestSuite suite, Options options, IReadOnlyDictionary<string, string?> environment,
        string executable)
    {
        DiskCase[] cases =
        [
            new("fresh", ["rgba", "rgba"], [1, 1]),
            new("clear", ["rgba", "clear", "gray-alpha", "gray-alpha"], [1, 1, 2, 2]),
            new("etag-304", ["rgba", "rgba", "rgba"], [1, 2, 2]),
            new("etag-replaced", ["rgba", "gray-alpha", "gray-alpha"], [1, 2, 2]),
            new("mismatched-304", ["rgba", "gray-alpha", "gray-alpha"], [1, 3, 3]),
            new("deleted-while-validating", ["rgba", "gray-alpha", "gray-alpha"], [1, 3, 3]),
            new("modified-304", ["rgba", "rgba", "rgba"], [1, 2, 2]),
            new("no-store", ["rgba", "gray-alpha"], [1, 2]),
            new("private", ["rgba", "gray-alpha"], [1, 2]),
            new("set-cookie", ["rgba", "gray-alpha"], [1, 2]),
            new("corrupt-entry", ["rgba", "gray-alpha"], [1, 2]),
            new("missing-entry", ["rgba", "gray-alpha"], [1, 2]),
            new("orphan-304", ["failed"], []),
        ];
        foreach (var test in cases)
        {
            suite.Add("Native.RemoteImage.disk." + test.Name, () => RunDiskAsync(test, options, environment, executable));
        }
    }

    private static async Task RunDiskAsync(DiskCase test, Options options, IReadOnlyDictionary<string, string?> environment,
        string executable)
    {
        using TemporaryDirectory directory = new();
        if (test.Name == "clear")
        {
            directory.Write("unrelated.txt", "preserve me");
        }

        using var stop = new CancellationTokenSource(TimeSpan.FromSeconds(90));
        using var listener = new TcpListener(IPAddress.Loopback, 0);
        listener.Start();
        int port = ((IPEndPoint)listener.LocalEndpoint).Port;
        var server = new ImageServer(test.Name, directory.Root);
        Task serving = server.ServeAsync(listener, stop.Token);
        try
        {
            for (int pass = 0; pass < test.Pixels.Length; ++pass)
            {
                // 매번 새 프로세스에서 주소·디렉터리만 복원한다. 첫 서비스의 메모리 캐시가 남을 수 없다.
                var child = await ProcessRunner.RunAsync(new(executable,
                    ["--process-probe", "remote-image", "disk", $"http://127.0.0.1:{port}{DiskPath}", directory.Root, test.Pixels[pass]],
                    options.Root, environment, Timeout: TimeSpan.FromSeconds(25)), stop.Token);
                Verify.Equal(0, child.ExitCode, $"disk image {test.Name} pass {pass + 1}: {child.StdOut} {child.StdErr}");
                if (test.Requests.Length != 0)
                {
                    Verify.Equal(test.Requests[pass], server.Count(DiskPath), $"network requests after reader {pass + 1}");
                }

                if (pass == 0)
                {
                    InspectDiskEntries(directory, test.Name);
                }

                if (test.Pixels[pass] == "clear")
                {
                    Verify.Equal(0, Directory.GetFiles(directory.Root, "*.http", SearchOption.AllDirectories).Length,
                        "cleared persistent entries");
                    Verify.Equal("preserve me", File.ReadAllText(directory.FilePath("unrelated.txt")), "unrelated file");
                }
            }

            if (test.Name == "orphan-304")
            {
                Verify.That(server.Count(DiskPath) is 1 or 2, "unusable 304 must not loop");
            }
        }
        finally
        {
            await stop.CancelAsync();
            await serving;
        }
    }

    private static void InspectDiskEntries(TemporaryDirectory directory, string scenario)
    {
        string[] files = Directory.GetFiles(directory.Root, "*", SearchOption.AllDirectories);
        foreach (string path in files)
        {
            Verify.That(!path.Contains("fixture-secret", StringComparison.Ordinal), "URL query leaked into cache file name");
            if (scenario is "private" or "no-store" or "set-cookie")
            {
                byte[] stored = File.ReadAllBytes(path);
                Verify.That(stored.AsSpan().IndexOf(RgbaPng) < 0, "private response body persisted");
                Verify.That(stored.AsSpan().IndexOf("session=fixture-only"u8) < 0, "private cookie persisted");
            }
        }

        if (scenario is not ("corrupt-entry" or "missing-entry"))
        {
            return;
        }

        foreach (string path in PublishedEntries(directory.Root))
        {
            if (scenario == "corrupt-entry")
            {
                File.WriteAllBytes(path, [0x52, 0, 0x43]);
            }
            else
            {
                File.Delete(path);
            }
        }
    }

    private static string[] PublishedEntries(string directory)
    {
        string[] records = Directory.GetFiles(directory, "*.http", SearchOption.AllDirectories);
        Verify.That(records.Length != 0, "missing published representation under test");
        return records;
    }

    private static LoopbackReply DiskReply(string scenario, int ordinal, IReadOnlyDictionary<string, string> headers,
        string directory)
    {
        bool validating = ordinal == 2 && scenario is "etag-304" or "etag-replaced" or "modified-304"
            or "mismatched-304" or "deleted-while-validating";
        if (validating && scenario != "modified-304")
        {
            Verify.Equal(Tag, headers.GetValueOrDefault("If-None-Match"), "exact weak ETag, quotes and comma");
            // 두 validator를 함께 보내는 경우 서버는 ETag를 우선한다.
        }
        else
        {
            Verify.That(!headers.ContainsKey("If-None-Match"), "unexpected ETag validator");
        }

        if (validating && scenario == "modified-304")
        {
            Verify.Equal(Modified, headers.GetValueOrDefault("If-Modified-Since"), "Last-Modified fallback");
        }
        else if (!validating)
        {
            Verify.That(!headers.ContainsKey("If-Modified-Since"), "unexpected date validator");
        }

        if (scenario == "orphan-304")
        {
            return new("304 Not Modified", "image/png", [], Fresh);
        }

        if (validating && scenario != "etag-replaced")
        {
            if (scenario == "deleted-while-validating")
            {
                // 클라이언트가 저장본을 읽어 검증자를 보낸 뒤, 304를 보내기 직전에 본문을 없앤다.
                foreach (string path in PublishedEntries(directory))
                {
                    File.Delete(path);
                }
            }

            string validator = scenario switch
            {
                "modified-304" => $"Last-Modified: {Modified}\r\n",
                "mismatched-304" => "ETag: \"different-representation\"\r\n",
                _ => $"ETag: {Tag}\r\n"
            };
            return new("304 Not Modified", "image/png", [], Fresh + validator);
        }

        if (ordinal > 1)
        {
            return new("200 OK", "image/png", GrayAlphaPng, Fresh + "ETag: \"replacement\"\r\n");
        }

        string policy = scenario switch
        {
            "etag-304" or "etag-replaced" or "mismatched-304" or "deleted-while-validating" =>
                Revalidate + $"ETag: {Tag}\r\nLast-Modified: {Modified}\r\n",
            "modified-304" => Revalidate + $"Last-Modified: {Modified}\r\n",
            "clear" => Fresh + $"ETag: {Tag}\r\nLast-Modified: {Modified}\r\n",
            "no-store" => "Cache-Control: no-store, max-age=300\r\n",
            "private" => "Cache-Control: private, max-age=300\r\n",
            "set-cookie" => Fresh + "Set-Cookie: session=fixture-only\r\n",
            _ => Fresh
        };
        return new("200 OK", "image/png", RgbaPng, policy);
    }
}

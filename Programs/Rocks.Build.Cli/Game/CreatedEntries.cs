namespace Rocks.Build.Cli;

/// <summary>
/// 명령 하나가 만든 파일과 디렉터리다. 실패하면 <see cref="Remove"/>가 이것만 지운다. 그사이 다른 프로그램이 같은 자리에 넣은 파일과, 전부터 있던
/// 디렉터리는 남는다. 예: <c>var created = new CreatedEntries(); created.CreateDirectory(path); using var file = created.CreateFile(...);</c>
/// </summary>
internal sealed class CreatedEntries
{
    private readonly List<string> directories = [];

    private readonly List<string> files = [];

    /// <summary>없는 디렉터리를 위부터 만든다. 있던 것은 기록하지 않는다.</summary>
    public void CreateDirectory(string path)
    {
        string full = Path.GetFullPath(path);
        if (Directory.Exists(full))
        {
            return;
        }

        if (Path.GetDirectoryName(full) is string parent)
        {
            CreateDirectory(parent);
        }

        Directory.CreateDirectory(full);
        directories.Add(full);
    }

    /// <summary>새 파일을 연다. 이미 있으면 <see cref="IOException"/>이고 그 파일은 그대로다. 부르는 쪽이 닫는다.</summary>
    public FileStream CreateFile(string path)
    {
        var stream = new FileStream(path, FileMode.CreateNew, FileAccess.Write);
        files.Add(Path.GetFullPath(path));
        return stream;
    }

    /// <summary>
    /// 만든 것을 지운다. 디렉터리는 비었을 때만 지운다. 지우지 못한 것은 표준 오류에 알리고 이어 간다(부른 쪽의 처음 오류를 가리지 않는다).
    /// </summary>
    public void Remove()
    {
        foreach (string file in files)
        {
            Try(file, () =>
            {
                File.Delete(file);
                // 이 파일을 고치던 도구가 끊기면 AtomicFile의 임시 파일(<파일>.<32자리>.tmp)이 남을 수 있다.
                foreach (string temporary in Directory.EnumerateFiles(Path.GetDirectoryName(file)!, Path.GetFileName(file) + ".*.tmp"))
                {
                    File.Delete(temporary);
                }
            });
        }

        foreach (string directory in Enumerable.Reverse(directories))
        {
            Try(directory, () =>
            {
                if (Directory.Exists(directory) && !Directory.EnumerateFileSystemEntries(directory).Any())
                {
                    Directory.Delete(directory);
                }
            });
        }

        files.Clear();
        directories.Clear();
    }

    private static void Try(string path, Action remove)
    {
        try
        {
            remove();
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            Console.Error.WriteLine($"warning: {path} could not be removed after the failure: {error.Message}");
        }
    }
}

using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>
/// 지난 빌드 뒤에 바뀐 PCH의 헤더를 찾는다(Docs/Design/UnityBuildPch.ko.md 8.8절). PCH가 여는 헤더 하나가 바뀌면 그 PCH를 쓰는 컴파일이 모두 다시
/// 돈다. 널리 쓰는 헤더가 묶음마다 다른 것을 짓기 전에 알게 한다. PCH의 의존 기록만 읽으므로 비용은 PCH 몇 개의 헤더 해시다. 사용 예:
/// <code>
/// if (PchChanges.Describe(plan.Actions, inputs, root) is string notice) { Console.WriteLine(notice); }
/// </code>
/// </summary>
internal static class PchChanges
{
    private const int MaxNamed = 5;

    /// <summary>알릴 한 줄이다. 바뀐 헤더가 없거나 지난 기록이 없으면(첫 빌드) null이다. 읽지 못한 PCH는 건너뛴다.</summary>
    public static string? Describe(IReadOnlyList<NativeAction> actions, BuildInputs inputs, string root)
    {
        var headers = new SortedSet<string>(StringComparer.Ordinal);
        var changedPchs = new HashSet<string>(StringComparer.Ordinal);
        foreach (NativeAction pch in actions.Where(action => action.Kind == "Pch" && action.DependencyRecord is not null))
        {
            string[] changed = [.. (DependencyRecord.Read(pch.DependencyRecord!) ?? []).Where(entry => Changed(entry, inputs)).Select(entry => entry.Path)];
            if (changed.Length != 0)
            {
                changedPchs.Add(pch.Id);
                headers.UnionWith(changed);
            }
        }

        NativeAction[] compiles = [.. actions.Where(action => action.Kind == "Compile")];
        int users = compiles.Count(action => action.Dependencies.Any(changedPchs.Contains));
        if (users == 0)
        {
            return null;
        }

        IEnumerable<string> named = headers.Take(MaxNamed).Select(path =>
            DirectoryPath.IsAtOrUnder(path, root) ? Path.GetRelativePath(root, path).Replace('\\', '/') : path);
        return $"Precompiled headers changed since the last build: at least {users} of {compiles.Length} compile actions run again because of " +
            string.Join(", ", named) + (headers.Count > MaxNamed ? $" and {headers.Count - MaxNamed} more" : "");
    }

    private static bool Changed(DependencyEntry entry, BuildInputs inputs)
    {
        try
        {
            return !inputs.Exists(entry.Path) || inputs.Content(entry.Path) != entry.Hash;
        }
        catch (Exception error) when (error is FileNotFoundException or DirectoryNotFoundException)
        {
            return true;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            // 알림일 뿐이다. 읽지 못한 파일은 컴파일이 오류로 알린다.
            return false;
        }
    }
}

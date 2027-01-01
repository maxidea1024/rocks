using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>
/// 경로에서 작업 사본이 정하는 접두 둘을 고정 철자로 바꾼다(Docs/Design/BuildReuse 3.3.2절). 출력 폴더는 <c>&lt;O&gt;</c>, 작업 사본 루트는
/// <c>&lt;R&gt;</c>다. 같은 소스를 둔 두 작업 사본이 같은 이름과 같은 key를 얻는다. 툴체인·SDK처럼 두 접두 밖의 경로는 그대로 둔다.
/// </summary>
internal sealed class WorkspacePaths
{
    /// <summary>출력 폴더를 대신하는 철자다. 파일 이름에 쓸 수 없는 글자를 담아 실제 경로와 겹치지 않는다.</summary>
    public const string OutputToken = "<O>";

    /// <summary>작업 사본 루트를 대신하는 철자다.</summary>
    public const string RootToken = "<R>";

    private readonly (string Directory, string Token)[] prefixes;

    /// <param name="root">작업 사본 루트(절대 경로).</param>
    /// <param name="output">출력 폴더(절대 경로). 대개 루트 아래다.</param>
    public WorkspacePaths(string root, string output)
    {
        Root = Path.TrimEndingDirectorySeparator(DirectoryPath.Full(root));
        Output = Path.TrimEndingDirectorySeparator(DirectoryPath.Full(output));
        // 긴 접두를 먼저 본다. 출력 폴더가 루트 아래면 <O>가 이긴다.
        prefixes = [.. new[] { (Output, OutputToken), (Root, RootToken) }.OrderByDescending(value => value.Item1.Length)];
    }

    /// <summary>작업 사본 루트다(끝 구분자 없음, 드라이브 루트는 예외).</summary>
    public string Root { get; }

    /// <summary>출력 폴더다(끝 구분자 없음).</summary>
    public string Output { get; }

    /// <summary>
    /// 글 안의 접두를 모두 바꾼다. 접두 바로 뒤가 구분자이거나 글의 끝, 또는 경로 이름을 끝내는 글자(<c>=</c>·<c>;</c>·따옴표 등)일 때만 바꾼다(<c>C:\work\rocks2</c>는
    /// <c>C:\work\rocks</c>가 아니다). 접두가 경로의 가운데이면 바꾸지 않는다.
    /// </summary>
    /// <returns>바꿀 것이 없으면 받은 글 그대로다.</returns>
    public string Normalize(string text)
    {
        System.Text.StringBuilder? result = null;
        int copied = 0;
        for (int index = 0; index < text.Length; ++index)
        {
            if (!StartsPath(text, index))
            {
                continue;
            }

            foreach ((string directory, string token) in prefixes)
            {
                if (Matches(text, index, directory))
                {
                    result ??= new System.Text.StringBuilder(text.Length);
                    result.Append(text, copied, index - copied).Append(token);
                    // 드라이브 루트(C:\)는 구분자까지가 접두다. 뒤에 구분자를 남겨 다른 루트와 같은 철자로 만든다.
                    int length = EndsWithSeparator(directory) ? directory.Length - 1 : directory.Length;
                    copied = index + length;
                    index = copied - 1;
                    break;
                }
            }
        }

        return result is null ? text : result.Append(text, copied, text.Length - copied).ToString();
    }

    /// <summary><see cref="Normalize"/>가 바꾼 글을 이 작업 사본의 경로로 되돌린다.</summary>
    public string Localize(string text) => text.Contains('<', StringComparison.Ordinal)
        ? text.Replace(OutputToken, Output, StringComparison.Ordinal).Replace(RootToken, EndsWithSeparator(Root) ? Root[..^1] : Root, StringComparison.Ordinal) : text;

    /// <summary>바꿨다가 되돌리면 같은 글이 되는가다. 글이 <c>&lt;R&gt;</c>를 그대로 담고 있으면 거짓이다.</summary>
    public bool RoundTrips(string text) => Localize(Normalize(text)) == text;

    /// <summary>경로 하나의 고정 이름이다. 구분자를 <c>/</c>로 맞춘다.</summary>
    public string Key(string path) => OperatingSystem.IsWindows() ? Normalize(path).Replace('\\', '/') : Normalize(path);

    /// <summary>루트 아래 경로면 루트 기준 상대 경로, 아니면 받은 경로다.</summary>
    public string Relative(string path)
    {
        string prefix = EndsWithSeparator(Root) ? Root : Root + Path.DirectorySeparatorChar;
        return path.Length > prefix.Length && Matches(path, 0, Root) ? path[prefix.Length..] : path;
    }

    // 경로가 시작할 수 있는 자리인가. "/I"·"-I"처럼 인자 접두가 글자로 끝나도 그 바로 뒤의 절대 경로는 시작이다.
    private static bool StartsPath(string text, int index) =>
        index == 0 || !IsPathCharacter(text[index - 1]) ||
        (OperatingSystem.IsWindows() ? index + 1 < text.Length && text[index + 1] == ':' : index == 2 && text[0] == '-');

    private static bool EndsWithSeparator(string directory) => directory.EndsWith(Path.DirectorySeparatorChar);

    private static bool IsSeparator(char value) => value == '/' || (OperatingSystem.IsWindows() && value == '\\');

    private static bool IsPathCharacter(char value) => char.IsLetterOrDigit(value) || value is '_' or '-' or '.' || IsSeparator(value);

    private static bool Matches(string text, int index, string directory)
    {
        if (index + directory.Length > text.Length)
        {
            return false;
        }

        for (int offset = 0; offset < directory.Length; ++offset)
        {
            char left = text[index + offset];
            char right = directory[offset];
            if (left != right && !(IsSeparator(left) && IsSeparator(right)) &&
                (OperatingSystem.IsLinux() || char.ToUpperInvariant(left) != char.ToUpperInvariant(right)))
            {
                return false;
            }
        }

        int end = index + directory.Length;
        return EndsWithSeparator(directory) || end == text.Length || IsSeparator(text[end]) || text[end] is '=' or ';' or ',' or '"' or '\'' or ':' or '(' or '\r' or '\n';
    }
}

namespace Rocks.Build;

/// <summary>시험이 저장소의 정해진 지점에서 다른 프로세스·스레드의 일을 끼워 넣거나 오류를 낸다. 제품에서는 모두 null이다.</summary>
internal sealed class CompileStoreHooks
{
    /// <summary>blob을 읽으려고 연 뒤다(정리가 그 사이에 지울 수 있다).</summary>
    public Action<string>? BlobOpened { get; init; }

    /// <summary>blob을 모두 넣고 항목을 쓰기 전이다.</summary>
    public Action<string>? EntryReady { get; init; }

    /// <summary>파일 작업 전에 부른다. IO 오류를 흉내 내려면 던진다.</summary>
    public Action<string>? Access { get; init; }
}

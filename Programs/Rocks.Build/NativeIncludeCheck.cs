namespace Rocks.Build;

/// <summary>native 증분 판정에서 include 결과를 확인하는 방식이다(Docs/Design/BuildReuse 10.6절 — 환경 변수 <c>ROCKS_INCLUDE_CHECK</c>).</summary>
public enum NativeIncludeCheck
{
    /// <summary>include 디렉터리의 헤더 이름 목록이 같아야 다시 쓴다. 새 판정은 계산하지 않는다.</summary>
    Off,

    /// <summary><see cref="Off"/>로 정하고 새 판정과 견준다(기본).</summary>
    Shadow,

    /// <summary>include 결과를 바꿀 수 있는 파일이 새로 생기지 않았으면 다시 쓴다.</summary>
    On
}

namespace Rocks.Build;

/// <summary>공유 컴파일 결과 저장소를 쓰는 방식이다(Docs/Design/BuildReuse 3장 — 환경 변수 <c>ROCKS_COMPILE_STORE</c>).</summary>
public enum CompileStoreMode
{
    /// <summary>쓰지 않는다.</summary>
    Off,

    /// <summary>받기만 하고 넣지 않는다.</summary>
    Read,

    /// <summary>받고 넣는다.</summary>
    On,

    /// <summary>받을 것이 있어도 컴파일하고 결과를 견준다. 다르면 알린다. 넣기도 한다.</summary>
    Verify
}

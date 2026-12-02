namespace Rocks.MetaCompiler;

/// <summary>리플렉션 헤더 파서가 찾은 리플렉션 타입의 종류다(표지 <c>ROCKS_CLASS</c>·<c>ROCKS_STRUCT</c>·<c>ROCKS_ENUM</c>·<c>ROCKS_INTERFACE</c>).</summary>
internal enum ParsedTypeKind
{
    /// <summary><c>ROCKS_CLASS</c> — Object 파생 클래스.</summary>
    Class,

    /// <summary><c>ROCKS_STRUCT</c> — 리플렉션 struct.</summary>
    Struct,

    /// <summary><c>ROCKS_ENUM</c> — 리플렉션 enum.</summary>
    Enum,

    /// <summary><c>ROCKS_INTERFACE</c> — 리플렉션 interface(Docs/Design/InterfaceReflection.ko.md IR-D1).</summary>
    Interface
}

namespace Rocks.MetaCompiler;

/// <summary>
/// 전처리 뒤 살아 있는 토큰 하나다(<see cref="HeaderPreprocessor"/>). <see cref="EditorDataBlock"/>·<see cref="EditorBlock"/>은 가장 안쪽의 인식한 조건 블록이
/// <c>#if ROCKS_WITH_EDITOR_DATA</c>·<c>#if ROCKS_WITH_EDITOR</c>의 첫 가지인가다(EditorOnly 배치 규칙 RMC2502·2706의 입력).
/// </summary>
internal readonly record struct ActiveToken(CppToken Token, bool EditorDataBlock, bool EditorBlock);

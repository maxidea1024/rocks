namespace Rocks.MetaCompiler;

/// <summary><c>ROCKS_SETTER(name, field)</c>·<c>ROCKS_GETTER(name, field)</c> 하나다(<see cref="Line"/>은 표지 줄).</summary>
internal sealed record ParsedAccessor(bool Setter, string Name, string Field, int Line, string Access, bool EditorDataBlock);

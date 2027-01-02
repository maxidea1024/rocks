#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/WorldEditing/MakePrefab.h>
#include <Localization/Text.h>

namespace rocks {

class Allocator;

} // namespace rocks

namespace rocks::editor {

// prefab을 만들지 못한 까닭을 사용자에게 알리는 글이다. 까닭이 된 Actor를 알면 그 이름을 넣는다.
// 에셋이 이미 만들어졌으면 그것이 남는다는 줄을 덧붙인다.
//
// 사용 예:
//   const CommandResult made = commands.MakePrefab(header, assets, request, &failure);
//   if (!made.IsSuccess()) { ShowError(MakePrefabFailureText(allocator, world, made, failure)); }
Text MakePrefabFailureText(Allocator& allocator, World& world, const CommandResult& result,
                           const MakePrefabFailure& failure) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

#pragma once

#include "OutlinerActions.h"

#include <EditorBackend/WorldEditing/EditorWorldSource.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>

namespace rocks::editor {

// 보는 World(source)의 Outliner 동작 대상이다(Docs/Design/RocksStrata 36.3절
// 17 — Outliner와 배치 메뉴 공용). 열린 레벨이 없으면 IsValid가 거짓이다(동작은 Rejected·
// UnknownDocument). allocator는 명령 값(이름 글)을 담고, 새 Actor는 source의 Level에 둔다.
inline OutlinerEditTarget MakeOutlinerLevelTarget(Allocator& allocator,
                                                  EditorWorldSource& source) noexcept {
    WorldDocument* document = source.Document();
    return OutlinerEditTarget{.allocator = &allocator,
                              .world = source.GetWorld(),
                              .document = document,
                              .commands = document != nullptr ? &source.Commands() : nullptr,
                              .structure =
                                  document != nullptr ? &source.StructureCommands() : nullptr,
                              .level = source.Level()};
}

} // namespace rocks::editor

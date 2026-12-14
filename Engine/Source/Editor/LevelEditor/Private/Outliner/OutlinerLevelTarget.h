#pragma once

#include "OutlinerActions.h"

#include <EditorBackend/WorldEditing/EditorLevelSession.h>

namespace rocks::editor {

// 셸 레벨 세션의 Outliner 동작 대상이다(Docs/Design/RocksStrata/36-PlacementAndMenus.ko.md 36.3절
// 17 — Outliner와 배치 메뉴 공용). 열린 레벨이 없으면 IsValid가 거짓이다(동작은 Rejected·
// UnknownDocument). allocator는 명령 값(이름 글)을 담고, 새 Actor는 세션의 편집 레벨에 둔다.
inline OutlinerEditTarget MakeOutlinerLevelTarget(Allocator& allocator,
                                                  EditorLevelSession& session) noexcept {
    WorldDocument* document = session.Document();
    return OutlinerEditTarget{.allocator = &allocator,
                              .world = session.GetWorld(),
                              .document = document,
                              .commands = document != nullptr ? &session.Commands() : nullptr,
                              .structure =
                                  document != nullptr ? &session.StructureCommands() : nullptr,
                              .level = session.Level()};
}

} // namespace rocks::editor

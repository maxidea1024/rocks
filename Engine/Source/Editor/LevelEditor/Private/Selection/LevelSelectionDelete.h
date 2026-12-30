#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::editor {

class EditorWorldSource;
class ShellTryoutState;

// source에서 고른 것을 지울 수 있는지다. 열린 World가 없거나 Tryout 중이면 거짓이다. 레벨
// viewport와 Modes 패널의 Delete가 함께 쓴다(Docs/Design/RocksStrata/51-EditorModes.ko.md STD336).
// 지우는 것은 LevelDeletion이다.
bool CanDeleteLevelSelection(Allocator& allocator, EditorWorldSource& source,
                             const ShellTryoutState* tryout) noexcept;

} // namespace rocks::editor

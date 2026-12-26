#pragma once

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks {

class NamePool;

} // namespace rocks

// 메시 편집기가 소켓에 주는 이름이다(Docs/Design/MeshEditor 16.5절 4·5, 17.7절 2). 정적 메시와 스킨
// 메시의 소켓 편집이 함께 쓴다.
namespace rocks::editor {

// 그 이름을 쓰는 소켓이 있는지다.
using SocketNameUsed = Delegate<bool(Name)>;

// 소켓 고치기가 실패했을 때의 알림 글이다.
Text SocketEditFailedText() noexcept;

// 소켓을 클립보드에 쓰지 못했을 때의 알림 글이다.
Text SocketCopyFailedText() noexcept;

// base 뒤에 separator와 0부터의 번호를 붙여 비어 있는 첫 이름을 찾는다. tryBase면 base부터 본다(빈
// 이름이 되는 base는 건너뛴다).
// usedCount는 쓰는 이름 수의 상한이다. 오류: 이름 풀·할당의 오류.
//
// 사용 예:
//   auto name = FindFreeSocketName(allocator, names, "handSocket", "_", true, sockets.Size(),
//   used);
Result<Name> FindFreeSocketName(Allocator& allocator, NamePool& names, StringView base,
                                StringView separator, bool tryBase, usize usedCount,
                                const SocketNameUsed& used) noexcept;

// 앞뒤 빈칸을 뗀 text를 소켓 이름으로 쓸 수 있는지다. 아니면 error에 까닭을 준다. used는 고치는
// 소켓을 뺀 나머지를 본다. names가 null이면 겹침을 보지 않는다.
bool ValidateSocketName(Allocator& allocator, NamePool* names, StringView text,
                        const SocketNameUsed& used, Text& error) noexcept;

} // namespace rocks::editor

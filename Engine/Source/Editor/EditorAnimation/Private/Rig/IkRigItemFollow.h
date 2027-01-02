#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>

namespace rocks::editor {

struct IkRigItem;
class IkRigSnapshot;

// 에셋이 바뀐 뒤 이름으로 쥔 것을 다시 잇는 규칙이다(Docs/Design/IkRig 6.6절). 고른 것과 Hierarchy
// 행의 번호가 함께 쓴다.

// 목록이 before에서 after로 바뀌었을 때 name이 지금 가진 이름이다. 수가 같고 같은 자리의 이름만
// 바뀌었으면 새 이름, 그대로 있으면 name, 없어졌으면 빈 이름이다.
//
// 사용 예:
//   chain = FollowIkRigName(chain, oldChains.View(), snapshot.chains.View());
//   if (chain.IsNone()) { ... 없어졌다 ... }
Name FollowIkRigName(Name name, Span<const Name> before, Span<const Name> after) noexcept;

// item의 이름을 지금의 것으로 바꾸고, 아직 있는지를 준다. goals는 앞서 읽은 목표의 이름들이다. 본은
// 메시의 것이라 언제나 있다고 본다.
bool FollowIkRigItem(IkRigItem& item, Span<const Name> goals,
                     const IkRigSnapshot& snapshot) noexcept;

} // namespace rocks::editor

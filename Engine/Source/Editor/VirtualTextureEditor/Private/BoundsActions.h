#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>

#include "BoundsAction.h"
#include "BoundsActionOutcome.h"

namespace rocks {

class EditorPackageSet;
class World;

} // namespace rocks

namespace rocks::editor {

class TransactionHistory;

// action을 components 모두에 실행 취소 한 단계로 한다(Docs/Design/VirtualTexture 9.1.1절). 옮길
// 것이 서로 부모와 자식이면 부모부터 한다. 까닭이 있어 할 수 없는 것은 건너뛰고 나머지에는 한다.
// 하나라도 실패하면 모두 되돌린다. World 객체를 빌리지 않은 UI 콜백에서 부른다.
//
// 사용 예:
//   const auto outcome = RunBoundsAction(world, history, packages, BoundsAction::SetVolumeBounds,
//                                        volumes);
//   const Text message = BoundsActionMessage(BoundsAction::SetVolumeBounds, outcome);
//   if (message.IsValid()) { ... 알림을 띄운다 ... }
//
// 스레드: 편집 World의 게임 스레드 전용이다.
BoundsActionOutcome RunBoundsAction(World& world, TransactionHistory& history,
                                    EditorPackageSet& packages, BoundsAction action,
                                    Span<const ObjectHandle> components) noexcept;

// 사용자에게 알릴 글이다. 모두 했고 알릴 것이 없으면 무효 Text다.
Text BoundsActionMessage(BoundsAction action, const BoundsActionOutcome& outcome) noexcept;

// 버튼의 글과 툴팁이다.
Text BoundsActionName(BoundsAction action) noexcept;
Text BoundsActionToolTip(BoundsAction action) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

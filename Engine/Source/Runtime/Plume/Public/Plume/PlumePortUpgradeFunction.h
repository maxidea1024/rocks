#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumePortCallUpgrade.h>

namespace rocks {

// 노드의 포트 함수 판 from이 서술 판보다 낮을 때 부르는 갱신이다(Docs/Design/Plume/09-DataPorts/
// 09.7-Pu8aPortFoundation.ko.md 9.7.4절, UE UpgradeFunctionCall). 바뀐 핀 이름을 edit.renames에
// 더하고 specifier를 고친다. 반환 false = 그 판에서는 갱신할 수 없음(노드는 그대로·진단). 오류:
// OutOfMemory. 상태 없이 같은 입력에 같은 결과를 내야 한다.
using PlumePortUpgradeFunction = Result<bool> (*)(StringView function, uint32 from,
                                                  PlumePortCallUpgrade& edit) noexcept;

} // namespace rocks

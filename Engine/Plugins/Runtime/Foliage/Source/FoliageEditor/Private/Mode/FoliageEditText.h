#pragma once

#include "../Tools/FoliageEditNotice.h"
#include "FoliageQuestion.h"

#include <Base/Types.h>
#include <Localization/Text.h>

namespace rocks {

// 알림의 문구다.
Text FoliageEditNoticeText(const FoliageEditNotice& notice) noexcept;

// 하지 못했음을 알리는 것인지다. 거짓이면 진행이나 결과를 알릴 뿐이다.
bool IsFoliageEditFailure(FoliageEditNoticeKind kind) noexcept;

// Tryout 동안 패널에 보이는 까닭이다.
Text FoliageTryoutBlockText() noexcept;

// count그루를 채울지 묻는 창이다.
FoliageQuestion FoliageFillQuestion(uint64 count) noexcept;

// 놓인 식생 count그루를 함께 지우며 타입을 뺄지 묻는 창이다.
FoliageQuestion FoliageRemoveQuestion(uint64 count) noexcept;

} // namespace rocks

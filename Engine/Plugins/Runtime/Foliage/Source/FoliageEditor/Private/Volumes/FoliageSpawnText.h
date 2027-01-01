#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageVolumeBlock.h"

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks {

struct FoliageSpawnProgress;
struct FoliageSpawnReport;

// 볼륨을 다시 뿌리는 동안과 그 뒤에 보일 글이다(Docs/Design/Foliage 13.9절).

// 도는 동안의 제목과, 지금 하는 일이다.
Text FoliageSpawnTitleText() noexcept;
Text FoliageSpawnStageText(const FoliageSpawnProgress& progress) noexcept;

// count그루를 되돌릴 수 없게 바꿀지 묻는다.
Text FoliageSpawnQuestionText(usize count) noexcept;

// 끝났을 때의 글과 그 아래의 작은 글이다. asset은 report.problem의 이름이고 모르면 비었다. 더 할
// 말이 없으면 작은 글은 비었다.
Text FoliageSpawnEndText(const FoliageSpawnReport& report, StringView asset) noexcept;
Text FoliageSpawnEndDetail(const FoliageSpawnReport& report) noexcept;

// 단추가 꺼진 까닭이다. None이면 비었다.
Text FoliageVolumeBlockText(FoliageVolumeBlock block) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Text/StringView.h>
#include <TerrainEditor/Grass/TerrainGrassOutdated.h>

namespace rocks {

// 만들지 못한 component를 한 번에 알리는 줄 수다. 메뉴의 로그와 terrain-grass 명령이 함께 쓴다.
inline constexpr usize MaxGrassReportLines = 16;

// 까닭을 문장 뒤에 붙일 영어로 준다(로그와 명령줄용). 예: "its terrain is hidden".
StringView TerrainGrassOutdatedText(TerrainGrassOutdated::Reason reason) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

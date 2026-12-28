#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

class StringBuilderBase;

// 칠 layer의 이름을 저장 창에 처음 채울 파일 이름으로 out에 잇는다(Docs/Design/Terrain 8.10.6절
// TN8e4). 파일 이름에 쓸 수 없는 글자(`< > : " / \ | ? *`와 제어 문자)는 `_`로 바꾼다. 확장자는
// 붙이지 않는다. 오류: 할당 실패 OutOfMemory.
//
// 사용 예:
//   StringBuilder<128> name(allocator);
//   auto made = AppendTerrainLayerFileName("Snow/Ice", name);   // Snow_Ice
Result<void> AppendTerrainLayerFileName(StringView layer, StringBuilderBase& out) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

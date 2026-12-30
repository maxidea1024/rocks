#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Text/StringView.h>

namespace rocks {

class ContentHasher;

// 스크립트 brush의 상태 해시(Docs/Design/Terrain 18.7절)에 값 하나를 넣는다. 저장하는 해시이므로
// 플랫폼과 상관없이 같은 byte 순서다. 글은 길이를 앞에 넣어 이웃한 글과 섞이지 않는다.
//
// 사용 예:
//   ContentHasher hasher;
//   AddTerrainBrushHash(hasher, brush.CodeVersion());
//   AddTerrainBrushHash(hasher, StringView("Rock"));
void AddTerrainBrushHash(ContentHasher& hasher, uint64 value) noexcept;
void AddTerrainBrushHash(ContentHasher& hasher, double value) noexcept;
void AddTerrainBrushHash(ContentHasher& hasher, const Guid& value) noexcept;
void AddTerrainBrushHash(ContentHasher& hasher, StringView value) noexcept;
void AddTerrainBrushHash(ContentHasher& hasher, const ContentHash& value) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

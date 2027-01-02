#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks {
struct MaterialMaskData;
} // namespace rocks

namespace rocks::editor {

// 물리 재질 마스크를 색 그림으로 바꾼다(Docs/Design/MeshEditor 21.3절 4). 텍셀마다 B, G, R, A 네
// byte이고 위 행부터 빈틈없이 잇는다. 여덟 색은 그 색이고, 그 밖의 텍셀은 어두운 회색(선형
// 0.05)이다. out의 앞 내용은 버린다. 오류: 할당 실패. 계약: mask는 ValidateMaterialMaskCells를
// 통과한 값이다. 한 변이 8192인 마스크는 256 MiB를 쓴다.
//
// 사용 예:
//   Array<uint8> pixels(allocator);
//   if (MakeMaterialMaskImage(mask, pixels)) {
//       auto texture = scene.AddTexture({.width = mask.width, .height = mask.height},
//       pixels.View());
//   }
Result<void> MakeMaterialMaskImage(const MaterialMaskData& mask, Array<uint8>& out) noexcept;

} // namespace rocks::editor

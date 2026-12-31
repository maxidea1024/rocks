#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

// 굽는 중의 미리보기 그림이 차지할 수 있는 byte다(CVar render.lightmap_preview.max_mib). CPU 그림과
// 텍스처가 저마다 이만큼까지 쓴다. 게임 스레드에서 부른다.
//
// 사용 예(굽기 세션):
//   desc.maximumBytes = MaximumLightmapPreviewBytes();
//   auto begun = registry->BeginPreview(Move(desc));   // 넘으면 CapacityExceeded
ROCKS_WORLDINTEGRATION_API uint64 MaximumLightmapPreviewBytes() noexcept;

#endif

} // namespace rocks

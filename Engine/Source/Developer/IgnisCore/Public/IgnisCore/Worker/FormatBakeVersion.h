#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <IgnisCore/Backend/BakeBackendKind.h>

namespace rocks::ignis {

// 구운 값을 정하는 코드의 판을 적은 글자다(Docs/Design/Ignis 14.16.4절): 백엔드와 그 판, 후처리의
// 판, denoiser의 신원. 게시가 LevelLightingData::backendVersion에 적고, 최신인지 확인할 때 worker가
// 알려 준 것과 견준다.
//
// 예: FormatBakeVersion(allocator, BakeBackendKind::Cpu, 6, "none") → "cpu 6, post 1, none"
//
// 실패: OutOfMemory.
ROCKS_IGNISCORE_API Result<String> FormatBakeVersion(Allocator& allocator, BakeBackendKind backend,
                                                     uint32 backendVersion,
                                                     StringView denoiser) noexcept;

} // namespace rocks::ignis

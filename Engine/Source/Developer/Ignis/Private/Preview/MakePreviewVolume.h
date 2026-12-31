#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <StaticLightingWorld/Preview/LightmapPreviewVolume.h>

namespace rocks::ignis {

struct BakedVolume;

} // namespace rocks::ignis

namespace rocks::bake_preview {

// 볼륨을 Level로 나누지 않고 모든 벽돌을 담은 바탕 하나로 만든다(Docs/Design/Ignis 14.20.4절).
//
// 실패: OutOfMemory.
ROCKS_IGNIS_API Result<SharedPtr<const LightmapPreviewVolume>>
MakePreviewVolume(const ignis::BakedVolume& baked) noexcept;

} // namespace rocks::bake_preview

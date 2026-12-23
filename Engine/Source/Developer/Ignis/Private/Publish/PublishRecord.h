#pragma once

#include "SavedLightmapTexture.h"

#include <Core/Containers/Array.h>
#include <Object/AssetId.h>

namespace rocks::bake_publish {

// data(LevelLightingData)의 소유 기록이다. 원본 파일이 없는 생성 기록이고 출력은 자료 자신과
// textures다(Docs/Design/AssetSystem 5.4절). 실패: CapacityExceeded(텍스처가 너무 많음),
// OutOfMemory.
Result<Array<uint8>> WriteLightingRecord(AssetId data,
                                         Span<const SavedLightmapTexture> textures) noexcept;

// data가 소유한 텍스처 texture의 참조 기록이다. 실패: OutOfMemory.
Result<Array<uint8>> WriteTextureRecord(AssetId texture, AssetId data) noexcept;

} // namespace rocks::bake_publish

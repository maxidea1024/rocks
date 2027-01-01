#pragma once

#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Object/AssetId.h>
#include <PlantGraph/Nodes/PlantExportSettings.h>
#include <PlantGraphTools/Export/PlantExportDraft.h>

// 내보낼 내용의 지문이다(Docs/Design/Foliage 19.5절).
namespace rocks::plant {

// draft로 만들 에셋의 내용을 정하는 값의 해시다. 같으면 다시 쓸 필요가 없다. 0이 아니다.
//
// settings: 내용을 바꾸는 것만 넣는다. 폴더, 이름, 이미 있을 때의 일은 넣지 않는다.
// leafMeshes: PlantFoliage::meshes의 에셋이다. 부품이 없으면 비어도 된다.
//
// 스레드: 아무 스레드에서나 부른다.
ROCKS_PLANTGRAPHTOOLS_API ContentHash
FingerprintPlantExport(const PlantExportSettings& settings, const PlantExportDraft& draft,
                       Span<const AssetId> leafMeshes) noexcept;

// 충돌만의 해시다. 캡슐이 없으면 0이다.
ROCKS_PLANTGRAPHTOOLS_API ContentHash
FingerprintPlantCapsules(const PlantExportDraft& draft) noexcept;

} // namespace rocks::plant

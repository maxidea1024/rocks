#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Ignis/LightBakePreviewObject.h>
#include <IgnisCore/Atlas/LightmapAtlasPlacement.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>
#include <StaticLightingWorld/Preview/LightmapPreviewDesc.h>

namespace rocks {

struct BakeExtractResult;

namespace ignis {

struct BakePreviewTile;

} // namespace ignis

} // namespace rocks

namespace rocks::bake_preview {

// 굽는 중의 미리보기에서 할당과 tile의 자리다(Docs/Design/Ignis 14.20.7절). 굽는 동안 바뀌지
// 않으므로 만든 뒤에는 여러 스레드가 읽어도 된다.
struct BakePreviewLayout {
    ROCKS_IGNIS_API BakePreviewLayout() noexcept;

    // tile이 가리키는 라이트맵 단위의 번호다(units). 단위의 자리와 맞지 않으면 BakeNoIndex다.
    uint32 FindUnit(const ignis::BakePreviewTile& tile) const noexcept;

    // 할당마다 atlas 안의 자리다.
    Array<ignis::LightmapAtlasPlacement> placements;
    // 라이트맵 단위다. 초벌이 끝나려면 하나도 빠지지 않아야 한다.
    Array<ignis::BakeWorkUnit> units;
    // 할당마다 units에서 첫 단위의 번호다.
    Array<uint32> firstUnits;
    // 굽는 물체다. 키 순서이고 LOD는 하나로 합쳤다.
    Array<LightBakePreviewObject> objects;
};

// extracted의 할당을 최종과 같은 규칙으로 atlas에 놓고, 등록부에 줄 desc와 자리를 만든다.
// desc.maximumBytes는 채우지 않는다.
//
// 실패: InvalidArgument(결과를 게시할 Level이 없는 할당), OutOfMemory, CapacityExceeded. 실패하면
// 두 출력의 내용은 정해지지 않는다.
Result<void> LayOutBakePreview(const BakeExtractResult& extracted, LightmapPreviewDesc& desc,
                               BakePreviewLayout& layout) noexcept;

} // namespace rocks::bake_preview

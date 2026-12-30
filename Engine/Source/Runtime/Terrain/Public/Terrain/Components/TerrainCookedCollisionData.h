#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/TerrainAllocator.h>
#include <World/Physics/CookedShape.h>

namespace rocks {

// 쿠킹한 지형 충돌 component 하나다(Docs/Design/Terrain 9.7.4절). TerrainTools의 쿠커가 레벨의
// componentData 행으로 쓰고 TerrainCollisionComponent::ReadCookedLevelData가 읽는다. Release는 실행
// 중에 heightfield를 만들 수 없으므로 물리 형상을 쿠킹해 싣는다. 높이와 칸 재질은 형상을 풀지 않고
// 답하는 질의(높이, 물리 재질)가 읽는다.
//
// 사용 예:
//   Array<uint8> bytes(allocator);
//   if (auto written = cooked.TryWrite(bytes); !written) { ... }
//   auto read = TerrainCookedCollisionData::TryRead(bytes.View());
struct ROCKS_TERRAIN_API TerrainCookedCollisionData {
    // 이 코드가 쓰고 읽는 판이다. 형식, 높이 압축, 만드는 규칙을 바꾸면 올린다(쿠킹
    // 키에 든다).
    static constexpr uint16 Version = 2;

    // 우세 layer(componentLayerInfos, dominantLayers, simpleDominantLayers)와 머티리얼 출력의
    // 번호(outputMaterials, outputNumbers, simpleOutputNumbers)는 비어 있고 mapHash는 0이다. 칸
    // 재질을 정한 뒤에는 게임이 읽지 않는다.
    TerrainCollisionData values{TerrainAllocator()};
    // values의 heightfield(TerrainCollisionShapes)를 쿠킹한 형상이다. 단순 형상을 따로 두지 않으면
    // simpleShape는 null이다.
    SharedPtr<CookedShape> complexShape;
    SharedPtr<CookedShape> simpleShape;

    // out 끝에 덧붙인다. 같은 값은 같은 byte다. 오류: values가 Validate를 어김, 우세 layer나 번호가
    // 남아 있음, 형상이 없거나 빔, 형상 수가 values와 다름 InvalidArgument(out은 그대로), 형상이 4
    // GiB를 넘음 CapacityExceeded, 할당 실패.
    Result<void> TryWrite(Array<uint8>& out) const noexcept;

    // bytes 전체를 읽는다. 구조와 값의 범위를 본다. 형상 byte의 해시와 형식은 물리가 body를 만들 때
    // 본다. 오류: 마커가 다름, 잘림, 남는 byte, Validate를 어기는 값 CorruptData, 새 판
    // Unsupported, 할당 실패.
    static Result<TerrainCookedCollisionData> TryRead(Span<const uint8> bytes) noexcept;
};

} // namespace rocks

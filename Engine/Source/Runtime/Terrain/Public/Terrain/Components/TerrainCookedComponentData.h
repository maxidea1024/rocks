#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 쿠킹한 지형 component 하나의 렌더 데이터다(Docs/Design/Terrain 9.7.3절). TerrainTools의 쿠커가
// 레벨의 componentData 행으로 쓰고 TerrainComponent::ReadCookedLevelData가 읽는다. 텍스처는
// TerrainTextureCodec으로 압축한 byte이고, component가 혼자 쓴다(이웃과 나누지 않는다).
//
// 사용 예:
//   Array<uint8> bytes(allocator);
//   if (auto written = cooked.TryWrite(bytes); !written) { ... }
//   auto read = TerrainCookedComponentData::TryRead(bytes.View());
struct ROCKS_TERRAIN_API TerrainCookedComponentData {
    // 이 코드가 쓰고 읽는 판이다. 형식이나 만드는 규칙을 바꾸면 올린다(쿠킹 키에 든다).
    static constexpr uint16 Version = 2;

    // component의 크기다(읽을 때 component의 값과 맞춰 본다).
    int32 componentSizeQuads = 0;
    int32 subsectionSizeQuads = 0;
    int32 numSubsections = 0;
    // TerrainHeightmapSlot의 같은 이름 값이다(2.4절 규칙 7과 8, 3.10.3절).
    Box<double> localBox{};
    Array<float> mipToMipMaxDeltas{TerrainAllocator()};
    Array<Vec2> heightBlocks{TerrainAllocator()};
    // 압축한 heightmap이다.
    Array<uint8> heightmap{TerrainAllocator()};
    // 압축한 weightmap들이다. 번호는 TerrainWeightmapAllocation::textureIndex다.
    Array<Array<uint8>> weightmaps{TerrainAllocator()};
    // 누른 grass map이다(TerrainGrassMapFormat::TryPack — 6.8.2절). grass가 없으면 비어 있다.
    Array<uint8> grassMap{TerrainAllocator()};

    // out 끝에 덧붙인다. 같은 값은 같은 byte다. 오류: 할당 실패, 배열 하나가 4 GiB를 넘음
    // CapacityExceeded.
    Result<void> TryWrite(Array<uint8>& out) const noexcept;

    // bytes 전체를 읽는다. 여기서는 형식만 본다. 크기와 텍스처가 component와 맞는지는 부르는 쪽이
    // 본다. 오류: 마커가 다름, 잘림, 남는 byte, 유한하지 않은 값, 뒤집힌 상자 CorruptData, 새 판
    // Unsupported, 할당 실패.
    static Result<TerrainCookedComponentData> TryRead(Span<const uint8> bytes) noexcept;
};

} // namespace rocks

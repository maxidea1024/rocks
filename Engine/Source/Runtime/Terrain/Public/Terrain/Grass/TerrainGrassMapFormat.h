#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Terrain/Grass/TerrainGrassMap.h>

namespace rocks {

// grass map의 byte 형식이다(Docs/Design/Terrain 6.8.2절). 편집 소스 bulk(TerrainEditDataFormat 판
// 4)가 이 byte를 담고, 쿠킹한 component 데이터가 누른 byte를 담는다. 모두 little-endian이고 마커
// "TNGM"·판 번호로 시작한다. 같은 map은 늘 같은 byte다.
//
// 사용 예:
//   Array<uint8> bytes(allocator);
//   if (auto written = TerrainGrassMapFormat::TryWrite(*map, bytes); !written) { ... }
//   auto read = TerrainGrassMapFormat::TryRead(bytes.View());
struct ROCKS_TERRAIN_API TerrainGrassMapFormat {
    static constexpr uint16 Version = 1;
    // 누른 형식의 판이다. 누르는 방법을 바꾸면 올린다(쿠킹 키에 든다).
    static constexpr uint16 PackedVersion = 1;

    // map을 output 끝에 덧붙인다. 오류: 크기 0인 map은 InvalidArgument(쓰기 전), 할당 실패는
    // OutOfMemory(output은 실패 전까지 쓴 byte를 가질 수 있다)다.
    static Result<void> TryWrite(const TerrainGrassMap& map, Array<uint8>& output) noexcept;

    // bytes 전체를 map 하나로 읽는다. 오류: 마커 다름, 잘림, 남는 byte, 허용 밖 component 크기,
    // 모르는 마커 bit, 잘못되거나 순서가 어긋나거나 겹친 이름, 모두 0인 평면, 구멍 없는 구멍
    // 평면은 CorruptData다. 이 코드보다 새 판은 Unsupported, 할당 실패는 OutOfMemory다.
    static Result<SharedPtr<const TerrainGrassMap>> TryRead(Span<const uint8> bytes) noexcept;

    // map을 무손실로 눌러 output 끝에 덧붙인다. 높이는 이웃에서 예측한 차이로 바꾼 뒤 누른다. 같은
    // map은 늘 같은 byte다. 오류는 TryWrite와 같다. 비어 있는 map은 InvalidArgument다: 쿠킹은 빈
    // map을 적지 않는다.
    static Result<void> TryPack(const TerrainGrassMap& map, Array<uint8>& output) noexcept;

    // TryPack이 쓴 byte 전체를 읽는다. 오류는 TryRead와 같고, 압축 byte의 손상은 CorruptData다.
    static Result<SharedPtr<const TerrainGrassMap>> TryUnpack(Span<const uint8> bytes) noexcept;
};

} // namespace rocks

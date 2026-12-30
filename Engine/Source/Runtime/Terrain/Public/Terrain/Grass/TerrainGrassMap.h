#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Terrain/Grass/TerrainGrassPlane.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// component 하나의 grass map이다(Docs/Design/Terrain 6.8.2절 — UE FLandscapeComponentGrassData):
// 지형 머티리얼이 grass 이름마다 낸 weight와, WPO까지 더한 높이를 정점마다 갖는다. 배치 계산
// (TerrainGrassPlacement)이 읽는다.
//
// 상태는 셋이다. 포인터가 없으면 아직 만들지 않은 것이고, IsEmpty()면 만들었지만 grass가 없는
// 것이고, 아니면 평면이 있다. 모두 0인 평면은 담지 않는다.
//
// 만든 뒤 바뀌지 않으므로 여러 스레드가 잠금 없이 읽는다.
//
// 사용 예:
//   Array<TerrainGrassPlane> planes(TerrainAllocator());
//   ... planes에 이름과 weight를 채운다 ...
//   auto map = TerrainGrassMap::TryCreate(63, Move(heights), Move(planes), holeWeights);
//   if (map && !map.Value()->IsEmpty()) { ... }
class ROCKS_TERRAIN_API TerrainGrassMap {
public:
    // grass 이름의 최대 byte 수다(UE FName 길이 상한과 같다).
    static constexpr usize MaxNameBytes = 1023;

    // 크기 0인 빈 map이다. SharedPtr가 만들 때 쓴다: 직접 만들지 말고 TryCreate를 쓴다.
    TerrainGrassMap() noexcept = default;

    // 평면을 담아 만든다. heights와 평면마다의 weights는 정점 수만큼이어야 한다. holeWeights는
    // 구멍 layer의 weight이고, 구멍 layer가 없으면 빈 span이다. 모두 0인 평면은 버리고, 남은
    // 평면은 key 순서로 둔다. 남은 평면이 없으면 높이와 구멍도 버린다.
    //
    // 오류: 허용 밖 component 크기, 어긋난 길이, None이거나 너무 길거나 잘못된 UTF-8인 이름은
    // InvalidArgument, 겹치는 이름은 AlreadyExists, 할당 실패는 OutOfMemory다.
    static Result<SharedPtr<const TerrainGrassMap>>
    TryCreate(int32 componentSizeQuads, Array<uint16>&& heights, Array<TerrainGrassPlane>&& planes,
              Span<const uint8> holeWeights) noexcept;

    // 만들었지만 grass가 없는 map이다(머티리얼에 grass 출력이 없을 때).
    static Result<SharedPtr<const TerrainGrassMap>>
    TryCreateEmpty(int32 componentSizeQuads) noexcept;

    int32 ComponentSizeQuads() const noexcept {
        return componentSizeQuads_;
    }

    bool IsEmpty() const noexcept {
        return planes_.IsEmpty();
    }

    // 정점마다의 16 bit 높이다(TerrainHeightCodec). 비었으면 빈 span이다.
    Span<const uint16> Heights() const noexcept {
        return heights_.View();
    }

    // key 순서의 평면이다.
    Span<const TerrainGrassPlane> Planes() const noexcept {
        return planes_.View();
    }

    // 이름의 평면이다. 없으면 nullptr다.
    // 예: const TerrainGrassPlane* meadow = map->FindPlane(TryMakeNameKey("Meadow").Value());
    const TerrainGrassPlane* FindPlane(NameKey key) const noexcept;

    bool HasHoles() const noexcept {
        return !holes_.IsEmpty();
    }

    // 칸(quad)이 구멍인지다: 칸 왼쪽 위 정점의 구멍 weight가 TerrainHoleWeightThreshold보다 크다
    // (충돌과 같은 규칙). 범위 밖은 거짓이다.
    bool IsHole(int32 quadX, int32 quadY) const noexcept;

    // 칸마다 1 bit인 구멍 평면이다(행 우선, 낮은 bit부터). 구멍이 없으면 빈 span이다.
    Span<const uint8> HoleBits() const noexcept {
        return holes_.View();
    }

    // 배열이 쓰는 byte 수다.
    usize MemoryBytes() const noexcept;

    // component 크기의 구멍 평면 byte 수다.
    static constexpr usize HoleByteCount(int32 componentSizeQuads) noexcept {
        const usize side = static_cast<usize>(componentSizeQuads);
        return (side * side + 7) / 8;
    }

private:
    friend struct TerrainGrassMapFormat;

    int32 componentSizeQuads_ = 0;
    Array<uint16> heights_{TerrainAllocator()};
    Array<TerrainGrassPlane> planes_{TerrainAllocator()};
    Array<uint8> holes_{TerrainAllocator()};
};

// 두 key의 정해진 순서다(hash, 번호). grass map의 평면 순서이다.
constexpr bool TerrainGrassKeyLess(NameKey left, NameKey right) noexcept {
    return left.hash != right.hash ? left.hash < right.hash : left.number < right.number;
}

} // namespace rocks

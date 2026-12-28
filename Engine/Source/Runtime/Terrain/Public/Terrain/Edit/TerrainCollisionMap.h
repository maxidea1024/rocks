#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 지형 머티리얼이 component의 충돌을 바꾸는 값이다(Docs/Design/Terrain 4.7절 — UE의
// FLandscapePhysicalMaterial 결과와 bBakeMaterialPositionOffsetIntoCollision): 정점마다의 물리
// 머티리얼 번호와, World Position Offset이 표면을 옮긴 높이다. grass map과 같은 그림에서 나와 함께
// 저장하고(TerrainStoredGrassMap), 충돌 만들기(TerrainCollisionBuild)가 읽는다.
//
// 높이는 옮긴 뒤의 값이 아니라 차이다. 지형을 깎는 동안에도 새 높이에 더한 값이 거의 맞는다.
//
// 만든 뒤 바뀌지 않는다. 에디터 데이터 빌드에만 있다: 게임은 구운 충돌만 읽는다.
//
// 사용 예:
//   auto offsets = TerrainCollisionMap::HeightOffsets(drawn.View(), merged.View());
//   if (!offsets) { return offsets.Error(); }
//   auto map = TerrainCollisionMap::TryCreate(63, Move(offsets.Value()), Move(numbers),
//                                             Move(materials));
//   if (map && map.Value()) { stored.collision = Move(map.Value()); }
class ROCKS_TERRAIN_API TerrainCollisionMap {
public:
    // 크기 0인 빈 map이다. SharedPtr가 만들 때 쓴다: 직접 만들지 말고 TryCreate를 쓴다.
    TerrainCollisionMap() noexcept = default;

    // 정점마다 moved − base다(heightmap 단위). int16에 들어가지 않는 차이는 끝 값으로 자른다(지형
    // local로 ±256 단위다). 오류: 길이가 다름 InvalidArgument, 할당 실패.
    static Result<Array<int16>> HeightOffsets(Span<const uint16> moved,
                                              Span<const uint16> base) noexcept;

    // 값을 담아 만든다. heightOffsets와 materialNumbers는 정점 수만큼이거나 비어 있다. 번호는
    // 0(없음)이거나 materials의 자리 + 1이고, 번호가 있으면 materials도 있다. 빈 id는 지형의 기본
    // 재질이다. 모두 0인 차이는 버린다. 모두 0인 번호는 버리지 않는다: 물리 머티리얼을 정하는
    // 머티리얼은 칠 layer의 물리 머티리얼을 쓰지 않는다. 남는 값이 없으면 null이다.
    //
    // 오류: 허용 밖 component 크기, 어긋난 길이, 범위 밖 번호, TerrainCollisionMaxOutputMaterials를
    // 넘는 목록, 둘 가운데 하나만 있는 번호와 목록은 InvalidArgument, 할당 실패는 OutOfMemory다.
    static Result<SharedPtr<const TerrainCollisionMap>>
    TryCreate(int32 componentSizeQuads, Array<int16>&& heightOffsets,
              Array<uint8>&& materialNumbers, Array<AssetId>&& materials) noexcept;

    int32 ComponentSizeQuads() const noexcept {
        return componentSizeQuads_;
    }

    // 정점마다 더할 높이다(행 우선, heightmap 단위). 옮긴 것이 없으면 빈 span이다.
    Span<const int16> HeightOffsets() const noexcept {
        return heightOffsets_.View();
    }

    // 정점마다 materials의 자리 + 1이다(0은 없음). 물리 머티리얼 출력이 없으면 빈 span이다.
    Span<const uint8> MaterialNumbers() const noexcept {
        return materialNumbers_.View();
    }

    // 머티리얼의 출력 번호 순서의 물리 머티리얼이다.
    Span<const AssetId> Materials() const noexcept {
        return materials_.View();
    }

    // 모든 값의 해시다(0이 아니다). 저장하지 않고 만들 때 계산한다.
    const ContentHash& Hash() const noexcept {
        return hash_;
    }

private:
    int32 componentSizeQuads_ = 0;
    Array<int16> heightOffsets_{TerrainAllocator()};
    Array<uint8> materialNumbers_{TerrainAllocator()};
    Array<AssetId> materials_{TerrainAllocator()};
    ContentHash hash_{};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

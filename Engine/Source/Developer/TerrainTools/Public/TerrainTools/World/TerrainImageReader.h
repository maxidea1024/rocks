#pragma once

#include <Base/Compiler.h>
#include <TerrainTools/Files/TerrainSampleImage.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Math/Rect.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class World;

// World에 놓인 지형의 높이와 weight를 정점 사각형마다 한 장으로 읽는다(Docs/Design/Terrain 8.9.8절,
// 9.8.6절). 지형은 한 번만 연다. 파일 여럿으로 나눠 내보낼 때 쓴다. 지형 전체를 한 장으로 읽는
// 데는 ReadTerrainLayerHeights와 ReadTerrainMergedHeights가 짧다.
//
// 사용 예:
//   auto reader = TerrainImageReader::Open(world, terrainGuid, nullptr);   // 병합한 값
//   TerrainHeightImage image;
//   if (reader && reader.Value().ReadHeights(tile.rect, image)) { ... }
//
// 수명: 게임 스레드에서 한 함수 안에서만 쥔다. 사는 동안 지형을 고치거나 World를 Tick하지
// 않는다(TerrainWorldEdit의 규칙). 이동만 된다.
class ROCKS_TERRAINTOOLS_API TerrainImageReader final {
public:
    TerrainImageReader(TerrainImageReader&& other) noexcept;
    TerrainImageReader& operator=(TerrainImageReader&& other) noexcept;
    ~TerrainImageReader();

    TerrainImageReader(const TerrainImageReader&) = delete;
    TerrainImageReader& operator=(const TerrainImageReader&) = delete;

    // layerGuid의 edit layer 하나를 읽는다. 보임, alpha, 다른 layer는 보지 않는다. null이면 모든
    // edit layer를 병합한 값이고, 마지막 병합의 결과다. 오류:
    // - 지형이나 주인, layer가 없거나 지형에 component가 없으면 NotFound
    // - 편집 소스를 여는 TerrainWorldEdit::Open의 오류(Error 로그)
    // - 할당 실패 OutOfMemory
    static Result<TerrainImageReader> Open(World& world, const Guid& terrainGuid,
                                           const Guid* layerGuid) noexcept;

    // 모든 component를 덮는 정점 사각형이다(지형 정점 좌표, max는 들지 않는다).
    const IntRect& Extent() const noexcept;

    // vertices의 높이를 image에 담는다. component가 없는 정점은 가장 가까운 component의 끝 값이다.
    // 그 component가 vertices 밖에 있어도 된다. 오류(image는 빈다): 빈 사각형과 Extent를 벗어난
    // 사각형 InvalidArgument, 한 변이 TerrainFileSize의 상한보다 길면 CapacityExceeded(Error 로그),
    // 할당 실패 OutOfMemory.
    Result<void> ReadHeights(const IntRect& vertices, TerrainHeightImage& image) noexcept;

    // vertices의 칠 layer weight를 image에 담는다. component가 없는 정점은 0이다. 오류는
    // ReadHeights와 같고, null layerInfo도 InvalidArgument다.
    Result<void> ReadWeights(const AssetId& layerInfo, const IntRect& vertices,
                             TerrainWeightImage& image) noexcept;

private:
    struct State;

    explicit TerrainImageReader(UniquePtr<State>&& state) noexcept;

    UniquePtr<State> state_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

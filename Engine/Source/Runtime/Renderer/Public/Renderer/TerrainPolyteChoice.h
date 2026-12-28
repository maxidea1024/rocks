#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>

namespace rocks::render {

class PolyteRowSource;
class RenderScene;

// 지형 묶음마다 heightmap과 Polyte 메시 가운데 어느 쪽으로 그릴지 정한다(Docs/Design/Terrain
// 16.6절). view와 무관한 조건만 본다. 그 view가 Polyte를 그리는가는 부르는 쪽이 usesPolyte로 준다.
//
// 한 묶음의 메시 행은 RenderInstancePolyteOnly이고, 그 묶음의 지형 행은 모두
// TerrainRenderDesc::polyteInstance로 그 메시를 가리킨다. 같은 usesPolyte로 두 목록을 거르면 묶음은
// 늘 한 번만 그려진다.
//
// 사용 예:
//   (void)choice.Update(scene, PolyteRowSource(scene, gpuScene, meshes, polyte), true);
//   choice.FilterInstances(scene, usesPolyte, visibleRows);
//   choice.FilterTerrain(usesPolyte, visibleTerrain);
//
// 스레드: 렌더러 lane 전용이다.
class ROCKS_RENDERER_API TerrainPolyteChoice {
public:
    explicit TerrainPolyteChoice(Allocator& allocator) noexcept;

    // 프레임마다 한 번, 메시 page와 섹션 상태와 GPU Scene을 갱신한 뒤에 부른다. enabled가 거짓이면
    // 모든 묶음이 heightmap이다. 오류: 할당 실패(모든 묶음이 heightmap이 된다).
    Result<void> Update(const RenderScene& scene, const PolyteRowSource& source,
                        bool enabled) noexcept;

    // 지운 장면의 기록을 버린다.
    void RemoveScene(RenderSceneId scene) noexcept;

    // Polyte를 그리는 view에서 이 메시 행을 그리는가다. RenderInstancePolyteOnly 행에만 묻는다.
    bool DrawsInstance(uint32 sceneRow) const noexcept;

    // Polyte를 그리는 view에서 이 지형 행을 메시가 대신 그리는가다.
    bool ReplacesTerrain(uint32 terrainRow) const noexcept {
        return terrainRow < replaced_.Size() && replaced_[terrainRow];
    }

    // rows에서 그리지 않을 RenderInstancePolyteOnly 행을 뺀다. 나머지의 순서는 그대로다.
    void FilterInstances(const RenderScene& scene, bool usesPolyte,
                         Array<uint32>& rows) const noexcept;

    // rows에서 메시가 대신 그리는 지형 행을 뺀다. 나머지의 순서는 그대로다.
    void FilterTerrain(bool usesPolyte, Array<uint32>& rows) const noexcept;

private:
    struct Member {
        uint32 sceneRow = 0;
        uint32 terrainRow = 0;
    };

    struct PlainReport {
        RenderSceneId scene;
        uint32 count = 0;
    };

    Result<void> ReportPlainInstances(RenderSceneId scene, uint32 count) noexcept;

    Array<Member> members_;
    // 그릴 수 있는 메시 행이다(오름차순).
    Array<uint32> drawn_;
    // 지형 행마다다.
    Array<bool> replaced_;
    // 장면마다 마지막으로 본, RenderInstancePolyteOnly가 아닌 메시를 가리키는 지형 행 수다.
    Array<PlainReport> reports_;
};

} // namespace rocks::render

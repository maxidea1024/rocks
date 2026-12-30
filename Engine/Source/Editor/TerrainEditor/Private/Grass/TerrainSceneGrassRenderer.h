#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainEditor/Grass/TerrainGrassMapRenderer.h>

namespace rocks {

class RenderTerrainScene;
class TerrainGrassSceneDriver;

// World의 렌더 장면으로 grass map을 그린다(Docs/Design/Terrain 6.8.2절 "그리는 쪽", Renderer 55.7절
// TNR10). 렌더 장면이 이미 가진 component의 머티리얼과 텍스처를 그대로 쓰므로 따로 준비하는 것이
// 없다. 하나를 여러 World에 쓴다.
//
// 사용 예(모듈):
//   TerrainShellSceneDriver driver(shell.Extensions());
//   TerrainSceneGrassRenderer renderer(driver);
//   service.SetGrassRenderer(&renderer);
//
// 수명: driver를 빌린다. 요청한 World는 요청을 받거나 버릴 때까지 산다.
class TerrainSceneGrassRenderer final : public TerrainGrassMapRenderer {
public:
    explicit TerrainSceneGrassRenderer(TerrainGrassSceneDriver& driver) noexcept;

    bool IsAvailable(const World& world) const noexcept override;
    uint64 LoadingCount(const World& world) const noexcept override;
    bool IsPostponed(const World& world) const noexcept override;
    Result<uint64> Begin(World& world, const TerrainGrassMapRequest& request) noexcept override;
    void Cancel(uint64 ticket) noexcept override;
    bool Take(World& world, TerrainGrassMapResult& out) noexcept override;
    void Wait(World& world) noexcept override;

private:
    struct Entry {
        World* world = nullptr;
        // 요청한 렌더 연결의 번호다. 연결이 바뀌면 그 요청의 결과는 오지 않는다.
        uint64 connection = 0;
        // 장면이 준 번호다. 0이면 장면에 넣지 않고 끝난 요청이다.
        uint32 request = 0;
        bool isDone = false;
        TerrainGrassMapResult result;
    };

    // world의 장면이 지금 그 연결의 것이면 준다. 아니면 null이다.
    static RenderTerrainScene* SceneOf(const World& world, uint64 connection) noexcept;
    // 장면이 끝낸 world의 결과를 entries_로 옮긴다.
    void Collect(World& world) noexcept;

    TerrainGrassSceneDriver& driver_;
    Array<Entry> entries_{TerrainAllocator()};
    uint64 nextTicket_ = 1;
    // 마지막으로 남긴 World 갱신 오류다(같은 오류가 이어지면 다시 남기지 않는다).
    ErrorCode reportedUpdate_ = ErrorCode::None;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

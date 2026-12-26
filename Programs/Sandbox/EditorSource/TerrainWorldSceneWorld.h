#pragma once

#include "MaterialSceneTerrainWorld.h"
#include "TerrainWorldSceneResources.h"

#include <Core/Containers/Span.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <RenderData/ViewDesc.h>
#include <TerrainTools/World/TerrainCreateParams.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

namespace sandbox {

// 장면 TW의 편집 World와 장면 연결이다(실행마다 새로 만든다). 렌더 장면·지형 색인 subsystem이 있다.
//
// 사용 예:
//   TerrainWorldSceneWorld world(input);
//   world.Open();
//   world.AddTerrain(params, heights.View(), forcedLods);
//   rocks::RenderSceneFrame frame;
//   if (world.BuildFrame(view, frame)) { world.Commit(renderer.Draw(frame.packets[0], ...)); }
//   world.Close();   // 렌더러를 닫은 뒤 부른다(heightmap을 lane에 돌려준다)
class TerrainWorldSceneWorld {
public:
    explicit TerrainWorldSceneWorld(const TerrainWorldSceneInput& input) noexcept;
    ~TerrainWorldSceneWorld() noexcept;

    TerrainWorldSceneWorld(const TerrainWorldSceneWorld&) = delete;
    TerrainWorldSceneWorld& operator=(const TerrainWorldSceneWorld&) = delete;

    rocks::Result<void> Open() noexcept;

    // 지형을 만들고 병합·렌더 자료를 처리한다. heights는 지형 전체 정점(행 우선), lod0ScreenSize는
    // 지형의 LOD 0 화면 크기, forcedLods는 component마다(행 우선) 강제 LOD다(−1이거나 비면 강제
    // 없음).
    rocks::Result<void> AddTerrain(const rocks::TerrainCreateParams& params,
                                   rocks::Span<const rocks::uint16> heights, float lod0ScreenSize,
                                   rocks::Span<const rocks::int32> forcedLods) noexcept;

    // 해(대기 태양·그림자), 하늘 대기, 실시간 capture sky light를 놓는다.
    rocks::Result<void> AddSky() noexcept;

    // World를 한 번 진행하고 view 하나의 packet을 만든다. frame은 다음 BuildFrame까지 유효하다.
    rocks::Result<void> BuildFrame(const rocks::render::ViewDesc& view,
                                   rocks::RenderSceneFrame& frame) noexcept;
    void Commit(bool accepted) noexcept;
    rocks::Result<void> Close() noexcept;

private:
    static rocks::uint32 ProvideView(void* user, rocks::World& world,
                                     rocks::Span<rocks::render::ViewDesc> out) noexcept;

    const TerrainWorldSceneInput& input_;
    rocks::TypeRegistry types_;
    rocks::ModuleRegistration modules_;
    rocks::NamePool names_;
    TerrainWorldSceneResources resources_;
    rocks::FrameArena arena_;
    rocks::UniquePtr<rocks::RenderSceneConnection> connection_;
    rocks::UniquePtr<rocks::World> world_;
    rocks::render::ViewDesc view_;
};

} // namespace sandbox

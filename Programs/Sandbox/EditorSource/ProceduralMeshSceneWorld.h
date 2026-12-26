#pragma once

#include "MaterialSceneProceduralMesh.h"
#include "TerrainWorldSceneResources.h"

#include <Core/Containers/Span.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectHandle.h>
#include <Object/TypeRegistry.h>
#include <ProceduralMesh/ProceduralMeshStreams.h>
#include <RenderData/ViewDesc.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

namespace sandbox {

// 장면 PM의 World와 장면 연결이다. 해 하나와, 원점에 놓은 절차 메시 컴포넌트 둘이 있다.
//
// 사용 예:
//   ProceduralMeshSceneWorld world(input);
//   world.Open();
//   world.Create(world.Main(), 0, streams, indices);
//   rocks::RenderSceneFrame frame;
//   if (world.BuildFrame(view, frame)) { world.Commit(renderer.Draw(frame.packets[0], ...)); }
//   world.Close();   // 렌더러를 닫은 뒤 부른다
class ProceduralMeshSceneWorld {
public:
    explicit ProceduralMeshSceneWorld(const ProceduralMeshSceneInput& input) noexcept;
    ~ProceduralMeshSceneWorld() noexcept;

    ProceduralMeshSceneWorld(const ProceduralMeshSceneWorld&) = delete;
    ProceduralMeshSceneWorld& operator=(const ProceduralMeshSceneWorld&) = delete;

    rocks::Result<void> Open() noexcept;

    // 구간 셋을 담을 컴포넌트다(구간 0–2에 입력의 머티리얼 셋을 넣어 두었다).
    rocks::ObjectHandle Main() const noexcept {
        return main_;
    }

    // 화면 밖에서 들어올 컴포넌트다(구간 0이 flat 머티리얼이다).
    rocks::ObjectHandle Visitor() const noexcept {
        return visitor_;
    }

    rocks::Result<void> Create(rocks::ObjectHandle mesh, rocks::int32 section,
                               const rocks::ProceduralMeshStreams& streams,
                               rocks::Span<const rocks::uint32> indices) noexcept;
    rocks::Result<void> Update(rocks::ObjectHandle mesh, rocks::int32 section,
                               const rocks::ProceduralMeshStreams& streams) noexcept;
    rocks::Result<void> Show(rocks::ObjectHandle mesh, rocks::int32 section, bool visible) noexcept;

    // World를 한 번 진행하고 view 하나의 packet을 만든다. frame은 다음 BuildFrame까지 유효하다.
    rocks::Result<void> BuildFrame(const rocks::render::ViewDesc& view,
                                   rocks::RenderSceneFrame& frame) noexcept;
    void Commit(bool accepted) noexcept;
    rocks::Result<void> Close() noexcept;

private:
    static rocks::uint32 ProvideView(void* user, rocks::World& world,
                                     rocks::Span<rocks::render::ViewDesc> out) noexcept;

    rocks::Result<void> AddSun() noexcept;
    // 컴포넌트를 더하고 구간 0부터 materials를 넣는다.
    rocks::Result<rocks::ObjectHandle>
    AddMesh(rocks::Span<const rocks::AssetId> materials) noexcept;

    const ProceduralMeshSceneInput& input_;
    rocks::TypeRegistry types_;
    rocks::ModuleRegistration modules_;
    TerrainWorldSceneMaterial materials_[3];
    TerrainWorldSceneResources resources_;
    rocks::FrameArena arena_;
    rocks::UniquePtr<rocks::RenderSceneConnection> connection_;
    rocks::UniquePtr<rocks::World> world_;
    rocks::render::ViewDesc view_;
    rocks::ObjectHandle main_;
    rocks::ObjectHandle visitor_;
};

} // namespace sandbox

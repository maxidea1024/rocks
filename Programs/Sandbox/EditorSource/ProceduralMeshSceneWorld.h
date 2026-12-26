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

// 장면이 만드는 메시의 머티리얼 슬롯이다.
inline constexpr rocks::uint32 FlatSlot = 0;
inline constexpr rocks::uint32 LitSlot = 1;
inline constexpr rocks::uint32 AttributeSlot = 2;

// 장면 PM의 World와 장면 연결이다. 해 하나와, 원점에 놓은 빈 절차 메시 컴포넌트 둘이 있다. 편집
// 메시는 AddDynamicMesh로 더한다.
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

    // 원점에 놓인 빈 DynamicMeshComponent를 더한다. 슬롯은 Main()과 같다. Open 뒤에 부른다.
    rocks::Result<rocks::ObjectHandle> AddDynamicMesh() noexcept;

    // slot(위 상수)에 넣은 머티리얼이다.
    static rocks::AssetId MaterialOf(rocks::uint32 slot) noexcept;

    // Open 뒤 Close 전에만 부른다.
    rocks::World& GetWorld() noexcept {
        return *world_;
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
    // 컴포넌트를 더하고 앞에서부터 materials를 슬롯에 넣는다.
    template <typename Component>
    rocks::Result<rocks::ObjectHandle>
    AddMesh(rocks::Span<const rocks::AssetId> materials) noexcept;

    const ProceduralMeshSceneInput& input_;
    rocks::TypeRegistry types_;
    rocks::ModuleRegistration modules_;
    TerrainWorldSceneMaterial materials_[4];
    TerrainWorldSceneResources resources_;
    rocks::FrameArena arena_;
    rocks::UniquePtr<rocks::RenderSceneConnection> connection_;
    rocks::UniquePtr<rocks::World> world_;
    rocks::render::ViewDesc view_;
    rocks::ObjectHandle main_;
    rocks::ObjectHandle visitor_;
};

} // namespace sandbox

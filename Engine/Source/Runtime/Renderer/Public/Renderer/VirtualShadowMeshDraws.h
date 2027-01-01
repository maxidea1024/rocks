#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/InstanceBatches.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

class InstanceLodSelection;
class ParticleDrawTable;
class RenderMaterialTable;
class RenderScene;
class VirtualShadowCasters;
class VirtualShadowMapList;
struct InstanceGroupLods;
struct RenderViewResult;
struct VirtualShadowMeshRow;

// 가상 그림자에 그릴 보통 메시의 인스턴스 하나와 광원 하나의 짝이다. 셰이더가 읽는 배치다
// (Shared/VirtualShadowMeshLayout.h의 VirtualShadowMeshCandidate*).
struct VirtualShadowMeshCandidate {
    // VirtualShadowCaster::row와 같다.
    uint32 row = 0;
    // VirtualShadowMeshDraws::Lights의 번호다.
    uint32 light = 0;
    // 그 광원의 맵 가운데 닿는 것의 bit다.
    uint32 maps = 0;
    // 이 인스턴스가 드는 그리기의 번호가 DrawLists의 어디에 몇 개 있는가다.
    uint32 firstDraw = 0;
    uint32 drawCount = 0;
};

// 후보의 광원이다(배치는 VirtualShadowMeshLight*).
struct VirtualShadowMeshLight {
    // VirtualShadowMapList의 첫 맵 번호다.
    uint32 firstMap = 0;
    // 인스턴스의 그리기 거리를 재는 카메라(Cameras의 범위)다. 비었으면 거리로 빼지 않는다.
    uint32 firstCamera = 0;
    uint32 cameraCount = 0;
};

// 화면 하나에 그릴 것을 읽는 범위다. GPU에 올리는 쪽은 이것만 본다.
struct VirtualShadowMeshDrawView {
    Span<const VirtualShadowMeshCandidate> candidates;
    // 후보가 드는 그리기의 번호다(후보의 firstDraw와 drawCount).
    Span<const uint32> drawLists;
    Span<const VirtualShadowMeshLight> lights;
    // 화면 카메라에서 잰 위치(cm)다.
    Span<const shader::ShaderFloat3> cameras;
    uint32 drawCount = 0;
};

// 그리기 batch의 항목 하나가 그리는 인스턴스 수다. 입자는 입자마다 하나이고, 나머지는 1이다.
// VirtualShadowMeshTemplate::instances에 준다.
constexpr uint32 VirtualShadowItemInstances(const InstanceBatch& batch) noexcept {
    return batch.particleDraw == NoParticleDraw ? 1u : batch.count;
}

// 지형과 입자의 그리기를 정하는 값이다. 부르는 동안만 읽는다.
struct VirtualShadowViewSources {
    // AddLight의 view가 가리키는 화면들이다. 지형의 LOD 블록과 입자를 재는 카메라를 읽는다.
    Span<const RenderViewResult> views;
    // null이면 지형을 그리지 않는다.
    const RenderMaterialTable* materials = nullptr;
    // null이면 입자를 그리지 않는다. 이 화면들의 목록을 만든다(BeginView). GPU Scene 행을 적은 뒤,
    // EndFrame 앞이어야 한다.
    ParticleDrawTable* particles = nullptr;
};

// 화면에 따라 달라지는 물체(지형 component나 입자 물체) 하나의 그리기다.
struct VirtualShadowViewRow {
    // AddLight에 준 화면의 번호다.
    uint32 view = 0;
    // 참이면 row가 RenderTerrainTable의 행이고, 거짓이면 입자의 장면 행이다.
    bool terrain = false;
    uint32 row = 0;
    // DrawLists의 범위다. 아직 그릴 수 없으면(머티리얼을 기다림) 빈다.
    ElementRange draws;
};

// 화면 하나가 가상 그림자에 그릴 보통 메시, 지형, 입자를 모은다(Docs/Design/VirtualShadows 5.5절).
// 그리기는 광원 전체에서 하나로 묶고, 어느 페이지에 그릴지와 인스턴스 목록은 GPU가 정한다.
//
// 사용 예(렌더 lane, 화면마다):
//   draws.Begin(cameraLocation);
//   for (광원마다) {
//       (void)casters.Collect(...);
//       (void)draws.AddLight(maps, light, contextView, distanceViews, casters, lods);
//   }
//   (void)draws.Finish(scene, {views, &materials, &particles});
//   ... draws.Candidates()가 비지 않았으면 draws.View()를 VirtualShadowMeshGpu에 준다 ...
class VirtualShadowMeshDraws {
public:
    ROCKS_RENDERER_API explicit VirtualShadowMeshDraws(Allocator& allocator) noexcept;

    // 앞의 결과를 비운다. camera는 화면 카메라의 world 위치(cm)다.
    ROCKS_RENDERER_API void Begin(const Vec3d& camera) noexcept;

    // 광원 하나의 물체를 더한다. casters는 이 광원의 맵으로 고른 것이고 부르는 동안만 읽는다.
    // light는 maps.Add가 준 번호, view는 지형의 LOD와 입자의 목록을 정하는 화면의 번호(방향광은
    // 자기 화면, 지역 광원은 함께 보는 화면 가운데 처음 — atlas의 contextView), cameras는
    // ShadowInstanceDistanceViews의 결과다. lods는 인스턴스마다의 LOD(방향광은 자기 화면의 것, 지역
    // 광원은 함께 보는 화면들의 것 — 9.7절)이고 부르는 동안만 읽는다. null이면 모두 첫 LOD다. 그릴
    // 것이 없으면 무동작이다. 오류: 할당 실패(Begin부터 다시 한다).
    ROCKS_RENDERER_API Result<void> AddLight(const VirtualShadowMapList& maps, uint32 light,
                                             uint32 view, Span<const RenderViewResult> cameras,
                                             const VirtualShadowCasters& casters,
                                             const InstanceLodSelection* lods = nullptr) noexcept;

    // 그리기를 묶고 후보에 목록을 적는다. 그릴 섹션이 없는 인스턴스는 뺀다. sources에 없는 화면의
    // 지형과 입자는 그리지 않는다. 오류: 할당 실패(결과가 빈다).
    ROCKS_RENDERER_API Result<void> Finish(const RenderScene& scene,
                                           const VirtualShadowViewSources& sources = {}) noexcept;

    // 아래는 Finish 뒤에 쓴다. 메시의 그리기가 앞이고 지형과 입자가 뒤다. offset과 count는 입자만
    // 갖는다(ParticleDrawTable의 색인 목록과 입자 수). 메시의 인스턴스 목록은 GPU가 정한다. 지형의
    // terrainLodBlock은 화면의 번호다.
    Span<const InstanceBatch> Draws() const noexcept {
        return draws_.View();
    }

    Span<const uint32> DrawLists() const noexcept {
        return lists_.View();
    }

    Span<const VirtualShadowMeshCandidate> Candidates() const noexcept {
        return candidates_.View();
    }

    Span<const VirtualShadowMeshLight> Lights() const noexcept {
        return lights_.View();
    }

    // 장면 행의 LOD((행, 순번)의 오름차순)마다 드는 그리기다(목록은 DrawLists의 범위). 그리지 못한
    // 그리기를 쓰는 물체의 상자를 무효화할 때 쓴다(5.8절).
    Span<const ShadowRowDraws> Rows() const noexcept {
        return rows_.View();
    }

    // 지형과 입자의 그리기다((화면, 종류, 행)의 오름차순). 쓰는 곳은 Rows와 같다.
    Span<const VirtualShadowViewRow> ViewRows() const noexcept {
        return viewRows_.View();
    }

    // Begin에 준 화면 카메라의 world 위치(cm)다.
    const Vec3d& Camera() const noexcept {
        return camera_;
    }

    // 화면 카메라에서 잰 위치(cm)다.
    Span<const shader::ShaderFloat3> Cameras() const noexcept {
        return cameras_.View();
    }

    // 다음 Begin까지 쓸 수 있다.
    VirtualShadowMeshDrawView View() const noexcept {
        return {Candidates(), DrawLists(), Lights(), Cameras(), static_cast<uint32>(draws_.Size())};
    }

private:
    // 물체 하나의 후보다. Finish가 물체의 목록을 적는다. 그때까지 후보의 firstDraw는 LOD의
    // 순번이다.
    struct Part {
        // 지형이면 RenderTerrainTable의 행이다.
        uint32 row = 0;
        uint32 view = 0;
        bool terrain = false;
        uint32 first = 0;
        uint32 upright = 0;
        uint32 mirrored = 0;
        // 인스턴스마다 LOD를 고른 묶음인가다.
        bool selectsLods = false;
    };

    // 광원 하나의 물체에서 후보마다의 LOD 순번을 적는다.
    void SetLodOrders(const VirtualShadowMeshRow& row, uint32 first,
                      const InstanceLodSelection& lods, const InstanceGroupLods& group) noexcept;
    Result<void> AppendRows(const Part& part) noexcept;

    Result<void> BuildRows(const RenderScene& scene) noexcept;
    Result<void> BuildViewRows(const RenderScene& scene,
                               const VirtualShadowViewSources& sources) noexcept;
    Result<ElementRange> AppendTerrainDraw(const RenderScene& scene,
                                           const VirtualShadowViewSources& sources,
                                           const VirtualShadowViewRow& row) noexcept;

    Allocator* allocator_;
    Vec3d camera_{};
    Array<InstanceBatch> draws_;
    Array<uint32> lists_;
    Array<VirtualShadowMeshCandidate> candidates_;
    Array<VirtualShadowMeshLight> lights_;
    Array<shader::ShaderFloat3> cameras_;
    Array<Part> parts_;
    Array<ShadowRowDraws> rows_;
    Array<VirtualShadowViewRow> viewRows_;
};

} // namespace rocks::render

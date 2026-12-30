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

class RenderScene;
class VirtualShadowCasters;
class VirtualShadowMapList;
struct RenderViewResult;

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

// 화면 하나가 가상 그림자에 그릴 보통 메시를 모은다(Docs/Design/VirtualShadows 5.5절). 그리기는
// 광원 전체에서 하나로 묶고, 어느 페이지에 그릴지와 인스턴스 목록은 GPU가 정한다.
//
// 사용 예(렌더 lane, 화면마다):
//   draws.Begin(cameraLocation);
//   for (광원마다) {
//       (void)casters.Collect(...);
//       (void)draws.AddLight(maps, light, distanceViews, casters);
//   }
//   (void)draws.Finish(scene);
//   ... draws.Candidates()가 비지 않았으면 draws.View()를 VirtualShadowMeshGpu에 준다 ...
class VirtualShadowMeshDraws {
public:
    ROCKS_RENDERER_API explicit VirtualShadowMeshDraws(Allocator& allocator) noexcept;

    // 앞의 결과를 비운다. camera는 화면 카메라의 world 위치(cm)다.
    ROCKS_RENDERER_API void Begin(const Vec3d& camera) noexcept;

    // 광원 하나의 물체를 더한다. casters는 이 광원의 맵으로 고른 것이고 부르는 동안만 읽는다.
    // light는 maps.Add가 준 번호, cameras는 ShadowInstanceDistanceViews의 결과다. 보통 메시가
    // 없으면 무동작이다. 오류: 할당 실패(Begin부터 다시 한다).
    ROCKS_RENDERER_API Result<void> AddLight(const VirtualShadowMapList& maps, uint32 light,
                                             Span<const RenderViewResult> cameras,
                                             const VirtualShadowCasters& casters) noexcept;

    // 그리기를 묶고 후보에 목록을 적는다. 그릴 섹션이 없는 인스턴스는 뺀다. 오류: 할당
    // 실패(결과가 빈다).
    ROCKS_RENDERER_API Result<void> Finish(const RenderScene& scene) noexcept;

    // 아래는 Finish 뒤에 쓴다. offset과 count는 0이다(GPU가 정한다).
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

    // 장면 행(오름차순)마다 드는 그리기다(목록은 DrawLists의 범위). 그리지 못한 그리기를 쓰는
    // 물체의 상자를 무효화할 때 쓴다(5.8절).
    Span<const ShadowRowDraws> Rows() const noexcept {
        return rows_.View();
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
    // 장면 행 하나의 후보다. Finish가 행의 목록을 적는다.
    struct Part {
        uint32 row = 0;
        uint32 first = 0;
        uint32 upright = 0;
        uint32 mirrored = 0;
    };

    Allocator* allocator_;
    Vec3d camera_{};
    Array<InstanceBatch> draws_;
    Array<uint32> lists_;
    Array<VirtualShadowMeshCandidate> candidates_;
    Array<VirtualShadowMeshLight> lights_;
    Array<shader::ShaderFloat3> cameras_;
    Array<Part> parts_;
    Array<ShadowRowDraws> rows_;
};

} // namespace rocks::render

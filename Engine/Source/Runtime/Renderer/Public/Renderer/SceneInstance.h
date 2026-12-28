#pragma once

#include <Base/Types.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/Matrix4.h>

namespace rocks::render {

class GpuScene;
class RenderScene;

// 장면이 그리는 인스턴스 하나다(Docs/Design/Renderer 55.5절 RSI3b). 낱개 행은 slot이 0이고,
// 인스턴스 묶음은 묶음의 자리다. 거리장과 Radia처럼 인스턴스마다 물체 하나를 두는 쪽이 키로 쓴다.
//
// 사용 예:
//   const SceneInstance instance{row, slot};
//   const Mat4d world = SceneInstanceToWorld(scene, instance);
//
// 스레드: 값 타입이다(동기화 없음). 아래 함수는 렌더 lane에서 부른다.
struct SceneInstance {
    uint32 row = 0;
    uint32 slot = 0;

    bool operator==(const SceneInstance&) const noexcept = default;
};

// 인스턴스를 그리는 world 행렬이다. instance.row는 살아 있는 행이고, 묶음이면 slot은 SlotCount보다
// 작아야 한다(아래 함수도 같다). 빈 자리의 값은 뜻이 없다.
ROCKS_RENDERER_API Mat4d SceneInstanceToWorld(const RenderScene& scene,
                                              const SceneInstance& instance) noexcept;

// 인스턴스의 world bounds다. 메시 상자를 옮기고 켜진 WPO의 최대 변위만큼 늘린다
// (RenderScene::WorldBounds와 같은 규칙).
ROCKS_RENDERER_API BoxSphereBounds<double>
SceneInstanceWorldBounds(const RenderScene& scene, const SceneInstance& instance) noexcept;

// 그리는 행렬의 행렬식이 음수인가다.
ROCKS_RENDERER_API bool IsSceneInstanceMirrored(const RenderScene& scene,
                                                const SceneInstance& instance) noexcept;

// 인스턴스의 GPU Scene 행이다. 묶음인가는 GPU Scene이 안다. 아직 받지 못했으면 NoGpuSceneRow다.
ROCKS_RENDERER_API uint32 SceneInstanceGpuRow(const GpuScene& gpuScene,
                                              const SceneInstance& instance) noexcept;

} // namespace rocks::render

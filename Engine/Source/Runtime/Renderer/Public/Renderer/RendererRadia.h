#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/IndirectLighting.h>
#include <Renderer/RadiaMeshCardTable.h>
#include <Renderer/RadiaScene.h>
#include <Renderer/RadiaSettings.h>
#include <Renderer/RadiaTerrain.h>
#include <Renderer/RenderView.h>

namespace rocks::render {

class RendererDistanceFields;
class RenderMaterialTable;
class RenderScene;

// view가 Radia를 쓰는가다(GI 방식이나 시각화). 그 view에는 전역 거리장과 surface cache 조명이
// 필요하다. ViewDesc로 묻는 쪽은 조명을 끈 view도 요청대로 참이다.
inline bool ViewUsesRadia(const ViewDesc& view, const IndirectLightingCaps& caps) noexcept {
    return view.radiaVisualization != RadiaVisualization::None ||
           ResolveIndirectLightingMethods(view.post, view.renderPath, caps).gi ==
               DynamicGiMethod::Radia;
}

inline bool ViewUsesRadia(const RenderView& view) noexcept {
    return view.radiaVisualization != RadiaVisualization::None ||
           view.indirectLighting.gi == DynamicGiMethod::Radia;
}

// 쓰는 view가 없어진 뒤 Radia 장면을 이만큼의 렌더러 프레임 동안 더 유지한다(37.5f절 3.5).
inline constexpr uint64 RadiaKeepFrames = 300;

// 렌더러의 Radia 상태다(Docs/Design/Renderer 37.5f절 3.5): 메시마다의 카드와 장면마다의
// RadiaScene을 갖고, 필요할 때만 장면을 켠다. Renderer가 하나를 갖고 적용 순서에 맞춰 부른다.
//
// 사용 예(Renderer::ApplyFrame):
//   radia.TrackMesh(index, *desc.cards);             // 메시 추가
//   radia.Update(scene, materials, distanceFields, packet.views, frame);
//   radia.UntrackMesh(index);                        // 메시 제거
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RendererRadia {
public:
    explicit RendererRadia(Allocator& allocator) noexcept
        : allocator_(&allocator), meshes_(allocator), scenes_(allocator), views_(allocator),
          terrains_(allocator) {
    }

    RendererRadia(const RendererRadia&) = delete;
    RendererRadia& operator=(const RendererRadia&) = delete;

    void SetSettings(const RadiaSettings& settings) noexcept {
        settings_ = settings;
    }

    // 장치가 Radia의 자원을 만들 수 있는가다(DistanceFieldCaps::radia).
    void SetSupported(bool supported) noexcept {
        supported_ = supported;
    }

    // view의 GI 방식을 정하는 능력이다(Renderer::SetIndirectLightingCaps).
    void SetIndirectLightingCaps(const IndirectLightingCaps& caps) noexcept {
        indirectLightingCaps_ = caps;
    }

    const RadiaSettings& Settings() const noexcept {
        return settings_;
    }

    // RadiaMeshCardTable::Track·Untrack이다. 켜져 있지 않아도 메시마다 부른다.
    Result<void> TrackMesh(uint32 meshIndex, const RenderMeshCardsDesc& desc,
                           const RenderMeshShapeKey& shapeKey = {}) noexcept {
        return meshes_.Track(meshIndex, desc, shapeKey);
    }

    void UntrackMesh(uint32 meshIndex) noexcept {
        meshes_.Untrack(meshIndex);
    }

    // 장면 적용 하나를 반영한다(거리장 갱신 뒤). 필요한지 정하고, 켜져 있으면 장면을 갱신하고, 오래
    // 쓰지 않았으면 모두 놓는다. 오류: 할당 실패(다음 적용이 다시 만든다).
    Result<void> Update(const RenderScene& scene, const RenderMaterialTable& materials,
                        RendererDistanceFields& distanceFields, Span<const ViewDesc> views,
                        uint64 frame) noexcept;

    void RemoveScene(RenderSceneId scene) noexcept;

    // 켜져 있는가다. 거짓이면 GPU 쪽이 자원을 놓는다.
    bool IsActive() const noexcept {
        return active_;
    }

    // 장면의 카드다(켜져 있지 않거나 모르는 장면이면 null).
    RadiaScene* FindScene(RenderSceneId scene) noexcept;
    const RadiaScene* FindScene(RenderSceneId scene) const noexcept;

private:
    struct SceneEntry {
        SceneEntry(Allocator& allocator, RenderSceneId sceneId) noexcept
            : id(sceneId), radia(allocator) {
        }

        RenderSceneId id;
        RadiaScene radia;
    };

    Result<RadiaScene*> FindOrCreate(RenderSceneId scene) noexcept;

    Allocator* allocator_;
    RadiaSettings settings_;
    IndirectLightingCaps indirectLightingCaps_;
    RadiaMeshCardTable meshes_;
    Array<UniquePtr<SceneEntry>> scenes_;
    // 갱신마다 다시 채운다.
    Array<RadiaSceneView> views_;
    Array<RadiaTerrain> terrains_;
    // surface cache 해상도 배율이다. 쓰는 view가 없는 프레임은 그대로 둔다.
    float resolution_ = 1.0f;
    uint64 lastRequestFrame_ = 0;
    bool supported_ = false;
    bool active_ = false;
    bool unsupportedReported_ = false;
};

} // namespace rocks::render

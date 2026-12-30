#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/DistanceFieldScene.h>
#include <Renderer/DistanceFieldSettings.h>
#include <Renderer/GlobalDistanceFieldClipmaps.h>
#include <Renderer/IndirectLighting.h>
#include <Renderer/MeshDistanceFieldStreaming.h>
#include <Renderer/TerrainFieldScene.h>

namespace rocks::render {

// 쓰는 view가 없어진 뒤 거리장을 이만큼의 렌더러 프레임 동안 더 유지한다(37.5b절 RDD13).
inline constexpr uint64 DistanceFieldKeepFrames = 300;

// 전역 거리장을 쓰는 view 하나의 상태다(37.5c절 RDD17).
struct GlobalDistanceFieldViewState {
    GlobalDistanceFieldViewState(Allocator& allocator, RenderSceneId sceneId,
                                 ViewId viewId) noexcept
        : scene(sceneId), view(viewId), clipmaps(allocator) {
    }

    RenderSceneId scene;
    ViewId view;
    GlobalDistanceFieldClipmaps clipmaps;
    // 마지막으로 갱신한 때의 카메라 위치와 렌더러 프레임이다.
    Vec3d cameraLocation;
    uint64 updatedFrame = 0;
};

// 렌더러의 거리장 상태다(Docs/Design/Renderer 37.5b절): 메시 거리장의 스트리밍 하나와 장면마다의
// 객체 표를 갖고, 필요할 때만 켠다. Renderer가 하나를 갖고 적용 순서에 맞춰 부른다.
//
// 사용 예(Renderer::ApplyFrame):
//   fields.TrackMesh(index, *desc.distanceField);    // 메시 추가
//   fields.Update(scene, gpuScene, packet.views, frame);
//   fields.UntrackMesh(index);                       // 메시 제거
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RendererDistanceFields {
public:
    explicit RendererDistanceFields(Allocator& allocator) noexcept;
    RendererDistanceFields(const RendererDistanceFields&) = delete;
    RendererDistanceFields& operator=(const RendererDistanceFields&) = delete;

    void SetSettings(const DistanceFieldSettings& settings) noexcept;
    void SetCaps(const DistanceFieldCaps& caps) noexcept;

    // view가 Radia를 쓰는지 정하는 능력이다(Renderer::SetIndirectLightingCaps).
    void SetIndirectLightingCaps(const IndirectLightingCaps& caps) noexcept {
        indirectLightingCaps_ = caps;
    }

    // view의 전역 거리장이 닿아야 하는 거리(cm)다. Radia를 쓰는 view는 자기 설정
    // (PostRadiaSettings::sceneViewDistance)을 쓴다.
    double GlobalViewDistance(const ViewDesc& view) const noexcept;

    const DistanceFieldSettings& Settings() const noexcept {
        return settings_;
    }

    // MeshDistanceFieldStreaming::Track·Untrack이다. 켜져 있지 않아도 메시마다 부른다.
    Result<void> TrackMesh(uint32 meshIndex, const RenderMeshDistanceFieldDesc& desc,
                           const RenderMeshShapeKey& shapeKey = {}) noexcept {
        return streaming_.Track(meshIndex, desc, shapeKey);
    }

    void UntrackMesh(uint32 meshIndex) noexcept {
        streaming_.Untrack(meshIndex);
    }

    // 장면 적용 하나를 반영한다(GpuScene::Update 뒤). 필요한지 정하고, 켜져 있으면 객체 표를
    // 갱신하고, 오래 쓰지 않았거나 끄면 모두 놓는다. 오류: 할당 실패(다음 적용이 다시 훑는다).
    Result<void> Update(const RenderScene& scene, const GpuScene& gpuScene,
                        Span<const ViewDesc> views, uint64 frame) noexcept;

    void RemoveScene(RenderSceneId scene) noexcept;

    // 켜져 있는가다. 거짓이면 GPU 쪽이 자원을 놓는다.
    bool IsActive() const noexcept {
        return active_;
    }

    MeshDistanceFieldStreaming& Streaming() noexcept {
        return streaming_;
    }

    const MeshDistanceFieldStreaming& Streaming() const noexcept {
        return streaming_;
    }

    // 전역 거리장을 쓰는 view들이다(모든 장면). GPU 쪽은 여기 없는 view의 자원을 놓는다.
    Span<const UniquePtr<GlobalDistanceFieldViewState>> GlobalViews() const noexcept {
        return globalViews_.View();
    }

    GlobalDistanceFieldViewState* FindGlobalView(RenderSceneId scene, ViewId view) noexcept;

    // 장면의 객체 표다(켜져 있지 않거나 모르는 장면이면 null).
    DistanceFieldScene* FindScene(RenderSceneId scene) noexcept;
    const DistanceFieldScene* FindScene(RenderSceneId scene) const noexcept;

    // 장면에서 전역 거리장에 넣는 지형이다(켜져 있지 않거나 모르는 장면이면 null).
    TerrainFieldScene* FindTerrains(RenderSceneId scene) noexcept;
    const TerrainFieldScene* FindTerrains(RenderSceneId scene) const noexcept;

    // 어느 장면이든 넣을 지형이 있는가다. 있으면 메시가 없어도 빈 거리장 표를 만든다(37.5s절
    // RDD160).
    bool HasTerrains() const noexcept;

private:
    struct SceneEntry {
        SceneEntry(Allocator& allocator, RenderSceneId sceneId) noexcept
            : id(sceneId), objects(allocator), terrains(allocator) {
        }

        RenderSceneId id;
        DistanceFieldScene objects;
        TerrainFieldScene terrains;
    };

    void Release() noexcept;
    // view가 전역 거리장을 쓰는가와, view들이 장면 거리장을 쓰는가다(37.5d절 3.3).
    bool WantsGlobalField(const ViewDesc& view) const noexcept;
    bool WantsScene(Span<const ViewDesc> views) const noexcept;
    Result<void> UpdateGlobalViews(const SceneEntry& entry, Span<const ViewDesc> views,
                                   uint64 frame) noexcept;
    Result<SceneEntry*> FindOrCreate(RenderSceneId scene) noexcept;

    Allocator* allocator_;
    DistanceFieldSettings settings_;
    DistanceFieldCaps caps_;
    IndirectLightingCaps indirectLightingCaps_;
    MeshDistanceFieldStreaming streaming_;
    Array<UniquePtr<SceneEntry>> scenes_;
    Array<DistanceFieldViewRange> viewRanges_;
    Array<UniquePtr<GlobalDistanceFieldViewState>> globalViews_;
    uint64 lastRequestFrame_ = 0;
    bool active_ = false;
    bool unsupportedReported_ = false;
    bool globalUnsupportedReported_ = false;
};

} // namespace rocks::render

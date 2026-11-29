#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>

// 렌더러다(Docs/Design/Renderer 22장, 4.2절). 렌더 lane이 프레임 packet을 받아 장면 변경을
// 적용한다. RS0a2a는 변경 적용(메시 표·장면 표)까지이고 view·가시성·GPU Scene·pass는 RS0a2b–d가
// 더한다.
//
// 적용 순서(22.2절): 메시 추가 → 인스턴스 제거 → 인스턴스 추가 → 변환 갱신 → 플래그 갱신 → 메시
// 제거. 메시 명령의 계약 위반(잘못된 desc, 살아 있는 index, stale id, 사용 중 메시 제거)은 그
// 명령만 무시하고 Log Error다. 장면은 packet의 장면 id로 처음 볼 때 만든다(결정 RA2 — 장면 id마다
// 하나).
//
// 사용 예(렌더 lane):
//   render::Renderer renderer(allocator);
//   if (auto applied = renderer.ApplyFrame(packet); !applied) { ... }   // 할당 실패
//
// 스레드: 렌더 lane 전용이다(동기화 없음).
namespace rocks::render {

class ROCKS_RENDERER_API Renderer {
public:
    explicit Renderer(Allocator& allocator) noexcept;
    ~Renderer();

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    // packet의 변경을 적용하고 프레임 번호를 올린다. 장면 행·메시 표 용량을 먼저 확보하므로 할당
    // 실패면 packet이 바뀌지 않는다. 예외: 메시 desc 목록 복사의 할당 실패는 앞선 메시 추가가 남고
    // 그 뒤 변경은 적용하지 않는다(렌더러 프레임 실패).
    Result<void> ApplyFrame(const RendererFramePacket& packet) noexcept;

    // 장면을 버린다(인스턴스를 지우고 메시 사용자 수를 내린다). 없으면 NotFound다.
    Result<void> RemoveScene(RenderSceneId id) noexcept;

    // 장면이다(없으면 nullptr).
    const RenderScene* FindScene(RenderSceneId id) const noexcept;

    const RenderMeshTable& Meshes() const noexcept {
        return meshes_;
    }

    // 마지막으로 적용한 프레임 번호다(처음 0, 적용마다 1씩).
    uint64 FrameNumber() const noexcept {
        return frame_;
    }

    // 지금까지 무시한 메시 명령 계약 위반 수다(장면 명령은 RenderScene::ContractViolations).
    uint64 MeshContractViolations() const noexcept {
        return meshContractViolations_;
    }

private:
    Result<RenderScene*> FindOrCreateScene(RenderSceneId id) noexcept;
    Result<void> AddMeshes(const SceneChangeList& changes) noexcept;
    void RemoveMeshes(const SceneChangeList& changes) noexcept;

    Allocator* allocator_;
    RenderMeshTable meshes_;
    // 장면 id 순서가 아니라 처음 본 순서다(찾기만 한다 — 적용은 packet 하나에 장면 하나).
    Array<UniquePtr<RenderScene>> scenes_;
    uint64 frame_ = 0;
    uint64 meshContractViolations_ = 0;
};

} // namespace rocks::render

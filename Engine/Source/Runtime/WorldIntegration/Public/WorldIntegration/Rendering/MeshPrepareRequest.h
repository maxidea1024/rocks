#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderMeshPrepare.h>
#include <RenderData/SceneChangeList.h>

namespace rocks {

// 메시를 바꾸기 전에 새 메시를 광선 장면에 준비해 달라는 요청 하나다(Docs/Design/EngineRuntime
// 30.9.7절). 장면의 프리미티브와 미리 올린 LOD가 하나씩 갖는다. 끝난 뒤에도 바꾸지 못했으면
// 렌더러가 준비한 것을 놓지 않게 다시 요청한다.
//
// 쓰는 차례(프레임마다):
//   request.Settle();                       // Prepare에서 결과를 본다
//   request.Mark(isWanted);                 // packet을 만들 때 이번에 실을지 정한다
//   if (request.IsInFlight()) { request.Build(...); }
//   request.Commit(accepted);
//
// 메시나 머티리얼의 사용자를 놓기 전에 반드시 Cancel한다. 렌더러가 그 메시의 제거를 거부한다.
// 스레드: 게임 lane 전용이다.
class MeshPrepareRequest {
public:
    // 요청의 결과를 본다. 한 번 끝나면 거둘 때까지 끝난 채다.
    void Settle() noexcept;
    // isWanted면 아직 하지 않은 요청이나 다시 할 요청을 이번 packet에 싣는다.
    void Mark(bool isWanted) noexcept;
    // row가 mesh로 바뀔 것이라는 요청을 out에 채운다. sectionMaterials는 packet만큼 산다. 앞 요청은
    // 새 요청이 대신한다. 오류: 할당 실패(앞 요청은 그대로).
    Result<void> Build(Allocator& allocator, render::RenderInstanceId row,
                       render::RenderMeshId mesh,
                       Span<const render::RenderMaterialId> sectionMaterials,
                       render::RenderInstanceMeshPrepare& out) noexcept;
    void Commit(bool accepted) noexcept;
    // 기다리던 요청을 거두고 준비를 처음으로 되돌린다.
    void Cancel() noexcept;

    bool IsInFlight() const noexcept {
        return isInFlight_;
    }

    bool IsDone() const noexcept {
        return isDone_;
    }

    // 끝난 뒤 지난 Settle의 수다. 끝난 것을 본 때가 1이다.
    uint32 DoneFrames() const noexcept {
        return doneFrames_;
    }

private:
    SharedPtr<render::RenderMeshPrepare> prepare_;
    bool isInFlight_ = false;
    bool isDone_ = false;
    uint32 doneFrames_ = 0;
    // 마지막으로 다시 요청한 때의 doneFrames_다.
    uint32 renewedFrames_ = 0;
};

} // namespace rocks

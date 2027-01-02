#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <DynamicMesh/DynamicMesh.h>
#include <Localization/Text.h>
#include <MeshModelingTools/MeshTool.h>
#include <MeshModelingTools/MeshToolCompute.h>
#include <MeshOperations/MeshOperation.h>

namespace rocks::editor {

// 메시 전체를 계산 하나로 고치는 도구의 공통 몫이다(Docs/Design/MeshModeling 4.3절 — UE
// UBaseMeshProcessingTool). 켜면 지금 설정으로 계산하고, 설정이 바뀔 때마다 다시 계산해 결과를 미리
// 보인다. 수락하면 마지막 결과를 넘긴다.
//
// 사용 예:
//   class SmoothTool final : public MeshOperationTool {
//   public:
//       explicit SmoothTool(Allocator& allocator) noexcept
//           : MeshOperationTool(allocator, "Smooth Mesh") {}
//   private:
//       Result<UniquePtr<MeshOperation>> MakeOperation(MeshToolContext& context) noexcept override;
//   };
//
// 셸 UI 스레드 전용이다. 계산은 MeshToolHost::Workers의 작업 스레드에서 돈다.
class ROCKS_MESHMODELINGTOOLS_API MeshOperationTool : public MeshTool {
public:
    // title은 되돌리기 목록에 보일 이름이다. 정적 글이어야 한다.
    MeshOperationTool(Allocator& allocator, StringView title) noexcept;
    ~MeshOperationTool() noexcept override;

    // 오류: 작업 스레드가 없으면 Unsupported, MakeOperation과 MeshToolCompute::Start의 오류.
    Result<void> Start(MeshToolContext& context) noexcept override;
    Result<void> Finish(MeshToolEnd end) noexcept override;
    // 지금 설정의 결과가 있을 때만 참이다.
    bool CanAccept() const noexcept override;
    bool NeedsTick() const noexcept override;
    void Tick(double seconds) noexcept override;
    void OnSettingsChanged() noexcept override;

protected:
    // 지금 보이는 메시다: 마지막으로 끝난 결과, 없으면 편집 중인 메시.
    const DynamicMesh& ShownMesh() const noexcept;
    // 도구가 켜져 있고 오류가 없는 동안 보일 글이다. 기본은 없음이다.
    virtual Text Notice() const noexcept;
    // 계산이 실패했을 때 보일 글이다.
    virtual Text FailureNotice(ErrorCode error) const noexcept;
    // ShownMesh가 바뀌었다. 기본은 할 일이 없다.
    virtual void OnShownMeshChanged() noexcept {
    }
    // 지금 설정으로 할 계산을 만든다(MeshToolContext::ReadSettings).
    virtual Result<UniquePtr<MeshOperation>> MakeOperation(MeshToolContext& context) noexcept = 0;

private:
    Result<void> Restart() noexcept;
    // 다시 계산하고, 시작하지 못하면 알린다.
    void Recompute() noexcept;
    void ShowFailure(ErrorCode error) noexcept;

    StringView title_;
    MeshToolContext* context_ = nullptr;
    WorkerScheduler* workers_ = nullptr;
    // 마지막으로 끝난 결과다. 다음 계산이 도는 동안에도 보인다.
    DynamicMesh result_;
    MeshToolCompute compute_;
    // result_가 지금 설정의 결과인가다.
    bool isCurrent_ = false;
    bool hasResult_ = false;
};

} // namespace rocks::editor

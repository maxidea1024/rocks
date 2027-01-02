#pragma once

#include <Core/Containers/Array.h>
#include <MeshModelingTools/MeshOperationTool.h>
#include <MeshOperations/BindSkin.h>

namespace rocks::editor {

struct BindSkinToolSettings;

// 본의 자리로 기본 스킨 가중치를 만드는 도구다(Docs/Design/MeshModeling 5장 — UE
// USkinWeightsBindingTool). 지금 본의 가중치를 색으로 보인다. 설정은 BindSkinToolSettings다.
class BindSkinTool final : public MeshOperationTool {
public:
    explicit BindSkinTool(Allocator& allocator) noexcept
        : MeshOperationTool(allocator, "Create Rigid Binding") {
    }

    // 본이 없으면 NotReady다.
    Result<void> Start(MeshToolContext& context) noexcept override;
    // 지금 설정을 확인했을 때만 참이다.
    bool CanAccept() const noexcept override;
    // 확인만 바뀌었으면 다시 계산하지 않는다.
    void OnSettingsChanged() noexcept override;
    void OnCurrentBoneChanged() noexcept override;

private:
    Result<UniquePtr<MeshOperation>> MakeOperation(MeshToolContext& context) noexcept override;
    Text Notice() const noexcept override;
    Text FailureNotice(ErrorCode error) const noexcept override;
    void OnShownMeshChanged() noexcept override;

    Result<void> CollectBones(Array<MeshBindBone>& bones) const noexcept;
    // 보이는 메시에서 지금 본의 가중치를 색으로 보인다.
    void ShowWeights() noexcept;

    MeshToolContext* context_ = nullptr;
    // 마지막으로 계산을 시킨 설정이다.
    MeshBindSettings requested_{};
    bool confirmed_ = false;
};

} // namespace rocks::editor

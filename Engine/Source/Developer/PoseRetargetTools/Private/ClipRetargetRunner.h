#pragma once

#include "ClipAssetWriter.h"
#include "LoadedClip.h"
#include "OpenedRetarget.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <PoseRetargetTools/ClipRetargetContext.h>
#include <PoseRetargetTools/ClipRetargetPlan.h>
#include <PoseRetargetTools/ClipRetargetRig.h>

namespace rocks {
class ProgressScope;
struct RetargetTemplate;
} // namespace rocks

namespace rocks::clip_retarget {

// 계획을 실행한다(RunClipRetarget). 한 번만 쓴다.
class ClipRetargetRunner {
public:
    ClipRetargetRunner(const ClipRetargetContext& context, ClipRetargetPlan& plan,
                       Allocator& allocator) noexcept;

    Result<void> Run(AssetDiagnostic* failure) noexcept;

private:
    Result<void> RunOpened(AssetDiagnostic* failure) noexcept;
    Result<void> BuildRig(AssetDiagnostic* failure) noexcept;
    Result<void> IndexItems() noexcept;

    // next부터 한 묶음을 읽고, 계산하고, 쓴다. next는 다음 묶음의 처음이 된다.
    Result<void> RunGroup(usize& next, usize groupSize, ProgressScope& progress,
                          AssetDiagnostic* failure) noexcept;
    Result<void> LoadItem(usize index) noexcept;
    Result<void> ComputeGroup(ProgressScope& progress) noexcept;
    Result<void> WriteGroup(AssetDiagnostic* failure) noexcept;
    Result<void> WriteClip(LoadedClip& clip) noexcept;
    // 새 클립이 가리킬 pose가 대상 뼈대에 없으면 더한다. 처음 한 번만 한다.
    Result<void> PrepareSkeleton(AssetDiagnostic* failure) noexcept;

    // 이번에 새로 만든 에셋을 뒤에서부터 지운다.
    void RemoveCreated() noexcept;

    // item의 기준 클립이 아직 만들어지지 않았거나 만들 수 없는지다. isLoaded이면 같은 묶음에서
    // 곧 쓸 것은 기다린다.
    bool IsBaseReady(const ClipRetargetItem& item, bool isLoaded) const noexcept;
    // 줄에 실패를 적고 알린다. 메모리가 모자란 것도 이 줄의 실패다.
    void Fail(ClipRetargetItem& item, ClipRetargetIssue issue, ErrorCode error) noexcept;

    ClipRetargetContext context_;
    ClipRetargetPlan* plan_;
    Allocator* allocator_;
    OpenedRetarget assets_;
    SharedPtr<const RetargetTemplate> template_;
    SharedPtr<const ClipRetargetRig> rig_;
    HashMap<AssetId, usize, SeededHash<AssetId>> rows_;
    Array<LoadedClip> group_;
    // 이번에 만든 줄이다.
    Array<usize> written_;
    bool isSkeletonReady_ = false;
};

} // namespace rocks::clip_retarget

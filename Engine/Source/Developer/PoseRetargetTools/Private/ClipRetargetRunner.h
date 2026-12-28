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
} // namespace rocks

namespace rocks::clip_retarget {

class CompositionAssetWriter;
class OpenedPackages;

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

    // next부터 클립 한 묶음을 읽고, 계산하고, 쓴다. next는 다음 묶음의 처음이 된다.
    Result<void> RunGroup(usize& next, usize groupSize, ProgressScope& progress,
                          AssetDiagnostic* failure) noexcept;
    Result<void> LoadItem(usize index) noexcept;
    Result<void> ComputeGroup(ProgressScope& progress) noexcept;
    // opened는 이 묶음이 연 패키지다.
    Result<void> WriteGroup(OpenedPackages& opened, AssetDiagnostic* failure) noexcept;
    // 뼈대를 저장하지 못하면 실행을 멈출 오류를 주고, 클립의 실패는 줄에 적는다.
    Result<void> WriteClip(LoadedClip& clip, AssetDiagnostic* failure) noexcept;
    // 컴포지션 하나를 만든다. 뼈대를 저장하지 못하면 실행을 멈출 오류를 주고, 그 밖의 실패는 줄에
    // 적는다.
    Result<void> RunComposition(usize index, AssetDiagnostic* failure) noexcept;
    // 새 클립의 id를 writer에 준다. 만들어지지 않은 클립이나 대상 뼈대를 쓰지 않는 클립이 있으면
    // DependencyFailed다.
    Result<void> AddClipRemaps(ClipRetargetItem& item,
                               CompositionAssetWriter& writer) const noexcept;
    // 대상 뼈대에 더한 슬롯을 계획에서 뺀다.
    void DropSavedSlots() noexcept;
    // 만든 줄로 적고, 잃은 것이 있으면 알린다.
    void NoteWritten(const LoadedClip& clip) noexcept;
    // 에셋을 충분히 읽었으면 닫은 패키지의 메모리를 거둔다.
    void CollectClosed() noexcept;
    // 새 클립이 가리킬 pose가 대상 뼈대에 없으면 더한다. 처음 한 번만 한다.
    Result<void> PrepareSkeleton(AssetDiagnostic* failure) noexcept;

    // 이번에 새로 만든 에셋을 뒤에서부터 지운다. 덮어쓴 에셋이 쓰는 클립은 남긴다.
    void RemoveCreated() noexcept;
    // item이 쓰는 줄을 RemoveCreated가 남기게 한다.
    void KeepUsed(const ClipRetargetItem& item) noexcept;

    // item의 기준 클립이 아직 만들어지지 않았거나 만들 수 없는지다. isLoaded이면 같은 묶음에서
    // 곧 쓸 것은 기다린다.
    bool IsBaseReady(const ClipRetargetItem& item, bool isLoaded) const noexcept;
    // 줄에 실패를 적고 알린다. 메모리가 모자란 것도 이 줄의 실패다.
    void Fail(ClipRetargetItem& item, ClipRetargetIssue issue, ErrorCode error) noexcept;

    ClipRetargetContext context_;
    ClipRetargetPlan* plan_;
    Allocator* allocator_;
    OpenedRetarget assets_;
    SharedPtr<const ClipRetargetRig> rig_;
    HashMap<AssetId, usize, SeededHash<AssetId>> rows_;
    Array<LoadedClip> group_;
    // 이번에 만든 줄이다.
    Array<usize> written_;
    // RemoveCreated가 남길 줄이다. 메모리가 모자라 멈출 때도 쓰므로 먼저 잡아 둔다.
    Array<bool> isKept_;
    // 실행 전체가 연 패키지다. Run 안에서만 있다.
    OpenedPackages* opened_ = nullptr;
    // 마지막으로 메모리를 거둔 뒤에 읽은 클립과 컴포지션의 수다.
    usize readAssets_ = 0;
    bool isSkeletonReady_ = false;
};

} // namespace rocks::clip_retarget

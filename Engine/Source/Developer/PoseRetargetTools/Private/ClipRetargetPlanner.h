#pragma once

#include "OpenedRetarget.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <PoseRetargetTools/ClipRetargetPlan.h>
#include <PoseRetargetTools/ClipRetargetRequest.h>

namespace rocks {
class AssetService;
}

namespace rocks::clip_retarget {

// 계획을 만든다(PlanClipRetarget). 한 번만 쓴다.
class ClipRetargetPlanner {
public:
    ClipRetargetPlanner(AssetService& service, const ClipRetargetRequest& request,
                        Allocator& allocator) noexcept;

    Result<void> Run(ClipRetargetPlan& out, AssetDiagnostic* failure) noexcept;

private:
    Result<void> CopySettings() noexcept;
    Result<void> FindSourcePose(AssetDiagnostic* failure) noexcept;
    // 두 메시에 연결해 보고 쓰지 못하는 사슬과 step을 적는다.
    Result<void> CheckRig(AssetDiagnostic* failure) noexcept;

    // 처음 보는 에셋이면 줄을 더한다.
    Result<void> AddItem(AssetId source, bool isAdded) noexcept;
    // 원본을 읽어 경로와 종류, 쓰는 클립을 적고 그 클립의 줄을 더한다.
    Result<void> ReadItem(usize index) noexcept;
    Result<void> ReadClip(usize index, ObjectHandle asset) noexcept;
    Result<void> ReadComposition(usize index, ObjectHandle asset) noexcept;

    Result<void> PlaceTarget(ClipRetargetItem& item, String& key) noexcept;
    // asset이 옮길 원본인지다. null이면 거짓이다.
    bool IsMovedSource(AssetId asset) const noexcept;
    // 따라온 클립의 자리에 있는 existing이 대상 뼈대의 클립이면 그것을 쓰기로 한다.
    Result<void> ReuseClip(ClipRetargetItem& item, AssetId existing) noexcept;
    Result<void> MarkSameTargets(Span<const String> keys) noexcept;

    // 만들 컴포지션에 필요한 슬롯을 모으고, 있으면 대상 뼈대를 저장할 수 있는지 본다.
    Result<void> CollectNewSlots(AssetDiagnostic* failure) noexcept;

    AssetService* service_;
    const ClipRetargetRequest* request_;
    Allocator* allocator_;
    OpenedRetarget assets_;
    ClipRetargetPlan plan_;
    HashMap<AssetId, usize, SeededHash<AssetId>> rows_;
};

} // namespace rocks::clip_retarget

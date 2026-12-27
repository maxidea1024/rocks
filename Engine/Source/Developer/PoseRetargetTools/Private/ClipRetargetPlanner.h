#pragma once

#include "OpenedRetarget.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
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
    // 원본을 읽어 경로와 기준 클립을 적고 기준 클립의 줄을 더한다.
    Result<void> ReadItem(usize index) noexcept;
    Result<void> ReadClip(usize index) noexcept;

    Result<void> PlaceTarget(ClipRetargetItem& item, String& key) noexcept;
    // 따라온 기준 클립의 자리에 있는 existing이 대상 뼈대의 클립이면 그것을 쓰기로 한다.
    Result<void> ReuseBase(ClipRetargetItem& item, AssetId existing) noexcept;
    Result<void> MarkSameTargets(Span<const String> keys) noexcept;

    // 기준 클립이 앞에 오도록 줄의 차례를 바꾸고, 만들 수 없는 기준 클립을 쓰는 줄을 표시한다.
    // 따라왔지만 만들 클립이 쓰지 않는 줄은 뺀다.
    Result<void> SortByBase() noexcept;
    ClipRetargetItem* FindItem(AssetId source) noexcept;

    AssetService* service_;
    const ClipRetargetRequest* request_;
    Allocator* allocator_;
    OpenedRetarget assets_;
    ClipRetargetPlan plan_;
    HashMap<AssetId, usize, SeededHash<AssetId>> rows_;
};

} // namespace rocks::clip_retarget

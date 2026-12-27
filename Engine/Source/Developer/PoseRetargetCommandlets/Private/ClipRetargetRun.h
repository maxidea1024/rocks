#pragma once

#include "ClipRetargetArguments.h"
#include "ClipRetargetChoices.h"
#include "ClipRetargetSources.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <PoseRetargetTools/ClipRetargetPlan.h>

namespace rocks::commandlet_host {

// 연 프로젝트에서 clip-retarget 한 번을 돌린다. session과 arguments는 이 객체보다 오래 산다.
class ClipRetargetRun {
public:
    ClipRetargetRun(EditSession& session, const ClipRetargetArguments& arguments,
                    CommandletOutput& output) noexcept;

    // 명령의 종료 코드다. 오류는 메모리 부족과 출력 실패다.
    Result<int32> Run() noexcept;

private:
    // 아래 단계의 반환은 ContinueCommand면 다음 단계로 가고, 아니면 명령의 종료 코드다. 그때 실패
    // 줄은 이미 썼다.
    Result<int32> FindAssets() noexcept;
    Result<int32> ReadChoices() noexcept;
    Result<int32> CollectSources() noexcept;
    Result<int32> Plan() noexcept;

    // 계획을 실행하고 표를 쓴다. --check면 표만 쓴다. 반환은 종료 코드다.
    Result<int32> Make() noexcept;
    Result<int32> Report(const ClipRetargetPlan& before) noexcept;

    EditSession& session_;
    const ClipRetargetArguments& arguments_;
    CommandletOutput& output_;
    Allocator& allocator_;
    AssetId retarget_;
    AssetId sourceMesh_;
    AssetId targetMesh_;
    ClipRetargetChoices choices_;
    ClipRetargetSources sources_;
    ClipRetargetPlan plan_;
};

} // namespace rocks::commandlet_host

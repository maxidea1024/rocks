#pragma once

#include "BakeProgressMessage.h"
#include "BakeSessionStage.h"

#include <Core/CancelToken.h>
#include <Progress/ProgressTaskHandle.h>

namespace rocks::bake_session {

// 굽기 하나를 ProgressHub에 보인다(Docs/Design/Ignis 14.16.4절). 추출하는 동안은 편집을 막으므로
// 진행 창을 띄우는 작업(Blocking)이고, 그 뒤는 단계마다 하위 작업이 있는 배경 작업이다. 진행 창은
// 최상위 작업만 보이므로 둘을 차례로 연다. 뒤 스레드에서 하는 추출은 처음부터 배경 작업이다. 보이는
// 막대는 뒤로 가지 않으므로, 고친 장면으로 다시 구울 때는 배경 작업을 새로 연다. 모두 사용자가
// 취소할 수 있다. 진행 중계가 꺼져
// 있으면(시험) 아무것도 보이지 않는다. 굽기의 결과는 진행 보고와 관계없다.
class ROCKS_IGNIS_API BakeSessionProgress {
public:
    BakeSessionProgress() noexcept = default;
    BakeSessionProgress(const BakeSessionProgress&) = delete;
    BakeSessionProgress& operator=(const BakeSessionProgress&) = delete;

    // 추출 작업을 연다. 취소는 돌려준 token으로 본다: cancel이 취소되거나 사용자가 진행 창에서
    // 취소하면 켜진다. presentation은 추출이 편집을 막으면 Blocking이다.
    CancelToken
    BeginExtract(const CancelToken& cancel,
                 ProgressPresentation presentation = ProgressPresentation::Blocking) noexcept;
    // 추출 작업을 끝내고 배경 작업을 연다. 취소는 이제 돌려준 token으로 본다. 이미 연 배경 작업이
    // 있으면 취소로 끝내고 새로 연다. 앞 token의 취소는 넘어오지 않으므로 부르기 전에 옮긴다.
    CancelToken BeginBake(const CancelToken& cancel) noexcept;

    // 단계의 작업이다. 작업이 없으면 NoProgressTask다.
    ProgressTaskId Task(BakeSessionStage stage) const noexcept {
        return stages_[static_cast<uint32>(stage)].Id();
    }

    // 배경 작업의 문구를 바꾼다.
    void ShowMessage(BakeProgressMessage message) noexcept;

    // 단계가 total 가운데 done만큼 끝났다.
    void Report(BakeSessionStage stage, uint64 done, uint64 total) noexcept;
    void FinishStage(BakeSessionStage stage) noexcept;

    // 남은 작업을 모두 끝낸다. 끝낸 최상위 작업을 돌려준다. 없으면 NoProgressTask다.
    ProgressTaskId Finish(ProgressOutcome outcome) noexcept;

private:
    // 하위 작업이 먼저 사라지게 뒤에 둔다.
    ProgressTaskHandle task_;
    ProgressTaskHandle stages_[BakeSessionStageCount];
    BakeProgressMessage message_ = BakeProgressMessage::None;
};

} // namespace rocks::bake_session

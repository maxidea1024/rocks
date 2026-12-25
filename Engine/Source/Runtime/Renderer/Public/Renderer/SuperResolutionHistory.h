#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>

// temporal super resolution 이력 벌의 수명 판단이다(Docs/Design/Renderer 54.2절 8항). 한 벌은
// 이력 색·유효도와 guide(·불확실도·깜박임·덮임 이력)이고, 프레임마다 지난 벌을 읽고 다른 벌에 쓴다.
// 되살리기(54.4절 4항)를 켜면 몇십 프레임마다 하나를 남기는 벌이 더 있다. 장치를 쓰지 않는 순수
// 함수다(텍스처는 SuperResolutionUpscaler가 만든다).
//
// 사용 예:
//   const SuperResolutionHistoryPlan plan = PlanSuperResolutionHistory(read, write, request);
//   if (plan.recreateColor) { ... }  // 쓸 벌의 이력 색·유효도를 request.historySize로 만든다
namespace rocks::render {

// 텍스처 한 벌의 상태다.
struct SuperResolutionHistoryState {
    // 끝까지 쓴 적이 있는가다. 거짓이면 나머지 칸은 뜻이 없다.
    bool valid = false;
    // 이력 색이 RGBA16Float인가(거짓이면 R11G11B10), 이력·guide에 알파가 있는가다.
    bool fullPrecision = false;
    bool alpha = false;
    // 깜박임 이력, 가는 물체의 덮임 이력(54.5절)이 있는가다.
    bool flicker = false;
    bool thinGeometry = false;
    IntVec2 historySize;
    // guide 텍스처 크기와 그 안에서 쓴 크기(그 프레임의 render 크기)다.
    IntVec2 guideExtent;
    IntVec2 guideSize;
    float preExposure = 0.0f;
};

// 이번 프레임이 바라는 것이다.
struct SuperResolutionHistoryRequest {
    IntVec2 historySize;
    IntVec2 renderSize;
    bool fullPrecision = false;
    bool alpha = false;
    bool flicker = false;
    bool thinGeometry = false;
    // 이력을 버리는 프레임인가(카메라 cut·이어지지 않는 프레임)다.
    bool reset = false;
};

// 벌의 이력을 이번 프레임이 이어 쓸 수 있는가다(쓴 적이 있고 색 형식·알파가 같다). 크기는 달라도
// 된다.
ROCKS_RENDERER_API bool
CanReadSuperResolutionHistory(const SuperResolutionHistoryState& state,
                              const SuperResolutionHistoryRequest& request) noexcept;

struct SuperResolutionHistoryPlan {
    // 읽을 벌을 쓰지 않는다(처음부터 쌓는다).
    bool reset = true;
    // 다른 이력은 잇지만 깜박임 이력은 새로 시작한다.
    bool flickerReset = false;
    // 쓸 벌에서 다시 만들 텍스처다.
    bool recreateColor = true;
    bool recreateGuide = true;
    bool recreateUncertainty = false;
    bool recreateFlicker = false;
    bool recreateCoverage = false;
    // 쓸 벌의 guide 텍스처 크기다(이력 크기가 같은 동안 줄지 않는다).
    IntVec2 guideExtent;
};

// read는 지난 프레임에 쓴 벌, write는 이번에 쓸 벌이다. write의 텍스처는 크기와 형식이 맞으면 다시
// 쓴다. 이력 크기가 바뀌어도 이력은 이어진다(UV로 읽는다). 색 형식이나 알파 전파가 바뀌면 처음부터
// 쌓는다.
ROCKS_RENDERER_API SuperResolutionHistoryPlan PlanSuperResolutionHistory(
    const SuperResolutionHistoryState& read, const SuperResolutionHistoryState& write,
    const SuperResolutionHistoryRequest& request) noexcept;

// 되살리려고 남기는 벌의 구성이다. 끄면 count가 0이고 벌은 둘이다.
struct SuperResolutionRetention {
    uint32 count = 0;
    uint32 interval = 1;

    bool operator==(const SuperResolutionRetention&) const noexcept = default;

    // 벌의 수다. 0·1은 번갈아 쓰는 벌, 2부터 남기는 벌이다(interval이 1이면 모두 차례로 쓴다).
    uint32 SlotCount() const noexcept {
        return 2 + count;
    }
};

// 벌을 쓴 차례다. 처음부터 다시 쌓을 때 새 객체로 시작한다.
struct SuperResolutionSequence {
    // 마지막으로 쓴 차례의 번호와 지금까지 쓴 수다. 수는 한 바퀴에서 멈춘다.
    uint32 frame = 0;
    uint32 length = 0;
};

struct SuperResolutionSlots {
    // 이번에 쓸 벌과 되살릴 벌이다. 되살릴 벌이 없으면 resurrects가 거짓이다.
    uint32 write = 0;
    uint32 resurrected = 0;
    bool resurrects = false;
    // 이 프레임을 쓴 뒤의 차례다.
    SuperResolutionSequence next;
};

// 설정의 수(짝수로 올림)와 간격(홀수로 올림)이다. 끄면 수가 0이다.
//   MakeSuperResolutionRetention(true, 3, 30) → {4, 31}
ROCKS_RENDERER_API SuperResolutionRetention
MakeSuperResolutionRetention(bool enabled, uint32 frameCount, uint32 frameInterval) noexcept;

// 이번 프레임이 쓸 벌과 되살릴 벌을 정한다. 앞 프레임은 언제나 마지막으로 쓴 벌이고, 쓸 벌과
// 되살릴 벌은 그 벌이 아니다. 차례를 새로 시작하는 프레임(sequence.length 0)은 벌 0(간격 1이거나
// 끔) 또는 2에 쓰므로, 읽을 앞 프레임이 있으면 부르는 쪽이 벌 1로 옮겨 둔다.
ROCKS_RENDERER_API SuperResolutionSlots PlanSuperResolutionSlots(
    const SuperResolutionRetention& retention, const SuperResolutionSequence& sequence) noexcept;

} // namespace rocks::render

#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>

// temporal super resolution 이력 두 벌의 수명 판단이다(Docs/Design/Renderer 54.2절 8항). 한 벌은
// 이력 색·유효도와 guide(·불확실도·깜박임 이력)이고, 프레임마다 지난 벌을 읽고 다른 벌에 쓴다.
// 장치를 쓰지 않는 순수 함수다(텍스처는 SuperResolutionUpscaler가 만든다).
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
    // 깜박임 이력이 있는가다.
    bool flicker = false;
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
    // 이력을 버리는 프레임인가(카메라 cut·이어지지 않는 프레임)다.
    bool reset = false;
};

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
    // 쓸 벌의 guide 텍스처 크기다(이력 크기가 같은 동안 줄지 않는다).
    IntVec2 guideExtent;
};

// read는 지난 프레임에 쓴 벌, write는 이번에 쓸 벌이다. write의 텍스처는 크기와 형식이 맞으면 다시
// 쓴다. 이력 크기가 바뀌어도 이력은 이어진다(UV로 읽는다). 색 형식이나 알파 전파가 바뀌면 처음부터
// 쌓는다.
ROCKS_RENDERER_API SuperResolutionHistoryPlan PlanSuperResolutionHistory(
    const SuperResolutionHistoryState& read, const SuperResolutionHistoryState& write,
    const SuperResolutionHistoryRequest& request) noexcept;

} // namespace rocks::render

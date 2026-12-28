// 화면이 원한 페이지를 피드백 판에 적는다(Docs/Design/VirtualTexture 4.4절 — UE VirtualTextureCommon.ush의
// FinalizeVirtualTextureFeedback). 화면 타일 하나는 옆으로 다섯 칸이다: 불투명 하나, 덧그리는 것 넷.
// 픽셀은 자기가 타일에서 고른 자리일 때만 적는다. 판의 선언은 부르는 쪽이 한다(형식 r32ui).
//
// 사용 예:
//   const VirtualTextureFeedback feedback = MakeVirtualTextureFeedback(view.feedback0, view.feedback1);
//   const uint2 pixel = uint2(position.xy) - viewRectMin;
//   if (VirtualTextureFeedbackSelects(feedback, pixel)) {
//       feedbackBoard[VirtualTextureFeedbackCell(feedback, pixel, VirtualTextureFeedbackOpaqueColumn)] = request;
//   }
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Private/Math/IntegerHash.rsh"
#include "/Engine/Shared/VirtualTextureLayout.h"

// C++ VirtualTextureFeedbackConstants(RendererShaders/VirtualTextureShaderParameters.h)를 푼 것이다.
struct VirtualTextureFeedback {
    // 화면 타일의 한 변이다. 0이면 적지 않는다.
    uint tileSize;
    // 이 프레임에 적는 픽셀의 타일 안 자리다.
    uint2 offset;
    // 모든 자리를 한 번씩 지난 횟수다.
    uint round;
    // 이 view의 첫 줄이다.
    uint firstRow;
    uint frame;
};

VirtualTextureFeedback MakeVirtualTextureFeedback(uint4 selection, uint4 board) {
    VirtualTextureFeedback feedback;
    feedback.tileSize = selection.x;
    feedback.offset = selection.yz;
    feedback.round = selection.w;
    feedback.firstRow = board.x;
    feedback.frame = board.y;
    return feedback;
}

// pixel은 view 사각형 안의 좌표다.
bool VirtualTextureFeedbackSelects(VirtualTextureFeedback feedback, uint2 pixel) {
    return feedback.tileSize != 0u && all((pixel & (feedback.tileSize - 1u)) == feedback.offset);
}

// 적을 칸이다. tileSize는 0이 아니다.
uint2 VirtualTextureFeedbackCell(VirtualTextureFeedback feedback, uint2 pixel, uint column) {
    const uint2 tile = pixel / feedback.tileSize;
    return uint2(tile.x * VirtualTextureFeedbackColumns + column, feedback.firstRow + tile.y);
}

// 물체나 픽셀마다 다른 key와 프레임을 섞은 값이다. 한 픽셀이 적는 차례는 프레임 번호의 아래 bit가 늘 같으므로, 섞은 뒤에
// 한 번 더 흩어야 고르는 것이 바퀴마다 바뀐다.
uint VirtualTextureFeedbackHash(VirtualTextureFeedback feedback, uint key) {
    return HashPcg(HashCombine(HashPcg(key), feedback.frame));
}

// 덧그리는 것의 칸이다. key는 물체마다 다른 값이다. 겹친 것들이 프레임마다 다른 자리로 흩어진다.
uint VirtualTextureFeedbackOverlayColumn(VirtualTextureFeedback feedback, uint key) {
    return VirtualTextureFeedbackOpaqueColumn + 1u +
           VirtualTextureFeedbackHash(feedback, key) % (VirtualTextureFeedbackColumns - 1u);
}

// 두 level을 섞는 view에서 둘째 level을 적을 차례인지다. 이웃한 타일이 서로 다른 쪽을 적고, 두 바퀴 뒤에는 모든 픽셀이
// 양쪽을 다 적는다.
bool VirtualTextureFeedbackTakesSecondLevel(VirtualTextureFeedback feedback, uint2 pixel) {
    const uint2 tile = pixel / max(feedback.tileSize, 1u);
    return ((feedback.frame + tile.x + tile.y + feedback.round) & 1u) != 0u;
}

// 0부터 count − 1까지의 수를 고르게 고른다. count는 0이 아니다. count마다 따로 고른 값이라, 한 픽셀이 count를 늘려 가며
// 여러 번 물어도 서로 얽히지 않는다.
uint VirtualTextureFeedbackChoice(VirtualTextureFeedback feedback, uint2 pixel, uint count) {
    return VirtualTextureFeedbackHash(feedback, HashCombine(count, pixel.x | (pixel.y << 16))) % count;
}

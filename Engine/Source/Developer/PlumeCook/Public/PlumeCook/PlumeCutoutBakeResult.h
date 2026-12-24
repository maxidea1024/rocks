#pragma once

#include <Base/Types.h>

namespace rocks {

// cutout 굽기 결과 정보다(Docs/Design/Plume 10.13.3절). 정점은 호출자 배열에 쓴다.
//
// 사용 예:
//   auto baked = BakePlumeCutout(input, vertices);
//   if (baked && baked.Value().unsupportedFormat) { /* 처리기 경고 */ }
//   if (baked && baked.Value().degenerateFrames > 0) { /* 처리기 경고 */ }
struct PlumeCutoutBakeResult {
    // 원본 형식을 굽지 않아 모든 프레임이 기본 프레임이다(UE GetFeedback "It will be ignored").
    bool unsupportedFormat = false;
    // 볼록 껍질이 끝나지 않아(반대각선 일직선 후보 — UE는 멈춘다, PUD209) 기본 사각형이 된 프레임
    // 수다.
    int32 degenerateFrames = 0;
};

} // namespace rocks

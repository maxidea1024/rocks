#pragma once

// 묶음 인스턴스 하나의 local 행렬이다(행 벡터 p·M 4×3 affine의 열 셋 —
// Docs/Design/Renderer 55.2절). 성분 i = dot(float4(p, 1), columns[i])다. 이동은
// columns[i][3]이다(cm).
//
// 스레드: 값 타입이다(동기화 없음).
namespace rocks::render {

struct RenderInstanceMatrix {
    float columns[3][4] = {
        {1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}};
};

} // namespace rocks::render

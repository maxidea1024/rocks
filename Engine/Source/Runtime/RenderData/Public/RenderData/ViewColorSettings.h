#pragma once

#include <Base/Types.h>

// view 하나의 톤 매핑 LUT 설정과 화면 fade다(Docs/Design/Renderer 51.8.2절 PP5a — CVar
// render.color.*·lut.*·hdr.aces.* 값). 렌더러는 view를 만들 때 CVar를 읽지 않으므로 호스트가
// render::FillViewColorSettings로 채운다. 기본값은 UE 기본이고 범위는 같은 이름 CVar
// 범위다(ValidateViewDesc가 거부한다).
//
// 사용 예(ACES 1.3으로, 화면을 반쯤 검게):
//   render::ViewDesc desc;
//   render::FillViewColorSettings(desc.colorSettings);
//   desc.colorSettings.tonemappingMethod = 1;
//   desc.colorSettings.acesVersion = 1;
//   desc.fade.overlayColor[3] = 0.5f;
namespace rocks::render {

struct ViewColorSettings {
    // 거짓이면 PostSettings::color와 film* 값을 기본값으로 바꾼다. LUT 텍스처는 그대로다.
    bool grading = true;
    // 표시 색을 다시 옮기는 이차식이다: 입력 0·0.5·1의 출력 값이다.
    float colorMin = 0.0f;
    float colorMid = 0.5f;
    float colorMax = 1.0f;
    // 톤 매핑 LUT와 ACES 출력 변환 LUT의 한 변이다.
    int32 lutSize = 32;
    int32 innerLutSize = 64;
    // LUT 칸의 간격이다: 0 로그, 1 PQ.
    int32 lutShaper = 0;
    // −1이면 PostColorSettings::tonemappingMethod, 0 이상이면 그 TonemappingMethod 값이다.
    int32 tonemappingMethod = -1;
    // SDR 화면이 신호를 되돌리는 곡선이다: −1 자동(Filmic sRGB, ACES BT.1886), 0 sRGB, 1 BT.1886.
    int32 sdrInverseEotf = -1;
    // ACES 판이다: 1 = 1.3, 2 = 2.0.
    int32 acesVersion = 2;
    // ACES 변환 앞에서 장면 색에 곱하는 값과, ACES 1.3이 밝은 파랑을 색역 안으로 누르는 정도다.
    float acesSceneColorMultiplier = 1.5f;
    float acesGamutCompression = 0.0f;

    bool operator==(const ViewColorSettings&) const noexcept = default;
};

// 톤 매핑한 색에 거는 화면 fade다(UE FSceneView::ColorScale·OverlayColor). 결과는
// lerp(색 × colorScale, overlayColor.rgb, overlayColor.a)다.
struct ViewFade {
    float colorScale[3] = {1.0f, 1.0f, 1.0f};
    float overlayColor[4] = {0.0f, 0.0f, 0.0f, 0.0f};

    bool operator==(const ViewFade&) const noexcept = default;
};

} // namespace rocks::render

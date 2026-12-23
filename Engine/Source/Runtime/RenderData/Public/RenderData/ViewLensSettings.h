#pragma once

#include <Base/Types.h>

// view 하나의 렌즈·필름 품질과 렌즈 왜곡 설정이다(Docs/Design/Renderer 51.7.2절 PP4 — CVar
// render.scene_color_fringe.*·film_grain.*·lens_flare.*·lens_distortion.* 값). 렌더러는 view를 만들
// 때 CVar를 읽지 않으므로 호스트가 render::FillViewLensSettings로 채운다. 기본값은 UE 기본이고
// 범위는 같은 이름 CVar 범위다(ValidateViewDesc가 거부한다).
//
// 사용 예(넓은 화각을 Panini 투영으로 편다):
//   render::ViewDesc desc;
//   render::FillViewLensSettings(desc.lensSettings);
//   desc.lensSettings.paniniDistance = 1.0f;
namespace rocks::render {

struct ViewLensSettings {
    // 0이면 색수차를 끈다.
    int32 fringeQuality = 1;
    // 0 이상이면 색수차 세기의 상한(%)이다.
    float fringeMax = -1.0f;
    bool filmGrain = true;
    // grain을 옮기는 난수가 되풀이되는 프레임 수다.
    int32 filmGrainSequenceLength = 97;
    // 0이면 lens flare를 끈다. 1–3은 장면 색의 1/8·1/4·1/2 해상도에서 만든다.
    int32 lensFlareQuality = 2;
    // 왜곡 LUT의 크기(출력 크기의 %)다.
    float distortionLutPercentage = 100.0f * 256.0f / 3840.0f;
    // 왜곡이 화면 가운데를 확대하는 만큼 render 해상도를 올리는 비율([0, 1])이다.
    float distortionAffectsScreenPercentage = 0.0f;
    // Panini 투영이다: 중심의 거리(0이면 끔, 1이면 원통 투영)와 세로선을 펴는 세기, 화면 좌우 끝을
    // 맞추는 비율([0, 1])이다.
    float paniniDistance = 0.0f;
    float paniniVerticalCompression = 0.0f;
    float paniniScreenFit = 1.0f;

    bool operator==(const ViewLensSettings&) const noexcept = default;
};

} // namespace rocks::render

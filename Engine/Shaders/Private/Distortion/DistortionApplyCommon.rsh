// 굴절 적용 PS 공용 식이다(Docs/Design/Renderer 28.4절 RS5c·28.4.1절 RS5c2 — UE
// DistortApplyScreenPS.usf의 rough refraction 없는 경로). include 전에 View 상수,
// 파라미터(distortion·sceneColorCopy 전역)와 DISTORTION_APPLY_LOAD(texture, texel, sampleIndex)를
// 둔다.
//
// 누적 offset b = (rg − ba)/4로 SceneColor 복사본을 uv + b에서 point로 표본한다(view 가장자리 texel
// 중심 밖이면 원래 uv — UE BufferBilinearUVMinMax). UE 비-rough 경로의 샘플러는 기본
// SF_Point·clamp라 floor(uv'·bufferSize)의 Load 하나다(개정 219에서 bilinear를 정정). 흐린 배경을
// 읽는 거친 굴절(53.10절)은 RoughRefractionApplyCommon.rsh이고 옮긴 자리는 여기 식을 같이 쓴다.

#ifndef DISTORTION_APPLY_COMMON_RSH
#define DISTORTION_APPLY_COMMON_RSH

// 누적 배율(UE DistortionScaleBias)이다.
#define DISTORTION_SCALE_BIAS 4.0

// 누적한 버퍼 UV offset이다.
float2 DistortionAccumulatedOffset(int2 pixel, int sampleIndex) {
    const float4 accumulated = DISTORTION_APPLY_LOAD(distortion, pixel, sampleIndex);
    return (accumulated.rg - accumulated.ba) / DISTORTION_SCALE_BIAS;
}

// 옮긴 자리의 버퍼 UV다. view 사각형을 벗어나면 옮기지 않는다.
float2 DistortionSourceUv(float2 pixelCenter, float2 offset) {
    const float2 uv = pixelCenter * invBufferSize;
    const float2 uvMin = (viewRectMin + 0.5) * invBufferSize;
    const float2 uvMax = (viewRectMin + renderSize - 0.5) * invBufferSize;
    float2 sampleUv = uv + offset;
    if (any(sampleUv < uvMin) || any(sampleUv > uvMax)) {
        sampleUv = uv;
    }

    return sampleUv;
}

// point 표본(clamp)의 texel이다. 범위 검사 뒤라 view 사각형 안이지만 float 끝값을 위해 자른다.
int2 DistortionSourceTexel(float2 sampleUv) {
    const int2 minimum = int2(viewRectMin);
    const int2 maximum = int2(viewRectMin + renderSize) - 1;
    return clamp(int2(floor(sampleUv / invBufferSize)), minimum, maximum);
}

// pixelCenter는 픽셀 중심(SV_Position 꼴), sampleIndex는 표본 번호(1표본 판은 0 — 쓰지 않는다)다.
float4 DistortionApplyShade(float2 pixelCenter, int sampleIndex) {
    const float2 offset = DistortionAccumulatedOffset(int2(pixelCenter), sampleIndex);
    const int2 texel = DistortionSourceTexel(DistortionSourceUv(pixelCenter, offset));
    return DISTORTION_APPLY_LOAD(sceneColorCopy, texel, sampleIndex);
}

#endif

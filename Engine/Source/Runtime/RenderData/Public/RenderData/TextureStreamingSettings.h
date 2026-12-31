#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 텍스처 스트리밍의 설정이다(Docs/Design/TextureStreaming 5.7.5절). Renderer가 CVar에서 만들고
// (TextureStreamingSettingsFromCVars), 호스트가 게임 lane에서 텍스처 캐시에 준다:
//
//   textures.Streamer().ApplySettings(render::TextureStreamingSettingsFromCVars());   // 프레임마다
//
// 기본값은 CVar의 기본값과 같다.
struct TextureStreamingSettings {
    // 거짓이면 모든 텍스처의 모든 mip을 올린다.
    bool enabled = true;
    // 스트리밍 텍스처와 그 밖의 텍스처가 함께 쓰는 풀(MiB)이다. 0이면 제한이 없다.
    uint32 poolMebibytes = 1000;
    // 장치 메모리의 몇 %까지 쓸지다(0–100). 0이면 장치를 보지 않고 풀 크기만 쓴다. 풀에 제한이
    // 없을 때도 보지 않는다.
    uint32 vramPercent = 70;
    // vramPercent가 남기는 양의 상한(MiB)이다.
    uint32 vramReserveMebibytes = 1024;
    // 장치에 남은 메모리가 풀보다 작으면 풀을 그만큼으로 줄인다. 거짓이면 줄이지 않는다.
    bool limitToVram = false;
    // 진행 중인 전송이 새로 만드는 텍스처를 합친 크기의 상한(MiB)이다. 1 이상이다.
    uint32 temporaryMebibytes = 50;
    // 한 프레임에 렌더 lane으로 넘기는 올림의 수와, 그 새 mip을 합친 크기(MiB)의 상한이다. 0이면
    // 없다. 상한보다 큰 텍스처도 프레임마다 하나는 올린다.
    uint32 maxUploadsPerFrame = 0;
    uint32 uploadMebibytesPerFrame = 0;
    // 계산을 시작해서 거둘 때까지의 프레임 수다. 기록 10만 개마다 하나씩 더한다. 1 이상이다.
    uint32 framesPerUpdate = 5;
    // 모든 스트리밍 텍스처에서 빼는 위쪽 mip의 수다. 지형 height·weight 맵과 멀리 있는 물체를 합친
    // 텍스처(HierarchicalLOD 그룹)에서는 빼지 않는다.
    uint32 mipBias = 0;
    // 텍스처 그룹의 최대 크기를 고르는 등급이다(5.10.2절). 품질 등급과 그 상한은 0–3이고 −1이면
    // 쓰지 않는다. 메모리 등급은 0(보통)–2(메모리가 아주 적음)다. 상한과 메모리 등급은 스트리밍하지
    // 않는 텍스처에도 듣고, 그런 텍스처는 만들 때 한 번만 본다.
    int32 groupQualityLevel = -1;
    int32 groupMaxQualityLevel = -1;
    uint32 groupMemoryTier = 0;
    // 요구 크기에 곱한다. 0보다 크다.
    float boost = 1.0f;
    // 숨은 것의 요구 크기에 곱한다(0 초과 1 이하).
    float hiddenScale = 0.5f;
    // view의 확대 배율 가운데 숨은 것에도 적용하는 최댓값이다. 1 이상이다.
    float maxHiddenBoost = 1.5f;
    // 표본 해상도(가로 texel)의 상한이다. 0이면 상한이 없다.
    float maxScreenSize = 0.0f;
    // 실패한 텍스처를 다시 읽어 보라고 한 횟수다(콘솔 명령 render.texture_streaming.retry_failed).
    // 전에 준 값과 다르면 텍스처 캐시가 실패 기록을 지운다.
    uint32 retryRequests = 0;

    friend constexpr bool operator==(const TextureStreamingSettings&,
                                     const TextureStreamingSettings&) noexcept = default;
};

} // namespace rocks::render

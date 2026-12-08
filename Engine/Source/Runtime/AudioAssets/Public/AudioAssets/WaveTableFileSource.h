#pragma once

#include <AssetRuntime/BulkData.h>
#include <Meta/Annotations.h>

// WaveTable bank File entry의 원본 소리와 처리 설정이다(Docs/Design/AudioSystem 3.57.47절 f10b —
// UE 5.8 FWaveTableSettings 대응). 원본은 임포터(AudioTools WaveTableBankImporter)가 모든 채널을
// planar float32 LE 표본 bulk로 쓰고(UE는 고른 채널 하나를 16비트 PCM으로 줄여 담는다 — Rocks는
// 줄이지 않는다, 07장), 표 만들기가 channelIndex mod sourceChannels 채널을 읽는다(편집 즉시 반영
// — f10c 리뷰). 처리(구간·정규화·fade)는 audio::BuildWaveTableFile이다. 원본 경로는 임포트 기록이
// 가진다. bank의 entries 안에만 두며 entries 전체가 EditorOnly다.
namespace rocks {

ROCKS_STRUCT()
struct WaveTableFileSource {
    ROCKS_GENERATED_BODY()

    // 원본에서 고를 채널이다(sourceChannels로 감는다 — UE `% NumChannels`).
    ROCKS_PROPERTY(Edit, Category = "File", DisplayName = "Channel Index") uint32 channelIndex = 0;
    // 원본 채널 수다(≥ 1, 임포터가 채운다 — source는 채널마다 frame 수만큼 이어 담는다).
    ROCKS_PROPERTY(DisplayOnly, Category = "File", DisplayName = "Source Channels", Min = 1)
    uint32 sourceChannels = 1;
    // 원본 표본률이다(≥ 1, 임포터가 채운다).
    ROCKS_PROPERTY(DisplayOnly, Category = "File", DisplayName = "Source Sample Rate", Min = 1)
    uint32 sourceSampleRate = 48000;
    // 모든 채널의 planar float32 LE 표본이다.
    ROCKS_PROPERTY() BulkDataRef source;
    // 원본 구간을 읽기 시작하는 위상이다([0, 1]).
    ROCKS_PROPERTY(Edit, Category = "File", Min = 0, Max = 1) float phase = 0.0f;
    // 원본 앞·뒤에서 덜어낼 비율이다([0, 1]).
    ROCKS_PROPERTY(Edit, Category = "File", Min = 0, Max = 1) float top = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "File", Min = 0, Max = 1) float tail = 0.0f;
    // 표 앞·끝 fade 비율이다([0, 1]).
    ROCKS_PROPERTY(Edit, Category = "File", DisplayName = "Fade In", Min = 0, Max = 1)
    float fadeIn = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "File", DisplayName = "Fade Out", Min = 0, Max = 1)
    float fadeOut = 0.0f;
    // 최대 절댓값으로 나눈다.
    ROCKS_PROPERTY(Edit, Category = "File") bool normalize = true;
    // 평균(DC offset)을 뺀다.
    ROCKS_PROPERTY(Edit, Category = "File", DisplayName = "Remove Offset")
    bool removeOffset = false;
};

} // namespace rocks

#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <Core/Containers/Array.h>

// ImpulseResponse 임포터다(Docs/Design/AudioSystem 3.56.4절, UE UAudioImpulseResponseFactory 대응).
// 오디오 원본(WAV·AIFF·FLAC·Ogg Vorbis·Ogg Opus·MP3 — 손실 원본도 받는다)을 SoundClip 임포터와 같은
// 디코더로 풀어 float32 planar bulk와 임포트 결과 필드(채널·rate·frame)를 쓴다. 사용자 설정
// (normalizationVolumeDb·trueStereo)은 건드리지 않는다. 자동 정규화는 없다(UE와 같다).
// 같은 확장자의 기본은 SoundClip 임포터라 `--importer=impulse_response`로 고른다(확장자마다 기본
// 하나).
//
// 경고: 표본이 [−1, 1] 밖 SourceSamplesOutOfRange, 손실 원본의 앞 지연을 자르지 못함(LAME tag 없는
// MP3) SourcePrimingUnknown, 모르는 chunk IgnoredSourceChunks, 배치 밖 채널 마스크
// UnsupportedSourceFormat(표준 순서로 받음).
//
// 사용 예(제품 호스트 — 사운드 임포터와 한 묶음으로 등록):
//   ImpulseResponseImporter impulseImporter;
//   (void)RegisterImpulseResponseImporter(&impulseImporter, table, tokens);
namespace rocks {

inline constexpr StringView ImpulseResponseImporterName = "impulse_response";
inline constexpr uint32 ImpulseResponseImporterVersion = 1;

class ROCKS_AUDIOTOOLS_API ImpulseResponseImporter final : public AssetImporter {
public:
    ImpulseResponseImporter() noexcept;

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    // 디코드 → 채널 순서(clip 배치) → float32 planar bulk·필드. 오류: 디코드 실패 InvalidSource·
    // UnsupportedSourceFormat 진단, 채널이 1·2·4·6·8이 아님(AIFF 다채널 포함) InvalidSetting 진단,
    // 할당 실패.
    Result<void> Import(AssetImportContext& context) noexcept override;

private:
    AssetImporterInfo info_;
};

// state(ImpulseResponseImporter*)를 table에 등록하고 토큰을 tokens에 둔다. 오류: null state
// InvalidArgument, 등록 오류(ImpulseResponse 타입이 등록되지 않았으면 NotFound), 할당 실패.
ROCKS_AUDIOTOOLS_API Result<void>
RegisterImpulseResponseImporter(void* state, AssetImporterTable& table,
                                Array<AssetImporterRegistration>& tokens) noexcept;

} // namespace rocks

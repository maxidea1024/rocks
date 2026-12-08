#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <Core/Containers/Array.h>

// WaveTable bank File entry 원본 임포터다(Docs/Design/AudioSystem 3.57.47절 f10c — UE 5.8
// WaveTableEditor FileUtilities::LoadPCMChannel 대응). 원본 소리(WAV·AIFF·FLAC·Ogg Vorbis·Ogg
// Opus·MP3)를 SoundClip 임포터와 같은 디코더로 풀어 모든 채널(파일 채널 순서)을 planar float32 LE
// bulk로 file.source에 쓰고 sourceChannels·sourceSampleRate를 채운다. 줄이지 않는다(UE는 고른 채널
// 하나를 16비트 PCM으로). 채널 고르기(channelIndex mod sourceChannels)와 표는 표 만들기(에디터
// RebuildTables·쿠킹 처리기) 몫이라 Channel Index 편집이 재임포트 없이 반영된다. 원본 경로는 임포트
// 기록이 가진다(에셋에 쓰지 않는다).
//
// 원본 역할은 `entry:<n>`(n = entry 색인, 10진·앞 0 없음·< MaxWaveTableBankEntries)이고 원본마다
// 하나다. 색인이 entries 수 이상이면 entry를 더한다(사이 entry는 기본값). 새로 더한 entry 중
// 원본을 받은 것만 curve = File이고, 기존 entry의 사용자 설정(curve·처리 설정·channelIndex·
// bitDepth)은 둔다. 모든 원본을 먼저 풀어 하나라도 실패하면 bank를 건드리지 않는다.
// 같은 확장자의 기본은 SoundClip 임포터라 `--importer=wave_table_bank`로 고른다.
//
// 경고: 손실 원본의 앞 지연을 자르지 못함 SourcePrimingUnknown, 모르는 chunk
// IgnoredSourceChunks(SoundClip과 같다).
//
// 사용 예(제품 호스트 — 사운드 임포터와 한 묶음으로 등록, 명령):
//   WaveTableBankImporter bankImporter;
//   (void)RegisterWaveTableBankImporter(&bankImporter, table, tokens);
//   import --importer=wave_table_bank --source.entry:0=Saw.wav --source.entry:1=Pad.flac ...
namespace rocks {

inline constexpr StringView WaveTableBankImporterName = "wave_table_bank";
inline constexpr uint32 WaveTableBankImporterVersion = 1;
// 원본 역할 접두다(`entry:<색인>`).
inline constexpr StringView WaveTableBankEntryRolePrefix = "entry:";

class ROCKS_AUDIOTOOLS_API WaveTableBankImporter final : public AssetImporter {
public:
    WaveTableBankImporter() noexcept;

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    // 원본마다 디코드 → 채널 고르기 → float32 bulk → entry 필드. 오류: 역할이 `entry:<n>` 규칙
    // 밖 InvalidImportOption 진단·InvalidArgument, 디코드 실패(유한하지 않은 float 표본 포함)
    // InvalidSource·UnsupportedSourceFormat 진단(DecodeImportSource), 채널·frame 0 InvalidSource
    // 진단·InvalidArgument, frame이 u32 초과 InvalidSource 진단·CorruptData, 출력·entry 더하기·할당
    // 실패.
    Result<void> Import(AssetImportContext& context) noexcept override;

private:
    AssetImporterInfo info_;
    StringView prefixes_[1] = {WaveTableBankEntryRolePrefix};
};

// state(WaveTableBankImporter*)를 table에 등록하고 토큰을 tokens에 둔다. 오류: null state
// InvalidArgument, 등록 오류(WaveTableBank 타입이 등록되지 않았으면 NotFound), 할당 실패.
ROCKS_AUDIOTOOLS_API Result<void>
RegisterWaveTableBankImporter(void* state, AssetImporterTable& table,
                              Array<AssetImporterRegistration>& tokens) noexcept;

} // namespace rocks

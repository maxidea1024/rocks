#pragma once

#include <AssetRuntime/BulkData.h>
#include <AssetRuntime/Package.h>
#include <AudioAssets/SoundClip.h>
#include <AudioAssets/WaveTableBankData.h>
#include <AudioAssets/WaveTableBankEntry.h>
#include <AudioAssets/WaveTableBankTypes.h>
#include <Base/Compiler.h>
#include <Object/StructRefArray.h>

// WaveTable bank 에셋이다(Docs/Design/AudioSystem 3.57.47절 f10b — UE 5.8 UWaveTableBank 대응).
// entry마다 표 하나를 곡선·곡선 에셋·원본 소리로 만든다. 필드는 셋으로 나뉜다.
// - 재생 설정(sampleMode·sampleRate·bipolar): 에디터·쿠킹 패키지가 같다.
// - 에디터 설정(resolution·entries — EditorOnly): 표를 만드는 데만 쓰고 쿠킹 패키지에는 없다.
// - 쿠킹 결과(tables): 쿠킹 처리기(AudioTools WaveTableBankCookProcessor)가 구운 표 bulk다. 에디터
//   패키지에서는 비어 있다.
// 실행 데이터는 에디터에서 RebuildTables, 쿠킹 실행에서 LoadTables로 올리고 MakeRef로 쥔다.
// 쿠킹 실행의 LoadTables는 호스트가 bank 패키지를 연 뒤 부른다(SoundGraph 프로그램 LoadProgram·
// IR LoadSamples와 같다 — 엔진 도우미 없음). 그래프 재생 스냅숏(SoundGraph 에셋 waveTableBanks)은
// 표가 올라와 있어야 만든다(없으면 NotReady).
//
// 사용 예(에디터 — 편집 뒤 표를 다시 만든다):
//   (void)bank.RebuildTables(allocator, registry, access, &ReadPackageBulk, package);
//   auto ref = bank.MakeRef();   // 표를 복사하지 않는 불변 참조
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다. 참조는 불변이라 어느 스레드에서나
// 읽는다.
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API WaveTableBank final : public Asset {
    ROCKS_GENERATED_BODY()

public:
#if ROCKS_WITH_EDITOR_DATA
    explicit WaveTableBank(Allocator& allocator) noexcept : entries(allocator) {
    }
#else
    explicit WaveTableBank(Allocator& allocator) noexcept {
        (void)allocator;
    }
#endif

    // --- 재생 설정 ---

    ROCKS_PROPERTY(Edit, Category = "WaveTable", DisplayName = "Sample Mode")
    WaveTableBankSampleMode sampleMode = WaveTableBankSampleMode::FixedResolution;
    // FixedSampleRate 표본률이다([1, 48000] — UE SampleRate).
    ROCKS_PROPERTY(Edit, Category = "WaveTable", DisplayName = "Sample Rate", Min = 1, Max = 48000,
                   ShowIf = "sampleMode == WaveTableBankSampleMode::FixedSampleRate")
    uint32 sampleRate = DefaultWaveTableBankSampleRate;
    // 참이면 표 값은 [−1, 1], 거짓이면 [0, 1]이다(UE bBipolar).
    ROCKS_PROPERTY(Edit, Category = "WaveTable") bool bipolar = true;

    // --- 쿠킹 결과 ---

    // 구운 표 bulk(WaveTableBankData.h 형식)다. 에디터 패키지에서는 비어 있다.
    ROCKS_PROPERTY() BulkDataRef tables;

#if ROCKS_WITH_EDITOR_DATA
    // --- 에디터 설정 ---

    // FixedResolution 해상도다(UE Resolution).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "WaveTable",
                   ShowIf = "sampleMode == WaveTableBankSampleMode::FixedResolution")
    WaveTableBankResolution resolution = WaveTableBankResolution::R256;
    // 최대 MaxWaveTableBankEntries(256)다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "WaveTable", MaxElements = 256)
    StructRefArray<WaveTableBankEntry> entries;
#endif

    // 실행 데이터를 바꾼다(메모리 생성 — 시험). null은 지움이다. 이미 준 참조는 앞 데이터를 쓴다.
    void SetData(WaveTableBankRef data) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 설정에서 표를 다시 만들어 올린다(BuildWaveTableBankData). 실패하면 앞 데이터를 둔다.
    Result<void> RebuildTables(Allocator& allocator, ObjectRegistry& registry,
                               const ObjectAccessContext& access, SoundBulkReader reader,
                               void* context) noexcept;
#endif

    // tables bulk를 읽어 올린다(쿠킹 실행 — reader는 그 패키지의 bulk byte를 준다). 같은 bulk
    // 내용·재생 설정으로 이미 올렸으면 아무것도 하지 않는다. 오류: bulk 없음·reader null NotReady,
    // 재생 설정 범위 밖 InvalidArgument, DecodeWaveTableBankTables의 오류, reader 오류. 실패하면 앞
    // 데이터를 둔다.
    Result<void> LoadTables(Allocator& allocator, SoundBulkReader reader, void* context) noexcept;

    // 올린 데이터다(없으면 null).
    const WaveTableBankRef& Data() const noexcept {
        return loaded_;
    }

    // 그래프·재생이 쥘 참조다(올린 데이터 그대로 — 같은 데이터면 같은 참조). 오류: 데이터
    // 없음(올리기 전) NotReady.
    Result<WaveTableBankRef> MakeRef() const noexcept;

private:
    ROCKS_NATIVE() WaveTableBankRef loaded_;
    // LoadTables로 올린 bulk(그 밖이면 빈 값)와 그때의 재생 설정이다.
    ROCKS_NATIVE() BulkDataRef loadedBulk_;
    ROCKS_NATIVE() WaveTableBankSampleMode loadedMode_ = WaveTableBankSampleMode::FixedResolution;
    ROCKS_NATIVE() uint32 loadedRate_ = 0;
    ROCKS_NATIVE() bool loadedBipolar_ = true;
};

#if ROCKS_WITH_EDITOR_DATA
// bank 설정으로 실행 데이터를 만든다(에디터 RebuildTables와 쿠킹 처리기가 같이 쓴다). entry마다
// 표본 수(audio::WaveTableEntrySamples)만큼 곡선(audio::BuildWaveTableCurve) 또는 원본
// 소리(audio::BuildWaveTableFile)로 표를 만들고 entry bitDepth로 담는다.
// - Shared는 shared 곡선 에셋, Custom은 custom(FloatCurveSource — 곡선 에셋 참조가 있으면 그
//   곡선)을 평가한다. 곡선은 결정적 평가(EvaluateDeterministic — 쿠킹 byte)다. 키 없는 인라인
//   Custom 곡선은 직선 y = x다(UE 기본 키 (0, 0)·(1, 1)).
// - File은 reader로 file.source bulk(float32 LE)를 읽는다.
// 오류: 재생 설정·해상도·entry 값 범위 밖·entry > MaxWaveTableBankEntries·Shared 참조 없음·표본 수
// 0 또는 상한 초과 InvalidArgument, File entry가 있는데 reader null·source 없음 NotReady, source가
// 4 byte 배수가 아니거나 유한하지 않은 표본 CorruptData, 곡선 에셋 Resolve 오류, reader 오류, 할당
// 실패 OutOfMemory.
ROCKS_AUDIOASSETS_API Result<WaveTableBankRef>
BuildWaveTableBankData(const WaveTableBank& bank, Allocator& allocator, ObjectRegistry& registry,
                       const ObjectAccessContext& access, SoundBulkReader reader,
                       void* context) noexcept;
#endif

} // namespace rocks

#pragma once

#include <Audio/WaveTable.h>
#include <Audio/WaveTableBuild.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>

// WaveTable bank 실행 데이터다(Docs/Design/AudioSystem 3.57.47절 f10b — UE 5.8
// FWaveTableBankAssetProxy 대응). 만든 뒤 바꾸지 않는 표 목록과 재생 설정이다. 에디터는 bank
// 설정으로 만들고(WaveTableBank::RebuildTables), 쿠킹 실행은 `tables` bulk를 읽어
// 만든다(LoadTables). 그래프 노드는 WaveTableBankRef로 쥐고 오디오 스레드에서 읽는다(불변이라 잠금
// 없음).
//
// `tables` bulk 형식(little-endian): magic `RWTB`(u32)·판(u32 1)·표 수(u32), 표마다 비트
// 깊이(u8 — 0 Pcm16, 1 Float)·0 세 byte·표본 수(u32)·finalValue(f32)·표본 byte(4 byte 배수로 0
// 채움).
namespace rocks {

// `tables` bulk 머리다.
inline constexpr uint32 WaveTableBankTablesMagic = 0x42545752u;
inline constexpr uint32 WaveTableBankTablesVersion = 1;

class ROCKS_AUDIOASSETS_API WaveTableBankData {
public:
    explicit WaveTableBankData(Allocator& allocator) noexcept : tables(allocator) {
    }

    uint32 Count() const noexcept {
        return static_cast<uint32>(tables.Size());
    }

    // index(< Count) 표의 view다(데이터보다 오래 쓰지 않는다).
    audio::WaveTableView Table(uint32 index) const noexcept {
        return tables[index].View();
    }

    audio::WaveTableSampleMode sampleMode = audio::WaveTableSampleMode::FixedResolution;
    // FixedSampleRate의 표본률이다(FixedResolution은 0 — 장치 표본률로 재생한다).
    uint32 sampleRate = 0;
    bool bipolar = true;
    Array<audio::WaveTableData> tables;
};

// 그래프·재생이 쥐는 불변 bank다.
using WaveTableBankRef = SharedPtr<const WaveTableBankData>;

// 표 목록을 `tables` bulk byte로 쓴다(out을 바꾼다). 오류: 할당 실패 OutOfMemory.
ROCKS_AUDIOASSETS_API Result<void> EncodeWaveTableBankTables(const WaveTableBankData& data,
                                                             Array<uint8>& out) noexcept;

// `tables` bulk byte를 읽어 재생 설정과 함께 데이터를 만든다. 오류: 머리·판·길이·비트 깊이가 맞지
// 않거나 표 수 > MaxWaveTableBankEntries·표본 수 > MaxWaveTableEntrySamples·유한하지 않은
// finalValue·Float 표본 CorruptData, 할당 실패 OutOfMemory.
ROCKS_AUDIOASSETS_API Result<WaveTableBankRef>
DecodeWaveTableBankTables(Allocator& allocator, Span<const uint8> bytes,
                          audio::WaveTableSampleMode sampleMode, uint32 sampleRate,
                          bool bipolar) noexcept;

} // namespace rocks

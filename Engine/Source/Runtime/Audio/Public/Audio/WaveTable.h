#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

// WaveTable 표 데이터다(Docs/Design/AudioSystem 3.57.47절 f10a — UE 5.8 WaveTable 플러그인
// FWaveTableData·FWaveTableView 대응). 표는 한 주기(또는 한 번 재생할 구간)의 표본 열과, 표 끝 뒤
// 값 finalValue로 이루어진다. 표본은 Pcm16(int16, 값 = v / 32767) 또는 Float(float32)로 둔다.
// sampler(WaveTableSampler.h)·bank 에셋·그래프 노드가 이 view로 표를 읽는다.
//
// 사용 예:
//   WaveTableData table(allocator);
//   const float samples[] = {0.0f, 1.0f, 0.0f, -1.0f};
//   (void)table.Assign(WaveTableBitDepth::Pcm16, Span<const float>(samples), 0.0f);
//   const WaveTableView view = table.View();
//   const float second = view.Sample(1);   // 1.0
namespace rocks::audio {

// 표본 형식이다(UE EWaveTableBitDepth PCM_16·IEEE_Float).
enum class WaveTableBitDepth : uint8 {
    Pcm16,
    Float
};

inline constexpr uint32 WaveTableBitDepthCount = 2;

// Pcm16 정규화 값이다(UE TNumericLimits<int16>::Max()).
inline constexpr float WaveTablePcm16Max = 32767.0f;

// 표 하나의 표본 수 상한이다(2^22 — 3.57.47절).
inline constexpr uint32 MaxWaveTableEntrySamples = 1u << 22;

// 표본 형식의 표본 하나 byte 수다.
constexpr uint32 WaveTableSampleBytes(WaveTableBitDepth bitDepth) noexcept {
    return bitDepth == WaveTableBitDepth::Pcm16 ? 2u : 4u;
}

// float → Pcm16 변환이다(UE ArrayFloatToPcm16 — [−1, 1]로 자른 뒤 32767을 곱해 0 쪽으로 버린다).
ROCKS_AUDIO_API int16 WaveTableFloatToPcm16(float value) noexcept;

// 표 읽기 view다. data는 count개 표본(bitDepth 형식, 그 형식 정렬)을 가리키며 view보다 오래 살아야
// 한다. count 0은 빈 표다.
struct WaveTableView {
    const void* data = nullptr;
    uint32 count = 0;
    WaveTableBitDepth bitDepth = WaveTableBitDepth::Float;
    float finalValue = 0.0f;

    bool IsEmpty() const noexcept {
        return count == 0;
    }

    // index(< count) 표본의 정규화 값이다.
    float Sample(uint32 index) const noexcept {
        if (bitDepth == WaveTableBitDepth::Pcm16) {
            return static_cast<float>(static_cast<const int16*>(data)[index]) / WaveTablePcm16Max;
        }

        return static_cast<const float*>(data)[index];
    }
};

// 표를 소유하는 데이터다. 처음은 빈 Float 표다.
class ROCKS_AUDIO_API WaveTableData {
public:
    explicit WaveTableData(Allocator& allocator) noexcept;

    // 정규화 표본으로 표를 채운다(Pcm16이면 WaveTableFloatToPcm16로 바꾼다).
    // 오류: 표본 수 > MaxWaveTableEntrySamples·유한하지 않은 표본이나 finalValue InvalidArgument,
    // OutOfMemory(표는 그대로).
    Result<void> Assign(WaveTableBitDepth bitDepth, Span<const float> samples,
                        float finalValue) noexcept;

    // 저장 byte(bitDepth 형식, little-endian)로 표를 채운다(쿠킹 bulk 읽기).
    // 오류: byte 수가 표본 크기의 배수가 아니거나 표본 수 상한 초과·유한하지 않은 finalValue
    // InvalidArgument, OutOfMemory(표는 그대로).
    Result<void> AssignBytes(WaveTableBitDepth bitDepth, Span<const uint8> bytes,
                             float finalValue) noexcept;

    WaveTableView View() const noexcept;

    WaveTableBitDepth BitDepth() const noexcept {
        return bitDepth_;
    }

    uint32 Count() const noexcept {
        return count_;
    }

    float FinalValue() const noexcept {
        return finalValue_;
    }

    // 저장 byte다(count·표본 크기).
    Span<const uint8> Bytes() const noexcept;

private:
    // 표본은 float 단위로 잡아 두 형식 모두 정렬을 맞춘다.
    Array<float> storage_;
    uint32 count_ = 0;
    WaveTableBitDepth bitDepth_ = WaveTableBitDepth::Float;
    float finalValue_ = 0.0f;
};

} // namespace rocks::audio

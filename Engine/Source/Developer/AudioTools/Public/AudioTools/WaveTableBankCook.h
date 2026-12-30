#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AudioAssets/WaveTableBank.h>

// WaveTable bank 쿠킹 처리기다(Docs/Design/AudioSystem 3.57.47절 f10b — UE는 쿠킹 때 곡선을 표로
// 굽는다, CacheCurve). 에디터 설정(entries·resolution)으로 표를 만들어(BuildWaveTableBankData)
// tables bulk에 싣고 쿠킹 패키지를 쓴다(EditorOnly 설정은 writer가 뺀다). 쿠킹 값은 지역에 만든 뒤
// 객체 필드와 교환해 쓰고 다시 교환한다(실패해도 에디터 객체는 원래 값이다). 표 만들기는 빠르고
// 결정적이라 너겟을 쓰지 않는다 — 표 만들기 규칙이나 tables 형식이 바뀌면 처리기 버전 Guid를
// 바꾼다. 곡선 에셋은 Build 의존 hook(WaveTableBankAssetHooks)이 보고한다.
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   WaveTableBankCookProcessor bankCook;
//   context.cookProcessors = {&RegisterWaveTableBankCookProcessor, &bankCook};
namespace rocks {

// 처리기 정체성이다(버전 1: AU10f10b 첫 판).
inline constexpr NuggetProcessorId WaveTableBankCookProcessorId{
    Guid{0x524f434b57544243ull, 0x0000000000000001ull},
    Guid{0x524f434b57544256ull, 0x0000000000000001ull}};

// Cook 오류(진단 코드 — 오류):
// - 대표 객체가 WaveTableBank가 아님 TypeMismatch — TypeMismatch.
// - 설정 범위 밖·Shared 참조 없음·표본 수 0 또는 상한 초과 InvalidSetting — InvalidArgument.
// - File 원본 없음 InvalidSource — NotReady, 원본 손상 InvalidSource — CorruptData.
// - 곡선 에셋 Resolve·bulk 읽기·쓰기 오류(None — 그 오류), 할당 실패 OutOfMemory.
class ROCKS_AUDIOTOOLS_API WaveTableBankCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return WaveTableBankCookProcessorId;
    }

    Result<void> Cook(CookContext& context) const noexcept override;
};

// 쿠킹 처리기 등록이다(state = WaveTableBankCookProcessor*, 명령 동안 산다). 오류: null state
// InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_AUDIOTOOLS_API Result<void>
RegisterWaveTableBankCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks

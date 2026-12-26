#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Result.h>

// GameFeatureData 쿠킹 처리기다(Docs/Design/ModularGameplay 6.3절). 등록할 때와 같은 검사
// (ValidateGameFeatureData)를 쓰기 전에 한다. 켤 수 없는 기능은 게임이 아니라 쿠킹에서 드러난다.
// 문제가 없으면 기본 쓰기 그대로다.
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   GameFeatureDataCookProcessor feature;
//   if (auto registered = RegisterGameFeatureDataCookProcessor(&feature, table); !registered) {
//       return registered;
//   }
//
// 스레드: Cook은 쿠킹 실행기 스레드(Registry 소유 스레드)다.
namespace rocks {

// 처리기 정체성이다(출력 의미가 바뀌면 버전 Guid를 바꾼다).
inline constexpr NuggetProcessorId GameFeatureDataCookProcessorId{
    Guid{0x524f434b47464443ull, 0x0000000000000001ull},
    Guid{0x524f434b47464456ull, 0x0000000000000001ull}};

// GameFeatureData에 등록한다. Cook 오류(진단은 context.failure): 데이터의 문제
// InvalidGameFeatureData(error InvalidArgument — 이유는 Log Error 한 줄), 대표 에셋이 없거나 다른
// 타입이면 그 오류, 쓰기 오류.
class ROCKS_GAMEFEATURESCOOK_API GameFeatureDataCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return GameFeatureDataCookProcessorId;
    }

    Result<void> Cook(CookContext& context) const noexcept override;

    // 기능은 원본 경로 `/<기능>/<기능>`으로 데이터를 찾으므로 언어별 에셋 판을 가질 수 없다.
    bool AcceptsLocalizedVariants() const noexcept override {
        return false;
    }
};

// 쿠킹 처리기 등록이다(state = GameFeatureDataCookProcessor*, 명령 동안 산다). 오류: null state
// InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_GAMEFEATURESCOOK_API Result<void>
RegisterGameFeatureDataCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks

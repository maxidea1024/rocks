#pragma once

#include <LevelAssetsEditor/LevelComponentDataCooker.h>

namespace rocks {

// FoliageCellComponent의 레벨 componentData 행 쿠커다(Docs/Design/Foliage 8.8절). 편집 데이터에서
// 게임이 읽는 인스턴스(FoliageCookedCellData)를 만든다.
//
// - 프로젝트에 없거나 식생 타입이 아닌 에셋의 묶음은 비우고 Warning을 남긴다. 번호는 칸의 타입
//   표와 맞춘다.
// - 그래픽 backend가 없는 프로필(전용 서버)에서는 충돌이 없는 타입의 묶음을 비운다.
// - 남은 인스턴스도 알릴 것도 없으면 행을 내지 않는다.
//
// 사용 예:
//   FoliageCellDataCooker cooker;
//   auto added = levelCook.AddComponentDataCooker(
//       GeneratedType<FoliageCellComponent>::Id(), cooker);
//
// 스레드: 쿠킹 실행기 스레드 전용이다.
class ROCKS_FOLIAGETOOLS_API FoliageCellDataCooker final : public LevelComponentDataCooker {
public:
    // 쿠킹 byte의 판을 쓴다.
    Result<void> WriteLevelKey(NuggetKeyWriter& writer, const AssetIndexEntry& level,
                               const AssetIndex& index) const noexcept override;

    // embedded가 의존하는 식생 타입마다 지문을 쓴다. 타입의 충돌과 있고 없음이 행을 바꾼다.
    Result<void> WriteEmbeddedLevelKey(NuggetKeyWriter& writer, const AssetIndexEntry& embedded,
                                       const AssetIndex& index) const noexcept override;

    // 칸 번호와 타입마다의 지문을 쓴다. 오류: 노드를 읽지 못함, 할당 실패.
    Result<void> WriteComponentKey(NuggetKeyWriter& writer,
                                   const LevelComponentCookInput& input) const noexcept override;

    // 오류: 편집 byte 손상 CorruptData, 새 판 Unsupported, 노드를 읽지 못함, 전용 서버 프로필에서
    // 타입의 패키지를 열거나 읽지 못함, 할당 실패.
    Result<void> CookComponent(CookContext& context, const LevelComponentCookInput& input,
                               Array<uint8>& out) const noexcept override;

    // 비운 묶음 가운데 타입이 없는 것을 알린다. 너겟을 다시 쓴 쿠킹에서도 알린다.
    Result<void> ReportCooked(CookContext& context, const LevelComponentCookInput& input,
                              Span<const uint8> bytes) const noexcept override;
};

} // namespace rocks

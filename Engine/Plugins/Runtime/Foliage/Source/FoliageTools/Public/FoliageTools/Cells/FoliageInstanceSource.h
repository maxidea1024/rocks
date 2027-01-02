#pragma once

#include <LevelAssetsEditor/SavedInstanceSource.h>

namespace rocks {

// FoliageCellComponent에 저장한 식생을 메시의 인스턴스로 내는 소스다(Docs/Design/Foliage 8.9절).
// 조명 굽기가 쓴다. FoliageTools 모듈이 SavedInstanceSourceRegistry에 올리므로 직접 만들 일은 없다.
//
// - 묶음은 (식생 타입, 메시 조각, 조각의 변환)마다 하나다. 번호는 식생 번호(FoliageInstance::id)다.
// - 게임이 놓은 것이 아니라 저장한 식생을 모두 낸다. 밀도 배율과 그리는 거리는 보지 않고, 줄어드는
//   타입인지를 깃발로 알린다.
// - Actor를 놓는 타입은 묶음이 없다. 놓은 Actor가 레벨에 저장되어 있다.
// - 열지 못하거나 값이 틀린 타입은 Warning을 남기고 뺀다.
//
// 스레드: World를 소유한 스레드 전용이다.
class ROCKS_FOLIAGETOOLS_API FoliageInstanceSource final : public SavedInstanceSource {
public:
    // input.component는 FoliageCellComponent다. 오류: 다른 타입이거나 없어진 컴포넌트는 그 조회
    // 오류, 할당 실패.
    Result<void> ListGroups(const SavedInstanceInput& input,
                            SavedInstanceGroups& out) const noexcept override;

    // 오류: SavedInstanceSource와 같다. 타입 에셋이 바뀌어 그 조각이 없어졌어도 NotReady다.
    Result<void> ReadInstances(const SavedInstanceInput& input, const SavedInstanceGroup& group,
                               uint32 first, uint32 count,
                               SavedInstances& out) const noexcept override;
};

} // namespace rocks

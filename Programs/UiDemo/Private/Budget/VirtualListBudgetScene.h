#pragma once

#include "BudgetRowSource.h"
#include "BudgetScene.h"

#include <Core/Memory/UniquePtr.h>

namespace rocks::ui::budget {

// VirtualList의 보기 종류다(고정 높이 목록·고정 높이 트리·잰 높이 목록).
enum class VirtualListKind : uint8 {
    List,
    Tree,
    MeasuredList,
    Count
};

inline constexpr uint32 VirtualListKindCount = static_cast<uint32>(VirtualListKind::Count);
// item 수 셋이다(100·1만·100만 — 50.2절). 판정은 가장 작은 것과 가장 큰 것을 비교한다.
inline constexpr uint32 VirtualListSizes[] = {100, 10000, 1000000};
inline constexpr uint32 VirtualListSizeCount = 3;
// 행 높이(논리 화소)다 — 프레임마다 이만큼 스크롤한다.
inline constexpr float VirtualListRowHeight = 20.0f;

// VirtualList 장면이다(Docs/Design/UiToolkit 50.2절 — 비용 비례). 경우는 보기 종류 × item 수이고
// (번호 = 종류 × 3 + 크기), 경우마다 창을 채운 보기 하나가 프레임마다 한 줄씩 스크롤한다(끝에
// 닿으면 처음부터). 트리는 모두 펼친 상태다. 판정은 실행기가 같은 종류의 크기끼리 비교한다.
class VirtualListBudgetScene final : public BudgetScene {
public:
    uint32 CaseCount() const noexcept override;
    StringView CaseName(uint32 caseIndex) const noexcept override;
    Result<SharedPtr<Element>> Build(BudgetSceneContext& context,
                                     uint32 caseIndex) noexcept override;
    Result<void> Update(uint64 frame) noexcept override;
    ListView* CountedView() const noexcept override;
    uint32 ComparisonGroup() const noexcept override;

    static VirtualListKind KindOf(uint32 caseIndex) noexcept;
    static uint32 ItemsOf(uint32 caseIndex) noexcept;
    // 경우 이름이다(Widget 판도 같은 이름 — 결과 파일이 장면마다 따로다).
    static StringView NameOf(uint32 caseIndex) noexcept;
    // frame의 스크롤 위치다(프레임마다 한 줄씩 삼각파 — 배치 전이면 0). Widget 판도 쓴다.
    static double ScrollOffsetAt(const ListView& view, uint64 frame) noexcept;

private:
    UniquePtr<BudgetRowSource> source_;
    SharedPtr<ListView> view_;
};

} // namespace rocks::ui::budget

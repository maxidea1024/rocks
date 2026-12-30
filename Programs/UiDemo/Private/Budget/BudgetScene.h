#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include "BudgetResult.h"
#include <UiCore/Styles/FontStyle.h>

namespace rocks::ui {

class Application;
class Element;
class FontText;
class ListView;
class TextShaper;

} // namespace rocks::ui

namespace rocks::ui::budget {

// 예산 장면의 글꼴이다(Docs/Design/UiToolkit 50.2절 — 도구 글꼴, 기본 크기).
inline constexpr FontStyle BudgetFont{Typeface::Regular, 10.0f};
// 장면 갱신이 기준으로 삼는 프레임 빈도다(실제 시계를 기다리지 않는다 — 50.2절).
inline constexpr uint64 BudgetFramesPerSecond = 60;

// 장면이 짓는 데 쓰는 것이다. app은 장면을 단 창의 Application이다(메뉴 막대처럼 창에 붙는 부품).
struct BudgetSceneContext {
    Allocator& allocator;
    FontText& font;
    SharedPtr<TextShaper> shaper;
    Application* app = nullptr;
};

// 예산 측정 장면이다(Docs/Design/UiToolkit 50.2절 "장면"). 한 장면이 경우 여럿(VirtualList의 보기
// 종류 × item 수)을 가질 수 있고, 실행기가 경우마다 Build → 데움·측정 Update를 돈다. 모든 갱신은
// 프레임 번호로 정한다.
class BudgetScene {
public:
    virtual ~BudgetScene() noexcept = default;

    virtual uint32 CaseCount() const noexcept;
    // 결과 JSON·로그의 경우 이름이다(정적 문자열).
    virtual StringView CaseName(uint32 caseIndex) const noexcept = 0;
    // 경우 하나의 내용을 짓는다(앞 경우의 내용은 실행기가 뗀 뒤다). 오류: 할당·셰이핑 실패.
    virtual Result<SharedPtr<Element>> Build(BudgetSceneContext& context,
                                             uint32 caseIndex) noexcept = 0;
    // frame(경우마다 0부터 — 데움 포함)의 장면 갱신을 Step 앞에 한다.
    virtual Result<void> Update(uint64 frame) noexcept = 0;
    // 자기 그리기를 낸 Element 수의 기대값이다(0이면 보기만 하고 판정하지 않는다).
    virtual usize ExpectedPaintingElements() const noexcept;
    // 가상화 횟수를 셀 보기다(VirtualList — 없으면 null).
    virtual ListView* CountedView() const noexcept;
    // CPU 목표다(50.2절 "목표" — 기본은 시간 목표 없음).
    virtual BudgetTargets Targets() const noexcept;
    // 크기끼리 비교할 경우 묶음 수다(경우 번호 = 묶음 × 이 수 + 크기 오름차순 — 0이면 비교하지
    // 않는다).
    virtual uint32 ComparisonGroup() const noexcept;
};

} // namespace rocks::ui::budget

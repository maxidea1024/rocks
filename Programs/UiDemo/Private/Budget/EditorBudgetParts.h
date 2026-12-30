#pragma once

#include "BudgetPropertySource.h"
#include "BudgetRowSource.h"
#include "BudgetScene.h"

#include <Core/Diagnostics/RingLogSink.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>

namespace rocks::ui {

class OutputLog;

} // namespace rocks::ui

namespace rocks::ui::budget {

// 트리 item 수(펼친 행 수)·Output Log 줄 수·툴바 버튼 수·메뉴 수다(Docs/Design/UiToolkit 50.2절).
inline constexpr uint32 EditorBudgetTreeItems = 100000;
inline constexpr usize EditorBudgetLogLines = 10000;
inline constexpr uint32 EditorBudgetToolBarButtons = 30;
// CPU 목표(p95, ms)다(50.2절 "목표" — 60 Hz 프레임의 1/4 이하, 20.12절).
inline constexpr double EditorBudgetGameUiTarget = 4.0;
inline constexpr double EditorBudgetLaneUiTarget = 2.0;
inline constexpr double EditorBudgetGpuTarget = 1.5;
// 프레임마다 값을 바꾸는 PropertyGrid 숫자 칸 수다.
inline constexpr uint32 EditorBudgetValueUpdates = 3;
// 트리 행 높이와 세 칸 비율(트리·격자·로그)이다.
inline constexpr float EditorBudgetRowHeight = 20.0f;
inline constexpr float EditorBudgetTreeShare = 0.25f;
inline constexpr float EditorBudgetGridShare = 0.35f;
inline constexpr float EditorBudgetLogShare = 0.40f;

// Editor 장면 두 판(Element·Widget — Docs/Design/UiToolkit 51.10절 UG6c 4항)이 함께 쓰는 부품이다.
// 메뉴 막대·도구 막대·PropertyGrid·Output Log는 ToolElements 부품이라 Widget 대응이 없어 두 판이
// 같은 코드로 짓고 같은 갱신(로그 한 줄 + 다시 읽기, 숫자 칸 셋)을 돈다. 트리는 원본만 주고 보기는
// 각 판이 만든다.
//
// 사용 예:
//   EditorBudgetParts parts(allocator);
//   auto menu = parts.MakeMenuBar(context);
//   ...
//   (void)parts.Update(frame);   // 장면 Update에서
//
// 수명: 격자·트리 보기가 원본을 빌리므로 장면은 내용을 이 객체보다 먼저 놓는다. 게임 lane에서만
// 쓴다.
class EditorBudgetParts {
public:
    explicit EditorBudgetParts(Allocator& allocator) noexcept;
    ~EditorBudgetParts() noexcept;
    EditorBudgetParts(const EditorBudgetParts&) = delete;
    EditorBudgetParts& operator=(const EditorBudgetParts&) = delete;

    // 메뉴 다섯의 MenuBar다. 오류: 창 Application이 없음 InvalidArgument, 할당 실패.
    Result<SharedPtr<Element>> MakeMenuBar(BudgetSceneContext& context) noexcept;
    // 버튼 30의 ToolBar다. 오류: 할당·셰이핑 실패.
    Result<SharedPtr<Element>> MakeToolBar(BudgetSceneContext& context) noexcept;
    // 모두 펼칠 트리 원본(item 10만)이다. 오류: 할당 실패.
    Result<SharedRef<BudgetRowSource>> MakeTreeSource(BudgetSceneContext& context) noexcept;
    // 범주 10 × 속성 30의 PropertyGrid다. 오류: 할당·원본 준비 실패.
    Result<SharedPtr<Element>> MakeGrid(BudgetSceneContext& context) noexcept;
    // 줄 1만을 채운 Output Log다. 오류: 할당·로그 쓰기 실패.
    Result<SharedPtr<Element>> MakeLog(BudgetSceneContext& context) noexcept;
    // 프레임 하나의 갱신이다(로그 한 줄을 더해 바로 다시 읽고, 숫자 칸 셋을 바꾼다). 오류: 부품을
    // 짓지 않았음 NotReady, 쓰기·할당 실패.
    Result<void> Update(uint64 frame) noexcept;
    // Output Log 목록이다(새 줄이 목록 Refresh를 부르지 않는지 센다 — 50.6절). 없으면 null.
    ListView* LogList() const noexcept;
    // 지은 부품을 놓는다(장면이 내용을 놓은 뒤).
    void Release() noexcept;

private:
    Result<void> WriteLogLine(uint64 index) noexcept;

    Allocator& allocator_;
    SharedPtr<BudgetRowSource> treeSource_;
    UniquePtr<BudgetPropertySource> gridSource_;
    SharedPtr<RingLogSink> sink_;
    SharedPtr<OutputLog> log_;
    uint64 logLines_ = 0;
};

} // namespace rocks::ui::budget

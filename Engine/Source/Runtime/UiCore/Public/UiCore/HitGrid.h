#pragma once

#include <Core/Containers/HashMap.h>
#include <UiCore/Element.h>
#include <UiCore/FocusSearch.h>

namespace rocks::ui {

// 마지막으로 화면에 제출한 배치에서 포인터 대상을 찾는다. 셀 내에서는 그리기의 역순으로 검사한다.
class ROCKS_UICORE_API HitGrid {
public:
    explicit HitGrid(Allocator& allocator) noexcept;
    Result<void> Update(const SharedPtr<Element>& root) noexcept;
    void Reset() noexcept;
    bool HasSnapshot() const noexcept;
    // grid를 다시 만들 때(Update가 다시 걸을 때)와 Reset마다 1 오르는 판이다. 같은 판이면 같은
    // 자리의 Find 결과가 같다. 합성 포인터 이동이 grid가 바뀌었는지 볼 때 쓴다(Docs/Design/
    // UiToolkit 20.14절).
    uint64 Revision() const noexcept;
    // 맞은 요소다. scope에서 맞은 요소로 내려가는 경로를 첫 비활성 요소 앞에서 자른다(UE
    // GetBubblePath — Docs/Design/UiToolkit 20.5절: 비활성 버튼을 누르면 그 부모가 받는다).
    // ignoreEnabled면 자르지 않는다(툴팁 — 비활성 위젯도 툴팁을 띄운다, 영역 지도).
    SharedPtr<Element> Find(Vec2 position, const Element& scope,
                            bool ignoreEnabled = false) const noexcept;

    // hit 후보 수다(Visible이고 크기가 있는 항목 — 그리기 순서). 영역 지도 생성이 쓴다.
    usize CandidateCount() const noexcept;
    // 위에서부터 fromTop번째 후보와 그 클립된 창 영역(AABB)이다. 사라졌거나 지금 입력 경로가 아닌
    // 후보는 빈 포인터다.
    SharedPtr<Element> CandidateFromTop(usize fromTop, Box2<float>& area) const noexcept;

    // start에서 direction(상하좌우)으로 다음 초점 대상을 찾는다(UE FindNextFocusableWidgetDefault ·
    // FindFocusableWidget — HittestGrid.cpp 366–640행, Docs/Design/UiToolkit 20.9절).
    //   - 진행 축으로 boundary 사각형 끝까지 쓸어 넓히고 수직 축을 0.5씩 줄인 사각형과 겹치는
    //     후보만 본다. 셀을 진행 방향으로 한 줄씩 훑어 후보가 있는 첫 줄에서 고른다(진행 축 거리,
    //     같으면 중심 거리 제곱 — 비교 허용오차 0.1).
    //   - 후보: 초점 받을 수 있고 활성이며 filter를 통과한다. rule이 Escape가 아니면 boundary의
    //     자손이어야 한다. 조상이 비활성이면 빼고 다시 찾는다.
    //   - rule: Stop은 경계 밖 후보를 버리고, Wrap은 반대쪽 변에서 한 번 더 훑는다.
    //   CustomBoundary는
    //     BeyondBoundary·ReachedEdge로 호출자에게 넘긴다. Explicit·Custom은 호출자가 먼저 처리한다.
    // grid가 없으면 None이다.
    FocusSearchResult FindNextFocusable(const Element& start, FocusDirection direction,
                                        NavigationRule rule, const Element& boundary,
                                        const FocusCandidateFilter& filter) const noexcept;

private:
    struct Entry {
        WeakPtr<Element> element;
        Geometry geometry;
        usize parentClip;
    };

    struct Candidate {
        usize entry;
        Box2<float> area;
    };
    struct Link {
        usize entry;
        usize previous;
    };
    // 기록이 내려보내는 clip 사슬 하나다(48.2.4절). entry는 사슬 머리 항목(없으면 IndexNone),
    // area는 culling에 쓰는 창 좌표 경계 상자다(hasArea 거짓이면 제한 없음, emptyArea면 빈
    // 영역). 자르는 요소마다 ClipGeometry() 기하의 clip 항목을 따로 두고, 교차 없는 요소의 clip
    // 항목은 장벽 사슬에 잇는다.
    struct ClipChain {
        usize entry = IndexNone;
        bool hasArea = false;
        bool emptyArea = false;
        Box2<float> area{};
    };
    Result<void> Record(const SharedPtr<Element>& element, const ClipChain& clip,
                        const ClipChain& barrier) noexcept;
    Result<void> Index(usize entry, const Box2<float>& bounds) noexcept;
    bool Accepts(usize entry, Vec2 point, const Element& scope,
                 SharedPtr<Element>& hit) const noexcept;
    Array<Entry> entries_;
    HashMap<uint64, usize> cells_;
    Array<Link> links_;
    Array<usize> broad_;
    Array<Candidate> candidates_;
    // 기록 중 만난 지연 요소(단계별 — 내용·팝업 층)와 지금 기록하는 지연 요소다(48.3절 — 루트
    // 걸음 뒤 그리기와 같은 두 단계 순서로 창 수준 clip으로 기록해 내용 위에 둔다). Update가
    // 끝나면 비운다.
    Array<SharedPtr<Element>> deferred_;
    Array<SharedPtr<Element>> deferredPopups_;
    const Element* resolvingDeferred_ = nullptr;
    WeakPtr<Element> root_;
    // 마지막으로 걸은 루트의 창 영역과 축별 셀 수다. 셀 좌표는 이 범위로 자른다(UE
    // FHittestGrid::GetCellCoordinate — 창 밖 요소는 가장자리 셀에 들어간다).
    Box2<float> extent_{};
    int32 numCells_[2] = {1, 1};
    uint64 plan_ = 0;
    uint64 revision_ = 0;
};

} // namespace rocks::ui

#pragma once

#include <UiCore/Element.h>

namespace rocks::ui {

struct PaintCacheStats {
    usize paintCalls = 0;
    usize overlayCalls = 0;
    bool rebuilt = false;
    // 전체를 다시 만들면서 앞 기록을 옮겨 쓴 CachePanel 가지 수와 그 항목
    // 수다(Docs/Design/UiToolkit 53.10.2절). 옮긴 가지 안에 있는 CachePanel은 따로 세지 않는다.
    usize reusedBranches = 0;
    usize reusedEntries = 0;
};

struct PaintRange {
    usize first;
    usize count;
};

// 한 트리의 배경·전경 기록 순서와 유효 clip을 보관한다. 트리 교체 시 Reset한다.
class ROCKS_UICORE_API CacheRoot {
public:
    explicit CacheRoot(Allocator& allocator) noexcept;
    CacheRoot(const CacheRoot&) = delete;
    CacheRoot& operator=(const CacheRoot&) = delete;
    void Reset() noexcept;

    // 기록에 쓸 테마를 바꾸고 기록을 모두 버린다(다음 Update가 전체를 다시 그린다). nullptr이면
    // DefaultThemeColors()다. 테마는 이 캐시보다 오래 살아야 한다.
    void SetTheme(const ThemeColors* theme, uint64 revision = 0) noexcept;
    // 기록 목록들에 벡터 brush resolver를 넘기고 전체를 다시 만든다(17.2절).
    void SetVectorImageResolver(VectorImageResolver* resolver) noexcept;
    // 기록 목록들에 이번 프레임 시각을 넘긴다(20.3절). 기록을 버리지 않는다 — 시각에 따라 그림이
    // 바뀌는 요소는 volatile이라 매 프레임 다시 기록된다.
    void SetFrameTime(const FrameTime& time) noexcept;
    // 기록 목록들의 기록 공간(PaintList::SetRecordSpace)이다. 값이 바뀌면 기록을 모두 버린다(옛
    // 기록은 옛 공간 좌표다). 같은 값이면 아무것도 하지 않는다.
    void SetRecordSpace(const AffineTransform2D& space) noexcept;
    // 기록 중 들어온 지연 그리기(Element::SetPaintDeferral)를 이 cache가 푸는지다(Docs/Design/
    // UiToolkit 48.3절). 기본은 참이다 — 창 cache는 루트 기록 뒤 지연 요소를 내용 위 layer에 clip
    // 없이 기록해 항목 끝에 두고, 재사용 프레임에도 그 항목을 그대로 쓴다. 자식 기록을 다른 목록에
    // 붙이는 안쪽 cache(지역 cache·보관 표면 내용)는 거짓으로 두고, 주인이 붙인 뒤
    // Element::QueueDeferredDescendants로 받는 목록에 넣는다. 값이 바뀌면 기록을 모두 버린다.
    //   contentCache_.SetResolvesDeferred(false);   // 표면 안에서 풀지 않는다
    void SetResolvesDeferred(bool resolves) noexcept;
    // inheritedForeground는 root가 부모에게서 물려받은 전경색이다(창 루트는 창 전경색). 기록 때와
    // 다르면 전체를 다시 만든다.
    // inheritedDisabled는 root의 조상이 비활성인지다(비활성 효과 — PaintList::IsDisabledEffect).
    // inheritedPixelSnap은 root가 물려받은 꼭짓점 픽셀 맞춤이다(PaintList::IsPixelSnapping).
    Result<void> Update(const Element& root, int32 layer,
                        LinearColor inheritedForeground = {1, 1, 1, 1},
                        bool inheritedDisabled = false, bool inheritedPixelSnap = true) noexcept;
    const PaintList& List() const noexcept;
    int32 HighestLayer() const noexcept;
    uint64 Revision() const noexcept;
    const PaintCacheStats& LastUpdate() const noexcept;
    // 기록에 매 프레임 다시 그리는 항목(volatile 요소)이 있는지다. 보관 표면이 내용이 스스로
    // 바뀌는지 볼 때 쓴다(Docs/Design/UiToolkit 53.10.3절).
    bool HasEveryFrameContent() const noexcept;

    // 직전 판에서 정점만 바뀐 경우의 명령 범위다. 순서·자원·clip이 바뀌면 전체 배치를 만든다.
    bool CanUpdateVertices(uint64 previousRevision) const noexcept;
    Span<const PaintRange> ChangedRanges() const noexcept;

private:
    friend class Element;
    struct Entry {
        const Element* element;
        uint64 revision;
        usize first;
        usize count;
        int32 layer;
        int32 highest;
        // 기록 때의 clip 상태다. zone 범위(zoneFirst·zoneCount)는 목록 풀이 아니라 항목 zone
        // 배열(entries_면 entryZones_, next_면 nextZones_)을 가리킨다.
        PaintList::ClipState clip;
        float opacity;
        float nextOpacity;
        // 기록 때 이 요소가 자식에게 물려준 전경색과, 이번 판에 다시 계산한 값이다.
        LinearColor foreground;
        LinearColor nextForeground;
        // 기록 때 비활성 효과 안이었는지다. 활성 상태가 바뀌면 그리기 계획이 바뀌어 전체를 다시
        // 만든다.
        bool disabled;
        // 기록 때 꼭짓점 픽셀 맞춤 값이다(52.2절 1). 바뀌면 그리기 계획이 바뀌어 전체를 다시
        // 만든다.
        bool pixelSnap;
        // 본문과 전경은 같은 부모 본문을 참조한다. 캐시 루트는 부모를 갖지 않는다.
        usize parentBody = MaxSize;
        bool clipped;
        bool overlay;
        bool everyFrame;
        // 본문 항목에서만 사용한다. 변화 없는 가지는 전경 다음 항목까지 건너뛴다.
        usize subtreeEnd;
        uint64 subtreeRevision;
        bool subtreeVolatile;
        // 지연 요소를 풀어 기록한 뿌리 항목(본문과 전경)이다. 부모 본문이 없어 상속 상태를 조상
        // 사슬로 다시 구한다(48.3절).
        bool deferredRoot = false;
        // CachePanel(LocalPaintCache가 있는 요소)의 본문 항목이다. 가지를 옮길 때 안쪽 판의 자리도
        // 새 항목 번호로 고친다.
        bool branch = false;
    };

    // CachePanel이 창 cache의 어느 기록 몇 번째 항목에 있는지와, 항목이 들지 않는 비교 값이다.
    // 판 요소의 지역 cache에 둔다: 새로 만든 판은 빈 자리(generation 0)로 시작하므로, 없앤 요소와
    // 주소가 같은 새 요소를 앞 기록으로 잘못 짚지 않는다.
    struct BranchPlace {
        uint64 generation = 0;
        usize entry = 0;
        uint64 plan = 0;
        uint64 volatility = 0;
        uint64 style = 0;
        uint64 text = 0;
    };

    Result<void> Record(const Element& element, int32 layer, bool overlay, bool everyFrame,
                        int32& highest) noexcept;
    Result<void> Rebuild(const Element& root, int32 layer) noexcept;
    Result<void> Refresh(const Element& root, int32 layer) noexcept;
    // Rebuild 중 panel(LocalPaintCache가 있는 요소) 가지가 앞 기록과 같으면 그 항목과 상자를 새
    // 기록 끝에 옮기고 참을 돌려준다. 다르면 아무것도 바꾸지 않고 거짓이다. 물려받는 값(불투명도·
    // 전경색·비활성·픽셀 맞춤·clip)은 scratch_의 지금 값이다. 오류: 할당 실패, 번호 넘침.
    Result<bool> ReuseBranch(const Element& panel, const CacheRoot& local, int32 layer,
                             bool inheritedVolatile, int32& highest) noexcept;
    // 새 기록의 next_[body]에서 시작한 panel 가지의 자리를 local에 적는다(다음 Rebuild가 찾는다).
    void PlaceBranch(const Element& panel, CacheRoot& local, usize body) noexcept;
    // entry가 기록 때 받은 clip 상태가 scratch_의 지금 상태와 같은지다(zone은 값으로 비교한다).
    bool HasCurrentClip(const Entry& entry) const noexcept;
    // zones 값을 nextZones_ 끝에 복사하고 시작 번호를 돌려준다.
    Result<uint32> CopyZones(Span<const ClipZone> zones) noexcept;
    // entries의 매 프레임 항목 목록과 가지별 volatile 표지를 만든다.
    Result<void> IndexVolatile(Array<Entry>& entries) noexcept;
    // volatile 여부만 바뀐 판: 기록한 항목의 everyFrame을 Element 상태로 다시 계산한다.
    Result<void> RemarkVolatile() noexcept;
    // next_[body]에서 시작한 지연 뿌리 하위 트리의 본문과 전경 항목에 표시한다.
    void MarkDeferredRoot(usize body) noexcept;
    // 지연 뿌리 항목 요소가 받는 상속 상태다(루트 위 값에서 조상 사슬로 쌓는다).
    Result<Element::InheritedPaint> DeferredInheritance(const Entry& entry) const noexcept;
    void Publish() noexcept;

    PaintList list_, scratch_;
    Array<Entry> entries_, next_;
    // 항목 clip 상태의 zone 값이다(Entry::clip — Publish 때 entries_와 함께 바꿔치기한다).
    Array<ClipZone> entryZones_, nextZones_;
    Array<usize> volatileEntries_, changed_;
    Array<usize> visited_;
    Array<PaintRange> ranges_;
    PaintList assembled_;
    const Element* root_ = nullptr;
    uint64 plan_ = 0, paint_ = 0, revision_ = 0, volatility_ = 0;
    int32 layer_ = 0, highest_ = 0;
    LinearColor rootForeground_{1, 1, 1, 1};
    bool rootDisabled_ = false;
    bool rootPixelSnap_ = true;
    PaintCacheStats stats_{};
    // 공개한 기록과 만드는 중인 기록의 번호다. 모든 CacheRoot에서 겹치지 않고, 0은 기록 없음이다.
    uint64 generation_ = 0, nextGeneration_ = 0;
    // 이 cache가 CachePanel의 지역 cache일 때, 판이 기록된 창 cache 자리다.
    BranchPlace place_{};
    bool verticesOnly_ = false;
    bool resolvesDeferred_ = true;
};

} // namespace rocks::ui

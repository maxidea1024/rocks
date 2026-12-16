#pragma once

#include <UiCore/Element.h>

namespace rocks::ui {

struct PaintCacheStats {
    usize paintCalls = 0;
    usize overlayCalls = 0;
    bool rebuilt = false;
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
    // inheritedForeground는 root가 부모에게서 물려받은 전경색이다(창 루트는 흰색). 기록 때와 다르면
    // 전체를 다시 만든다.
    // inheritedDisabled는 root의 조상이 비활성인지다(비활성 효과 — PaintList::IsDisabledEffect).
    // inheritedPixelSnap은 root가 물려받은 꼭짓점 픽셀 맞춤이다(PaintList::IsPixelSnapping).
    Result<void> Update(const Element& root, int32 layer,
                        LinearColor inheritedForeground = {1, 1, 1, 1},
                        bool inheritedDisabled = false, bool inheritedPixelSnap = true) noexcept;
    const PaintList& List() const noexcept;
    int32 HighestLayer() const noexcept;
    uint64 Revision() const noexcept;
    const PaintCacheStats& LastUpdate() const noexcept;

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
    };

    Result<void> Record(const Element& element, int32 layer, bool overlay, bool everyFrame,
                        int32& highest) noexcept;
    Result<void> Rebuild(const Element& root, int32 layer) noexcept;
    Result<void> Refresh(const Element& root, int32 layer) noexcept;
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
    bool verticesOnly_ = false;
    bool resolvesDeferred_ = true;
};

} // namespace rocks::ui

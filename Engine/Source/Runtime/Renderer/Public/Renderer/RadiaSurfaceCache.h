#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/DirtyElementList.h>
#include <Renderer/ElementRangeAllocator.h>
#include <Renderer/LinkedIndexList.h>
#include <Renderer/RadiaCardLevel.h>
#include <Renderer/RadiaPageAllocator.h>

namespace rocks::render {

// 요청이 단계의 모든 페이지를 뜻한다는 마커다.
inline constexpr uint32 RadiaAllPages = NumericLimits<uint32>::Max();
// 자리가 없을 때 이만큼의 프레임 넘게 쓰지 않은 고해상도 페이지를 버린다. 앞은 늘 있어야 하는
// 페이지를, 뒤는 고해상도 페이지를 둘 때다(뒤는 feedback 타일 16 × 16을 한 번 도는 프레임 수다).
inline constexpr uint32 RadiaBaseEvictionAge = 2;
inline constexpr uint32 RadiaDetailEvictionAge = 256;

// 페이지 요청 하나다. page가 RadiaAllPages면 카드가 늘 가져야 하는 단계를 바꾸고, 아니면 그 단계의
// page번 고해상도 페이지 하나를 더한다.
struct RadiaPageRequest {
    uint32 card = 0;
    uint32 level = 0;
    uint32 page = RadiaAllPages;
};

// 다시 찍는 페이지에 옮겨 넣을 옛 조명이 있는 곳이다(37.5h절 4.1).
enum class RadiaLightingSource : uint8 {
    // 처음 놓은 카드다. 조명이 없다.
    None = 0,
    // 같은 페이지를 다시 찍는다.
    SamePlace = 1,
    // 해상도를 바꾸기 전 단계의 페이지들이다(RadiaCapture::previousLevel).
    PreviousLevel = 2,
};

// 이번 프레임에 바뀐 카드가 바꾸기 전에 쓰던 단계다. 자리는 이미 놓았지만 atlas의 내용은 이번
// 프레임의 캡처를 옮겨 넣기 전까지 남아 있다.
struct RadiaPreviousLevel {
    RadiaCardLevel layout;
    // PreviousPages 안의 첫 칸이다. layout.PageCount()칸이 이어진다.
    uint32 firstPage = 0;
};

// 이번 프레임에 찍을 페이지 하나다.
struct RadiaCapture {
    uint32 card = 0;
    // 페이지 표 번호다.
    uint32 page = 0;
    RadiaCardRect cardRect;
    // 임시 캡처 atlas와 surface cache atlas의 자리다(크기가 같다).
    RadiaAtlasRect source;
    RadiaAtlasRect target;
    RadiaLightingSource lighting = RadiaLightingSource::None;
    // lighting이 PreviousLevel이면 PreviousLevels의 번호다.
    uint32 previousLevel = 0;
};

// 한 프레임의 한도다.
struct RadiaCaptureBudget {
    // 찍는 페이지 수다.
    uint32 captures = 300;
    // 바뀌지 않은 페이지를 오래된 순서로 다시 찍는 한도다.
    uint32 refreshPages = 37;
    uint64 refreshTexels = 0;
    // 고해상도 페이지를 이만큼의 프레임 동안 원하지도 읽지도 않으면 버린다(1 이상).
    uint32 keepUnusedFrames = 256;
    // 새 고해상도 페이지의 자리를 비우려고, 이만큼 원하지 않은 고해상도 페이지를 버린다. 읽고 있는
    // 페이지도 버린다.
    uint32 reuseUnusedFrames = RadiaDetailEvictionAge;
};

// 카드 단계 하나의 가상 페이지다.
struct RadiaResidentLevel {
    // 페이지 표의 구간이다. pageCount가 0이면 이 단계가 없다.
    uint32 firstPage = 0;
    uint32 pageCount = 0;
    RadiaCardLevel layout;
};

// 페이지 표의 칸 하나다.
struct RadiaSurfacePage {
    uint32 card = LinkedIndexList::NoIndex;
    uint32 level = 0;
    // 단계 안의 번호와 덮는 카드 평면이다.
    uint32 pageInLevel = 0;
    RadiaCardRect cardRect;
    // atlas에 자리가 있는가와 그 자리다.
    bool mapped = false;
    RadiaAtlasRect atlas;
    // 표본을 읽을 자리다. 자리가 없는 페이지는 거친 단계의 것을 가리킨다. 단계가 0이면 읽을 것이
    // 없다. 자리는 RadiaMinAllocationSize 단위다.
    uint32 samplePage = 0;
    uint32 sampleX = 0;
    uint32 sampleY = 0;
    uint32 sampleLevelX = 0;
    uint32 sampleLevelY = 0;
    // 마지막으로 찍은 프레임과, 고해상도 페이지를 마지막으로 원한 프레임, 읽은 프레임이다.
    uint64 capturedFrame = 0;
    uint64 usedFrame = 0;
    uint64 readFrame = 0;
};

// Radia surface cache의 자리 배정이다(Docs/Design/Renderer 37.5f절 3.3 — UE
// ProcessLumenSurfaceCacheRequests). 카드마다 늘 있는 단계 하나와, 필요한 페이지만 있는 고해상도
// 단계를 둔다. 장면을 모르는 CPU 상태 기계다.
//
// 불변식(Process 뒤): 카드의 가장 거친 단계는 모든 페이지가 자리를 갖고 버려지지 않는다. 그보다
// 고운 단계는 자리를 가진 페이지가 하나 이상이다.
//
// 오류가 나면 상태가 어긋날 수 있다. 부른 쪽이 Reset하고 카드를 다시 넣는다.
//
// 사용 예(렌더 lane):
//   (void)cache.Reset(32, 5);
//   (void)cache.AddCard(card, RadiaCardLevelBiasOf(halfWidth, halfHeight));
//   (void)cache.Process(frame, requests, budget);
//   for (const RadiaCapture& capture : cache.Captures()) { ... }
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RadiaSurfaceCache {
public:
    explicit RadiaSurfaceCache(Allocator& allocator) noexcept;
    RadiaSurfaceCache(const RadiaSurfaceCache&) = delete;
    RadiaSurfaceCache& operator=(const RadiaSurfaceCache&) = delete;

    // 카드와 페이지를 모두 놓고 atlas와 임시 캡처 atlas의 한 변(페이지 수)을 정한다. 오류: 할당
    // 실패(자리가 하나도 없다).
    Result<void> Reset(uint32 atlasPages, uint32 capturePages) noexcept;

    // 임시 캡처 atlas의 한 변만 바꾼다. 오류: 할당 실패(찍을 자리가 없다).
    Result<void> ResizeCaptureAtlas(uint32 capturePages) noexcept {
        return captureAtlas_.Reset(capturePages);
    }

    uint32 AtlasPages() const noexcept {
        return atlas_.PagesPerSide();
    }

    uint32 CapturePages() const noexcept {
        return captureAtlas_.PagesPerSide();
    }

    const RadiaPageAllocator& Atlas() const noexcept {
        return atlas_;
    }

    // 카드를 넣는다. 번호는 부른 쪽이 정하고 쓰지 않는 번호여야 한다.
    Result<void> AddCard(uint32 card, RadiaCardLevelBias bias) noexcept;
    // 카드의 페이지를 모두 놓고 카드를 뺀다.
    Result<void> RemoveCard(uint32 card) noexcept;
    // 카드의 페이지만 모두 놓는다(보이지 않게 된 카드).
    Result<void> ReleasePages(uint32 card) noexcept;
    // 자리를 가진 페이지를 모두 다시 찍는다.
    void Invalidate(uint32 card) noexcept;
    // 마지막 Process가 찍지 않은 페이지를 모두 다시 찍는다(atlas의 내용을 잃었을 때).
    void InvalidateKept() noexcept;
    // 화면이 고해상도 페이지를 원했다고 적는다. 자리가 없거나 늘 있는 페이지면 아무것도 하지
    // 않는다.
    void Touch(uint32 page, uint64 frame) noexcept;
    // 화면이 고해상도 페이지를 읽었다고 적는다. 원한 단계가 더 거칠어도 읽는 것은 가장 고운
    // 페이지다. 묵어서 버려지지는 않지만, 자리가 모자라면 원한 지 오래된 순서로 버려진다. 자리가
    // 없거나 늘 있는 페이지면 아무것도 하지 않는다.
    void MarkRead(uint32 page, uint64 frame) noexcept;

    // 한 프레임을 진행한다: 요청(앞의 것이 먼저, 카드마다 단계 요청은 하나까지), 쓰지 않은 페이지
    // 버리기, 다시 찍기, 오래된 페이지의 갱신. frame은 부를 때마다 커진다.
    Result<void> Process(uint64 frame, Span<const RadiaPageRequest> requests,
                         const RadiaCaptureBudget& budget) noexcept;

    // 이번 Process가 찍기로 한 페이지다.
    Span<const RadiaCapture> Captures() const noexcept {
        return captures_.View();
    }

    bool HasCard(uint32 card) const noexcept {
        return card < cards_.Size() && cards_[card].alive;
    }

    // 자리를 가진 가장 거친 단계(늘 있는 단계)와 가장 고운 단계다. 자리가 없으면 0이다.
    uint32 BaseLevel(uint32 card) const noexcept {
        return cards_[card].baseLevel;
    }

    uint32 FinestLevel(uint32 card) const noexcept {
        return cards_[card].finestLevel;
    }

    // 받아들인 마지막 단계 요청이다(없으면 0). 자리가 모자라면 BaseLevel이 이보다 거칠다.
    uint32 AcceptedLevel(uint32 card) const noexcept {
        return cards_[card].acceptedLevel;
    }

    // 카드의 축마다 낮추는 단계 수다.
    RadiaCardLevelBias LevelBias(uint32 card) const noexcept {
        return cards_[card].bias;
    }

    // level은 RadiaMinCardLevel–RadiaMaxCardLevel이다.
    const RadiaResidentLevel& Level(uint32 card, uint32 level) const noexcept {
        return cards_[card].levels[level - RadiaMinCardLevel];
    }

    // 페이지 표다.
    uint32 PageCount() const noexcept {
        return pageRanges_.Size();
    }

    const RadiaSurfacePage& Page(uint32 page) const noexcept {
        return pages_[page];
    }

    // 자리를 가진 페이지 수와, 그 가운데 고해상도 페이지 수다.
    uint32 MappedPageCount() const noexcept {
        return captured_.Size();
    }

    uint32 DetailPageCount() const noexcept {
        return detail_.Size();
    }

    uint32 PendingRecaptureCount() const noexcept {
        return recapture_.Size();
    }

    // Captures의 옛 조명이 있던 단계와, 그 페이지마다의 atlas 왼쪽 위(texel)다. 다음 Process까지
    // 유효하다.
    Span<const RadiaPreviousLevel> PreviousLevels() const noexcept {
        return previousLevels_.View();
    }

    Span<const RadiaAtlasRect> PreviousPages() const noexcept {
        return previousPages_.View();
    }

    // GPU 표에서 바뀐 카드와 페이지다. 카드 표는 다른 이유로도 바뀌므로 부른 쪽도 표시한다.
    DirtyElementList& DirtyCards() noexcept {
        return dirtyCards_;
    }

    const DirtyElementList& DirtyCards() const noexcept {
        return dirtyCards_;
    }

    DirtyElementList& DirtyPages() noexcept {
        return dirtyPages_;
    }

    const DirtyElementList& DirtyPages() const noexcept {
        return dirtyPages_;
    }

private:
    struct Card {
        RadiaResidentLevel levels[RadiaCardLevelCount];
        RadiaCardLevelBias bias;
        uint32 baseLevel = 0;
        uint32 finestLevel = 0;
        uint32 acceptedLevel = 0;
        // 가장 거친 단계를 마지막으로 바꾼 프레임과, 그때 쓰던 단계(PreviousLevels의 번호)다.
        uint64 changedFrame = 0;
        uint32 previousLevel = NoPreviousLevel;
        bool alive = false;
        // 이번 Process에서 페이지가 바뀌었다.
        bool touched = false;
    };

    // 바꾸기 전 단계가 없다는 마커다.
    static constexpr uint32 NoPreviousLevel = NumericLimits<uint32>::Max();

    static RadiaResidentLevel& LevelOf(Card& card, uint32 level) noexcept {
        return card.levels[level - RadiaMinCardLevel];
    }

    Result<void> ProcessBase(const RadiaPageRequest& request, uint64 frame) noexcept;
    Result<void> ProcessDetail(const RadiaPageRequest& request, uint32 evictionAge,
                               uint64 frame) noexcept;
    // 다시 찍는다. 임시 캡처 atlas에 자리가 없으면 거짓이다.
    Result<bool> Recapture(uint32 page, uint64 frame) noexcept;
    Result<void> EnsureLevel(uint32 card, uint32 level) noexcept;
    Result<void> FreeLevel(uint32 card, uint32 level) noexcept;
    void UpdateLevelRange(Card& card) noexcept;
    Result<void> MapPage(uint32 page, bool detail, uint64 frame) noexcept;
    void UnmapPage(uint32 page) noexcept;
    Result<void> AddCapture(uint32 page, RadiaLightingSource lighting, uint32 previousLevel,
                            uint64 frame) noexcept;
    // 카드의 가장 거친 단계를 PreviousLevels에 남기고 그 번호를 낸다.
    Result<uint32> KeepBaseLevel(const Card& card) noexcept;
    // 페이지를 다시 찍을 목록에 넣는다. 자리가 없거나 이미 있으면 아무것도 하지 않는다.
    void InvalidatePage(uint32 page) noexcept;
    // 고해상도 페이지를 버린다.
    Result<void> DropPage(uint32 page) noexcept;
    // 가장 오래 원하지 않은 고해상도 페이지가 age 프레임 넘게 묵었으면 버린다. 버릴 것이 없으면
    // 거짓이다.
    Result<bool> EvictOldest(uint32 age, uint64 frame) noexcept;
    // age 프레임 동안 원하지도 읽지도 않은 고해상도 페이지를 모두 버린다.
    Result<void> DropUnused(uint32 age, uint64 frame) noexcept;
    Result<void> TouchCard(uint32 card) noexcept;
    // 빈 단계를 없애고, 자리가 없는 페이지가 거친 단계를 가리키게 한다.
    Result<void> UpdateHierarchy(uint32 card) noexcept;

    Allocator* allocator_;
    RadiaPageAllocator atlas_;
    RadiaPageAllocator captureAtlas_;
    ElementRangeAllocator pageRanges_;
    Array<Card> cards_;
    Array<RadiaSurfacePage> pages_;
    // 자리를 가진 페이지(찍은 지 오래된 순서), 고해상도 페이지(원한 지 오래된 순서), 다시 찍을
    // 페이지다.
    LinkedIndexList captured_;
    LinkedIndexList detail_;
    LinkedIndexList recapture_;
    Array<RadiaCapture> captures_;
    Array<RadiaPreviousLevel> previousLevels_;
    Array<RadiaAtlasRect> previousPages_;
    Array<RadiaPageRequest> detailRequests_;
    Array<uint32> touchedCards_;
    DirtyElementList dirtyCards_;
    DirtyElementList dirtyPages_;
    uint64 processedFrame_ = 0;
};

} // namespace rocks::render

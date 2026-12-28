#include <Renderer/RadiaSurfaceCache.h>

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

// surface cache 자리 배정이다(Docs/Design/Renderer 37.5f절, UE LumenSceneRendering.cpp:913과
// LumenScene.cpp:1700).
namespace rocks::render {

namespace {

// 페이지 표의 칸 수 상한이다. atlas의 자리 수(64² 페이지 × 256칸)보다 넉넉히 많다.
constexpr uint32 RadiaMaxPageTableEntries = 1u << 24;

} // namespace

RadiaSurfaceCache::RadiaSurfaceCache(Allocator& allocator) noexcept
    : allocator_(&allocator), atlas_(allocator), captureAtlas_(allocator),
      pageRanges_(allocator, RadiaMaxPageTableEntries), cards_(allocator), pages_(allocator),
      captured_(allocator), detail_(allocator), recapture_(allocator), captures_(allocator),
      previousLevels_(allocator), previousPages_(allocator), detailRequests_(allocator),
      touchedCards_(allocator), dirtyCards_(allocator), dirtyPages_(allocator) {
}

Result<void> RadiaSurfaceCache::Reset(uint32 atlasPages, uint32 capturePages) noexcept {
    pageRanges_ = ElementRangeAllocator(*allocator_, RadiaMaxPageTableEntries);
    cards_.Clear();
    pages_.Clear();
    captured_.Clear();
    detail_.Clear();
    recapture_.Clear();
    captures_.Clear();
    previousLevels_.Clear();
    previousPages_.Clear();
    detailRequests_.Clear();
    touchedCards_.Clear();
    dirtyCards_.Clear();
    dirtyPages_.Clear();
    auto atlas = atlas_.Reset(atlasPages);
    auto capture = captureAtlas_.Reset(capturePages);
    return atlas ? Move(capture) : Move(atlas);
}

Result<void> RadiaSurfaceCache::AddCard(uint32 card, RadiaCardLevelBias bias) noexcept {
    if (card >= cards_.Size()) {
        if (auto grown = cards_.TryResize(usize{card} + 1); !grown) {
            return grown;
        }
    }

    Card added;
    added.alive = true;
    added.bias = bias;
    cards_[card] = added;
    return dirtyCards_.Mark(card);
}

Result<void> RadiaSurfaceCache::RemoveCard(uint32 card) noexcept {
    auto released = ReleasePages(card);
    cards_[card] = Card{};
    return released;
}

Result<void> RadiaSurfaceCache::ReleasePages(uint32 card) noexcept {
    for (uint32 level = RadiaMinCardLevel; level <= RadiaMaxCardLevel; ++level) {
        if (auto freed = FreeLevel(card, level); !freed) {
            return freed;
        }
    }

    cards_[card].baseLevel = 0;
    cards_[card].finestLevel = 0;
    cards_[card].acceptedLevel = 0;
    return dirtyCards_.Mark(card);
}

void RadiaSurfaceCache::Invalidate(uint32 card) noexcept {
    for (const RadiaResidentLevel& level : cards_[card].levels) {
        for (uint32 index = 0; index < level.pageCount; ++index) {
            InvalidatePage(level.firstPage + index);
        }
    }
}

void RadiaSurfaceCache::InvalidateKept() noexcept {
    for (uint32 page = 0; page < pages_.Size(); ++page) {
        if (pages_[page].capturedFrame != processedFrame_) {
            InvalidatePage(page);
        }
    }
}

void RadiaSurfaceCache::InvalidatePage(uint32 page) noexcept {
    // 이미 기다리는 페이지는 순서를 지킨다.
    if (pages_[page].mapped && !recapture_.Contains(page)) {
        recapture_.PushBack(page);
    }
}

void RadiaSurfaceCache::Touch(uint32 page, uint64 frame) noexcept {
    if (detail_.Contains(page)) {
        pages_[page].usedFrame = frame;
        detail_.PushBack(page);
    }
}

void RadiaSurfaceCache::MarkRead(uint32 page, uint64 frame) noexcept {
    if (detail_.Contains(page)) {
        pages_[page].readFrame = frame;
    }
}

Result<void> RadiaSurfaceCache::Process(uint64 frame, Span<const RadiaPageRequest> requests,
                                        const RadiaCaptureBudget& budget) noexcept {
    captures_.Clear();
    previousLevels_.Clear();
    previousPages_.Clear();
    detailRequests_.Clear();
    processedFrame_ = frame;
    if (auto cleared = captureAtlas_.Reset(captureAtlas_.PagesPerSide()); !cleared) {
        return cleared;
    }

    for (const RadiaPageRequest& request : requests) {
        if (captures_.Size() + detailRequests_.Size() >= budget.captures) {
            break;
        }

        if (request.page == RadiaAllPages) {
            if (auto processed = ProcessBase(request, frame); !processed) {
                return processed;
            }
        } else if (HasCard(request.card) && cards_[request.card].baseLevel != 0 &&
                   request.level > cards_[request.card].baseLevel) {
            if (auto pushed = detailRequests_.TryPushBack(request); !pushed) {
                return pushed;
            }
        }
    }

    // 고해상도 페이지는 늘 있어야 하는 페이지 뒤다.
    for (const RadiaPageRequest& request : detailRequests_) {
        if (auto processed = ProcessDetail(request, budget.reuseUnusedFrames, frame); !processed) {
            return processed;
        }
    }

    // 버릴 페이지를 다시 찍지 않도록 먼저 버린다.
    if (auto dropped = DropUnused(budget.keepUnusedFrames, frame); !dropped) {
        return dropped;
    }

    while (recapture_.First() != LinkedIndexList::NoIndex && captures_.Size() < budget.captures) {
        const uint32 page = recapture_.First();
        auto taken = Recapture(page, frame);
        if (!taken) {
            return Result<void>::Failure(taken.Error());
        }

        if (!taken.Value()) {
            break;
        }

        recapture_.Remove(page);
    }

    uint64 refreshTexels = budget.refreshTexels;
    uint32 refreshPages = budget.refreshPages;
    while (captured_.First() != LinkedIndexList::NoIndex && refreshPages > 0 &&
           captures_.Size() < budget.captures) {
        const uint32 page = captured_.First();
        const RadiaSurfacePage& oldest = pages_[page];
        const uint64 texels = uint64{oldest.atlas.width} * oldest.atlas.height;
        if (oldest.capturedFrame >= frame || texels > refreshTexels) {
            break;
        }

        auto taken = Recapture(page, frame);
        if (!taken) {
            return Result<void>::Failure(taken.Error());
        }

        if (!taken.Value()) {
            break;
        }

        refreshTexels -= texels;
        --refreshPages;
    }

    for (const uint32 card : touchedCards_) {
        if (auto updated = UpdateHierarchy(card); !updated) {
            return updated;
        }
    }

    touchedCards_.Clear();
    return Result<void>::Success();
}

Result<void> RadiaSurfaceCache::ProcessBase(const RadiaPageRequest& request,
                                            uint64 frame) noexcept {
    Card& card = cards_[request.card];
    if (request.level == card.baseLevel) {
        card.acceptedLevel = request.level;
        return Result<void>::Success();
    }

    uint32 level = request.level;
    bool fits = true;
    while (!atlas_.HasSpace(RadiaCardLevelOf(level, card.bias), false)) {
        auto evicted = EvictOldest(RadiaBaseEvictionAge, frame);
        if (!evicted) {
            return Result<void>::Failure(evicted.Error());
        }

        if (!evicted.Value()) {
            fits = false;
            break;
        }
    }

    while (!fits && level > RadiaMinCardLevel) {
        --level;
        fits = atlas_.HasSpace(RadiaCardLevelOf(level, card.bias), false);
    }

    // 더 고운 단계를 원했는데 자리가 없어 지금 단계도 넘지 못하면 지금 것을 그대로 쓴다.
    if (fits && request.level > card.baseLevel && level <= card.baseLevel) {
        card.acceptedLevel = request.level;
        return Result<void>::Success();
    }

    if (!fits || !captureAtlas_.HasSpace(RadiaCardLevelOf(level, card.bias), false)) {
        return Result<void>::Success();
    }

    card.changedFrame = frame;
    card.previousLevel = NoPreviousLevel;
    if (card.baseLevel != 0) {
        // 조명을 옮길 자리를 남긴다.
        auto kept = KeepBaseLevel(card);
        if (!kept) {
            return Result<void>::Failure(kept.Error());
        }

        card.previousLevel = kept.Value();
        // 지금 가장 거친 단계와, 새 단계보다 거친 단계를 놓는다.
        const uint32 previous = card.baseLevel;
        for (uint32 old = previous; old < math::Max(level, previous + 1); ++old) {
            if (auto freed = FreeLevel(request.card, old); !freed) {
                return freed;
            }
        }
    }

    if (auto ensured = EnsureLevel(request.card, level); !ensured) {
        return ensured;
    }

    const RadiaResidentLevel resident = LevelOf(card, level);
    for (uint32 index = 0; index < resident.pageCount; ++index) {
        const uint32 page = resident.firstPage + index;
        // 고해상도로 이미 있던 페이지는 이제 버리지 않는다.
        detail_.Remove(page);
        if (pages_[page].mapped) {
            continue;
        }

        if (auto mapped = MapPage(page, false, frame); !mapped) {
            return mapped;
        }

        const RadiaLightingSource lighting = card.previousLevel != NoPreviousLevel
                                                 ? RadiaLightingSource::PreviousLevel
                                                 : RadiaLightingSource::None;
        if (auto captured = AddCapture(page, lighting, card.previousLevel, frame); !captured) {
            return captured;
        }
    }

    card.acceptedLevel = request.level;
    UpdateLevelRange(card);
    return TouchCard(request.card);
}

Result<void> RadiaSurfaceCache::ProcessDetail(const RadiaPageRequest& request, uint32 evictionAge,
                                              uint64 frame) noexcept {
    Card& card = cards_[request.card];
    const RadiaCardLevel layout = RadiaCardLevelOf(request.level, card.bias);
    // 앞의 요청이 카드의 단계를 올렸을 수 있다.
    if (request.level <= card.baseLevel || request.page >= layout.PageCount()) {
        return Result<void>::Success();
    }

    const RadiaResidentLevel& resident = LevelOf(card, request.level);
    if (resident.pageCount != 0 && pages_[resident.firstPage + request.page].mapped) {
        return Result<void>::Success();
    }

    while (!atlas_.HasSpace(layout, true)) {
        auto evicted = EvictOldest(evictionAge, frame);
        if (!evicted) {
            return Result<void>::Failure(evicted.Error());
        }

        if (!evicted.Value()) {
            return Result<void>::Success();
        }
    }

    if (!captureAtlas_.HasSpace(layout, true)) {
        return Result<void>::Success();
    }

    if (auto ensured = EnsureLevel(request.card, request.level); !ensured) {
        return ensured;
    }

    const uint32 page = LevelOf(card, request.level).firstPage + request.page;
    if (auto mapped = MapPage(page, true, frame); !mapped) {
        return mapped;
    }

    UpdateLevelRange(card);
    if (auto touched = TouchCard(request.card); !touched) {
        return touched;
    }

    // 이번 프레임에 바뀐 단계에는 아직 조명이 없다. 그 단계가 물려받는 것을 함께 쓴다.
    uint32 previousLevel = card.previousLevel;
    if (card.changedFrame != frame) {
        auto kept = KeepBaseLevel(card);
        if (!kept) {
            return Result<void>::Failure(kept.Error());
        }

        previousLevel = kept.Value();
    }

    return AddCapture(page,
                      previousLevel != NoPreviousLevel ? RadiaLightingSource::PreviousLevel
                                                       : RadiaLightingSource::None,
                      previousLevel, frame);
}

Result<bool> RadiaSurfaceCache::Recapture(uint32 page, uint64 frame) noexcept {
    const RadiaSurfacePage& entry = pages_[page];
    const RadiaCardLevel& layout = LevelOf(cards_[entry.card], entry.level).layout;
    if (!captureAtlas_.HasSpace(layout, true)) {
        return Result<bool>::Success(false);
    }

    if (auto captured = AddCapture(page, RadiaLightingSource::SamePlace, NoPreviousLevel, frame);
        !captured) {
        return Result<bool>::Failure(captured.Error());
    }

    return Result<bool>::Success(true);
}

Result<void> RadiaSurfaceCache::EnsureLevel(uint32 card, uint32 level) noexcept {
    RadiaResidentLevel& resident = LevelOf(cards_[card], level);
    if (resident.pageCount != 0) {
        return Result<void>::Success();
    }

    const RadiaCardLevel layout = RadiaCardLevelOf(level, cards_[card].bias);
    auto first = pageRanges_.Allocate(layout.PageCount());
    if (!first) {
        return Result<void>::Failure(first.Error());
    }

    const uint32 count = pageRanges_.Size();
    if (pages_.Size() < count) {
        if (auto grown = pages_.TryResize(count); !grown) {
            return grown;
        }
    }

    for (LinkedIndexList* list : {&captured_, &detail_, &recapture_}) {
        if (auto reserved = list->Reserve(count); !reserved) {
            return reserved;
        }
    }

    resident.firstPage = first.Value();
    resident.pageCount = layout.PageCount();
    resident.layout = layout;
    for (uint32 index = 0; index < resident.pageCount; ++index) {
        RadiaSurfacePage page;
        page.card = card;
        page.level = level;
        page.pageInLevel = index;
        page.cardRect = RadiaCardPageRect(layout, index);
        pages_[resident.firstPage + index] = page;
        if (auto marked = dirtyPages_.Mark(resident.firstPage + index); !marked) {
            return marked;
        }
    }

    return dirtyCards_.Mark(card);
}

Result<void> RadiaSurfaceCache::FreeLevel(uint32 card, uint32 level) noexcept {
    RadiaResidentLevel& resident = LevelOf(cards_[card], level);
    if (resident.pageCount == 0) {
        return Result<void>::Success();
    }

    const RadiaResidentLevel freed = resident;
    resident = RadiaResidentLevel{};
    for (uint32 index = 0; index < freed.pageCount; ++index) {
        const uint32 page = freed.firstPage + index;
        UnmapPage(page);
        pages_[page] = RadiaSurfacePage{};
        if (auto marked = dirtyPages_.Mark(page); !marked) {
            return marked;
        }
    }

    pageRanges_.Free(freed.firstPage, freed.pageCount);
    return dirtyCards_.Mark(card);
}

void RadiaSurfaceCache::UpdateLevelRange(Card& card) noexcept {
    card.baseLevel = 0;
    card.finestLevel = 0;
    for (uint32 level = RadiaMinCardLevel; level <= RadiaMaxCardLevel; ++level) {
        if (LevelOf(card, level).pageCount != 0) {
            card.baseLevel = card.baseLevel == 0 ? level : card.baseLevel;
            card.finestLevel = level;
        }
    }
}

Result<void> RadiaSurfaceCache::MapPage(uint32 page, bool detail, uint64 frame) noexcept {
    RadiaSurfacePage& entry = pages_[page];
    const RadiaCardLevel& layout = LevelOf(cards_[entry.card], entry.level).layout;
    entry.mapped = true;
    entry.atlas = atlas_.Allocate(layout.pageWidth, layout.pageHeight);
    entry.samplePage = page;
    entry.sampleX = entry.atlas.x / RadiaMinAllocationSize;
    entry.sampleY = entry.atlas.y / RadiaMinAllocationSize;
    entry.sampleLevelX = layout.levelX;
    entry.sampleLevelY = layout.levelY;
    if (detail) {
        entry.usedFrame = frame;
        entry.readFrame = frame;
        detail_.PushBack(page);
    }

    return dirtyPages_.Mark(page);
}

void RadiaSurfaceCache::UnmapPage(uint32 page) noexcept {
    RadiaSurfacePage& entry = pages_[page];
    if (!entry.mapped) {
        return;
    }

    captured_.Remove(page);
    detail_.Remove(page);
    recapture_.Remove(page);
    atlas_.Free(entry.atlas);
    entry.mapped = false;
    entry.atlas = RadiaAtlasRect{};
    entry.samplePage = 0;
    entry.sampleX = 0;
    entry.sampleY = 0;
    entry.sampleLevelX = 0;
    entry.sampleLevelY = 0;
}

Result<uint32> RadiaSurfaceCache::KeepBaseLevel(const Card& card) noexcept {
    const RadiaResidentLevel& resident = card.levels[card.baseLevel - RadiaMinCardLevel];
    RadiaPreviousLevel previous;
    previous.layout = resident.layout;
    previous.firstPage = static_cast<uint32>(previousPages_.Size());
    for (uint32 index = 0; index < resident.pageCount; ++index) {
        // 가장 거친 단계의 페이지는 모두 자리가 있다.
        if (auto pushed = previousPages_.TryPushBack(pages_[resident.firstPage + index].atlas);
            !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }
    }

    if (auto pushed = previousLevels_.TryPushBack(previous); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(previousLevels_.Size() - 1));
}

Result<void> RadiaSurfaceCache::AddCapture(uint32 page, RadiaLightingSource lighting,
                                           uint32 previousLevel, uint64 frame) noexcept {
    RadiaSurfacePage& entry = pages_[page];
    RadiaCapture capture;
    capture.card = entry.card;
    capture.page = page;
    capture.cardRect = entry.cardRect;
    capture.source = captureAtlas_.Allocate(entry.atlas.width, entry.atlas.height);
    capture.target = entry.atlas;
    capture.lighting = lighting;
    capture.previousLevel = lighting == RadiaLightingSource::PreviousLevel ? previousLevel : 0;
    entry.capturedFrame = frame;
    captured_.PushBack(page);
    return captures_.TryPushBack(capture);
}

Result<void> RadiaSurfaceCache::DropPage(uint32 page) noexcept {
    const uint32 card = pages_[page].card;
    UnmapPage(page);
    if (auto marked = dirtyPages_.Mark(page); !marked) {
        return marked;
    }

    return TouchCard(card);
}

Result<bool> RadiaSurfaceCache::EvictOldest(uint32 age, uint64 frame) noexcept {
    const uint32 page = detail_.First();
    if (page == LinkedIndexList::NoIndex || pages_[page].usedFrame + age > frame) {
        return Result<bool>::Success(false);
    }

    if (auto dropped = DropPage(page); !dropped) {
        return Result<bool>::Failure(dropped.Error());
    }

    return Result<bool>::Success(true);
}

Result<void> RadiaSurfaceCache::DropUnused(uint32 age, uint64 frame) noexcept {
    // 목록은 원한 순서다. 읽고 있는 페이지는 순서를 바꾸지 않고 건너뛴다. 자리가 모자랄 때는
    // 그것부터 버려야 한다.
    uint32 page = detail_.First();
    while (page != LinkedIndexList::NoIndex && pages_[page].usedFrame + age <= frame) {
        const uint32 next = detail_.Next(page);
        if (pages_[page].readFrame + age <= frame) {
            if (auto dropped = DropPage(page); !dropped) {
                return dropped;
            }
        }

        page = next;
    }

    return Result<void>::Success();
}

Result<void> RadiaSurfaceCache::TouchCard(uint32 card) noexcept {
    if (cards_[card].touched) {
        return Result<void>::Success();
    }

    if (auto pushed = touchedCards_.TryPushBack(card); !pushed) {
        return pushed;
    }

    cards_[card].touched = true;
    return Result<void>::Success();
}

Result<void> RadiaSurfaceCache::UpdateHierarchy(uint32 cardIndex) noexcept {
    Card& card = cards_[cardIndex];
    card.touched = false;
    for (uint32 level = RadiaMinCardLevel; level <= RadiaMaxCardLevel; ++level) {
        const RadiaResidentLevel& resident = LevelOf(card, level);
        bool used = resident.pageCount == 0;
        for (uint32 index = 0; index < resident.pageCount && !used; ++index) {
            used = pages_[resident.firstPage + index].mapped;
        }

        if (!used) {
            if (auto freed = FreeLevel(cardIndex, level); !freed) {
                return freed;
            }
        }
    }

    UpdateLevelRange(card);
    const RadiaResidentLevel* coarser = nullptr;
    for (const RadiaResidentLevel& resident : card.levels) {
        if (resident.pageCount == 0) {
            continue;
        }

        for (uint32 index = 0; index < resident.pageCount && coarser != nullptr; ++index) {
            RadiaSurfacePage& entry = pages_[resident.firstPage + index];
            if (entry.mapped) {
                continue;
            }

            const RadiaCardLevel& fine = resident.layout;
            const RadiaCardLevel& coarse = coarser->layout;
            const uint32 x = index % fine.pagesX * coarse.pagesX / fine.pagesX;
            const uint32 y = index / fine.pagesX * coarse.pagesY / fine.pagesY;
            const RadiaSurfacePage& parent = pages_[coarser->firstPage + y * coarse.pagesX + x];
            entry.samplePage = parent.samplePage;
            entry.sampleX = parent.sampleX;
            entry.sampleY = parent.sampleY;
            entry.sampleLevelX = parent.sampleLevelX;
            entry.sampleLevelY = parent.sampleLevelY;
            if (auto marked = dirtyPages_.Mark(resident.firstPage + index); !marked) {
                return marked;
            }
        }

        coarser = &resident;
    }

    return dirtyCards_.Mark(cardIndex);
}

} // namespace rocks::render

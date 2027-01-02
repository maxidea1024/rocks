#include <UiCore/CacheRoot.h>

namespace rocks::ui {

namespace {

// 기록 번호의 마지막 값이다. UI 트리는 한 스레드에서 그린다(흐름 방향 세대와 같다).
uint64 LastRecordGeneration = 0;

} // namespace

CacheRoot::CacheRoot(Allocator& allocator) noexcept
    : list_(allocator), scratch_(allocator), entries_(allocator), next_(allocator),
      entryZones_(allocator), nextZones_(allocator), volatileEntries_(allocator),
      changed_(allocator), visited_(allocator), ranges_(allocator), assembled_(allocator) {
}

void CacheRoot::Reset() noexcept {
    root_ = nullptr;
    verticesOnly_ = false;
    generation_ = 0;
    entries_.Clear();
    next_.Clear();
    entryZones_.Clear();
    nextZones_.Clear();
    list_.Clear();
    scratch_.Clear();
    volatileEntries_.Clear();
    changed_.Clear();
    visited_.Clear();
    assembled_.Clear();
    ++revision_;
}

void CacheRoot::SetTheme(const ThemeColors* theme, uint64 revision) noexcept {
    list_.SetTheme(theme, revision);
    scratch_.SetTheme(theme, revision);
    assembled_.SetTheme(theme, revision);
    Reset();
}

void CacheRoot::SetVectorImageResolver(VectorImageResolver* resolver) noexcept {
    list_.SetVectorImageResolver(resolver);
    scratch_.SetVectorImageResolver(resolver);
    assembled_.SetVectorImageResolver(resolver);
    Reset();
}

void CacheRoot::SetFrameTime(const FrameTime& time) noexcept {
    list_.SetFrameTime(time);
    scratch_.SetFrameTime(time);
    assembled_.SetFrameTime(time);
}

void CacheRoot::SetRecordSpace(const AffineTransform2D& space) noexcept {
    if (list_.RecordSpace() == space) {
        return;
    }

    list_.SetRecordSpace(space);
    scratch_.SetRecordSpace(space);
    assembled_.SetRecordSpace(space);
    Reset();
}

void CacheRoot::SetResolvesDeferred(bool resolves) noexcept {
    if (resolvesDeferred_ == resolves) {
        return;
    }

    resolvesDeferred_ = resolves;
    Reset();
}

void CacheRoot::MarkDeferredRoot(usize body) noexcept {
    next_[body].deferredRoot = true;
    next_[next_.Size() - 1].deferredRoot = true;
}

Result<Element::InheritedPaint> CacheRoot::DeferredInheritance(const Entry& entry) const noexcept {
    const Element::InheritedPaint base{1.0f, rootForeground_, rootDisabled_, false, rootPixelSnap_};
    if (entry.element == root_) {
        return Result<Element::InheritedPaint>::Success(base);
    }

    return entry.element->InheritedPaintFrom(*root_, base, scratch_.Theme());
}

const PaintList& CacheRoot::List() const noexcept {
    return list_;
}

uint64 CacheRoot::Revision() const noexcept {
    return revision_;
}

const PaintCacheStats& CacheRoot::LastUpdate() const noexcept {
    return stats_;
}

bool CacheRoot::HasEveryFrameContent() const noexcept {
    return !volatileEntries_.IsEmpty();
}

int32 CacheRoot::HighestLayer() const noexcept {
    return highest_;
}

bool CacheRoot::CanUpdateVertices(uint64 previousRevision) const noexcept {
    return verticesOnly_ && previousRevision + 1 == revision_;
}

Span<const PaintRange> CacheRoot::ChangedRanges() const noexcept {
    return ranges_.View();
}

Result<void> CacheRoot::Update(const Element& root, int32 layer, LinearColor inheritedForeground,
                               bool inheritedDisabled, bool inheritedPixelSnap) noexcept {
    stats_ = {};
    if (root_ != &root || plan_ != root.planRevision_ || layer_ != layer ||
        rootForeground_ != inheritedForeground || rootDisabled_ != inheritedDisabled ||
        rootPixelSnap_ != inheritedPixelSnap) {
        rootForeground_ = inheritedForeground;
        rootDisabled_ = inheritedDisabled;
        rootPixelSnap_ = inheritedPixelSnap;
        return Rebuild(root, layer);
    }

    // volatile 여부만 바뀌었으면 다시 기록하지 않고 항목의 매 프레임 표지만 다시 계산한다
    // (Docs/Design/UiToolkit 20.12절 UV2 — 바뀐 Element는 Paint 무효화로 Refresh가 기록한다).
    if (volatility_ != root.volatilityRevision_) {
        if (auto marked = RemarkVolatile(); !marked) {
            return marked;
        }

        volatility_ = root.volatilityRevision_;
    }

    if (volatileEntries_.IsEmpty() && paint_ == root.subtreePaintRevision_) {
        return Result<void>::Success();
    }

    return Refresh(root, layer);
}

Result<void> CacheRoot::IndexVolatile(Array<Entry>& entries) noexcept {
    usize count = 0;
    for (const Entry& entry : entries) {
        count += entry.everyFrame ? 1 : 0;
    }

    auto reserved = volatileEntries_.TryEnsureCapacity(count);
    if (!reserved) {
        return reserved;
    }

    volatileEntries_.Clear();
    for (usize i = 0; i < entries.Size(); ++i) {
        if (entries[i].everyFrame) {
            (void)volatileEntries_.TryPushBack(i);
        }
    }

    usize volatileIndex = 0;
    for (usize i = 0; i < entries.Size(); ++i) {
        while (volatileIndex < volatileEntries_.Size() && volatileEntries_[volatileIndex] < i) {
            ++volatileIndex;
        }

        entries[i].subtreeVolatile = volatileIndex < volatileEntries_.Size() &&
                                     volatileEntries_[volatileIndex] < entries[i].subtreeEnd;
    }

    return Result<void>::Success();
}

Result<void> CacheRoot::RemarkVolatile() noexcept {
    // 항목은 트리 앞 순서라 부모 본문이 언제나 먼저 온다. 본문·전경 항목 모두 기록 때와 같은
    // 규칙(자기 volatile 또는 물려받은 volatile — Element::PaintSubtree)을 쓴다.
    for (Entry& entry : entries_) {
        bool inherited = entry.parentBody != MaxSize && entries_[entry.parentBody].everyFrame;
        if (entry.deferredRoot) {
            auto chain = DeferredInheritance(entry);
            if (!chain) {
                return Result<void>::Failure(chain.Error());
            }

            inherited = chain.Value().everyFrame;
        }

        entry.everyFrame = inherited || entry.element->IsVolatile();
    }

    return IndexVolatile(entries_);
}

Result<void> CacheRoot::Record(const Element& element, int32 layer, bool overlay, bool everyFrame,
                               int32& highest) noexcept {
    Entry entry{};
    entry.element = &element;
    entry.revision = element.paintRevision_;
    entry.layer = layer;
    entry.overlay = overlay;
    entry.everyFrame = everyFrame;
    entry.subtreeRevision = element.subtreePaintRevision_;
    entry.opacity = scratch_.opacity_;
    entry.nextOpacity = entry.opacity;
    entry.foreground = scratch_.foreground_;
    entry.nextForeground = entry.foreground;
    entry.disabled = scratch_.disabled_;
    entry.pixelSnap = scratch_.pixelSnap_;
    entry.clipped = !scratch_.clips_.IsEmpty();
    if (entry.clipped) {
        entry.clip = scratch_.clips_[scratch_.clips_.Size() - 1];
        // zone 목록은 값을 복사해 둔다(45.7절 SH-F4 1항 — 목록 풀은 Publish·재조립마다 바뀐다).
        if (entry.clip.zoneCount != 0) {
            auto copied =
                CopyZones(scratch_.zones_.View().Slice(entry.clip.zoneFirst, entry.clip.zoneCount));
            if (!copied) {
                return Result<void>::Failure(copied.Error());
            }

            entry.clip.zoneFirst = copied.Value();
        }

        // 장벽 zone 목록도 값으로 둔다(48.2.2절 — 다시 기록할 때 PushRecordedClip이 옮긴다).
        if (entry.clip.hasBarrier && entry.clip.barrier.zoneCount != 0) {
            auto copied = CopyZones(scratch_.zones_.View().Slice(entry.clip.barrier.zoneFirst,
                                                                 entry.clip.barrier.zoneCount));
            if (!copied) {
                return Result<void>::Failure(copied.Error());
            }

            entry.clip.barrier.zoneFirst = copied.Value();
        }
    }

    entry.first = scratch_.Boxes().Size();
    if (overlay) {
        ++stats_.overlayCalls;
    } else {
        ++stats_.paintCalls;
    }

    auto result =
        overlay ? element.PaintOverlayPass(scratch_, layer) : element.OnPaint(scratch_, layer);
    if (!result) {
        return result;
    }

    entry.count = scratch_.Boxes().Size() - entry.first;
    entry.highest = layer;
    for (const auto& box : scratch_.Boxes().Slice(entry.first, entry.count)) {
        entry.highest = entry.highest > box.layer ? entry.highest : box.layer;
    }

    highest = entry.highest;
    return next_.TryPushBack(entry);
}

Result<uint32> CacheRoot::CopyZones(Span<const ClipZone> zones) noexcept {
    const usize first = nextZones_.Size();
    if (zones.Size() > NumericLimits<uint32>::Max() ||
        first > NumericLimits<uint32>::Max() - zones.Size()) {
        return Result<uint32>::Failure(ErrorCode::Overflow);
    }

    auto copied = nextZones_.TryAppend(zones);
    if (!copied) {
        return Result<uint32>::Failure(copied.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(first));
}

bool CacheRoot::HasCurrentClip(const Entry& entry) const noexcept {
    if (entry.clipped == scratch_.clips_.IsEmpty()) {
        return false;
    }

    if (!entry.clipped) {
        return true;
    }

    const auto sameZones = [&](uint32 recordedFirst, uint32 recordedCount, uint32 currentFirst,
                               uint32 currentCount) noexcept {
        if (recordedCount != currentCount) {
            return false;
        }

        for (uint32 i = 0; i < recordedCount; ++i) {
            if (!(entryZones_[recordedFirst + i] == scratch_.zones_[currentFirst + i])) {
                return false;
            }
        }

        return true;
    };
    const PaintList::ClipState& recorded = entry.clip;
    const PaintList::ClipState& current = scratch_.clips_[scratch_.clips_.Size() - 1];
    if (!(recorded.bounds == current.bounds) || recorded.empty != current.empty ||
        recorded.always != current.always || recorded.hasBarrier != current.hasBarrier ||
        recorded.outerBarrierOnly != current.outerBarrierOnly ||
        recorded.barrierOuterBarrierOnly != current.barrierOuterBarrierOnly ||
        !sameZones(recorded.zoneFirst, recorded.zoneCount, current.zoneFirst, current.zoneCount)) {
        return false;
    }

    return !recorded.hasBarrier ||
           (recorded.barrier.bounds == current.barrier.bounds &&
            recorded.barrier.empty == current.barrier.empty &&
            sameZones(recorded.barrier.zoneFirst, recorded.barrier.zoneCount,
                      current.barrier.zoneFirst, current.barrier.zoneCount));
}

Result<bool> CacheRoot::ReuseBranch(const Element& panel, const CacheRoot& local, int32 layer,
                                    bool inheritedVolatile, int32& highest) noexcept {
    const BranchPlace& place = local.place_;
    if (generation_ == 0 || place.generation != generation_ || inheritedVolatile ||
        panel.IsVolatile() || panel.subtreeDeferred_ != 0 || place.plan != panel.planRevision_ ||
        place.volatility != panel.volatilityRevision_ || place.style != panel.styleRevision_ ||
        place.text != panel.textRevision_) {
        return Result<bool>::Success(false);
    }

    const usize begin = place.entry;
    const Entry& body = entries_[begin];
    if (body.subtreeRevision != panel.subtreePaintRevision_ || body.everyFrame ||
        body.subtreeVolatile || body.layer != layer || body.opacity != scratch_.opacity_ ||
        body.foreground != scratch_.foreground_ || body.disabled != scratch_.disabled_ ||
        body.pixelSnap != scratch_.pixelSnap_ || !HasCurrentClip(body)) {
        return Result<bool>::Success(false);
    }

    // 가지의 항목과 상자는 앞 기록에서 이어져 있다. 마지막 항목은 판 자신의 전경이고, 그 최고
    // layer가 가지 전체의 최고 layer다(전경은 자식을 모두 그린 layer에서 시작한다).
    const usize end = body.subtreeEnd;
    const Entry& last = entries_[end - 1];
    const usize firstBox = body.first;
    const usize boxCount = last.first + last.count - firstBox;
    const usize targetEntry = next_.Size();
    const usize targetBox = scratch_.Boxes().Size();
    if (auto reserved = next_.TryEnsureCapacity(targetEntry + (end - begin)); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    auto appended =
        scratch_.AppendBoxesWithPools(list_.Boxes().Slice(firstBox, boxCount), list_.Pools(), 1.0f);
    if (!appended) {
        return Result<bool>::Failure(appended.Error());
    }

    for (usize i = begin; i < end; ++i) {
        Entry moved = entries_[i];
        moved.first = targetBox + (moved.first - firstBox);
        if (moved.clip.zoneCount != 0 && moved.clipped) {
            auto copied =
                CopyZones(entryZones_.View().Slice(moved.clip.zoneFirst, moved.clip.zoneCount));
            if (!copied) {
                return Result<bool>::Failure(copied.Error());
            }

            moved.clip.zoneFirst = copied.Value();
        }

        if (moved.clipped && moved.clip.hasBarrier && moved.clip.barrier.zoneCount != 0) {
            auto copied = CopyZones(entryZones_.View().Slice(moved.clip.barrier.zoneFirst,
                                                             moved.clip.barrier.zoneCount));
            if (!copied) {
                return Result<bool>::Failure(copied.Error());
            }

            moved.clip.barrier.zoneFirst = copied.Value();
        }

        // 판 자신의 본문과 전경은 부르는 쪽이 새 부모를 적는다. 그 사이 항목의 부모는 모두 가지
        // 안에 있다. 지연 뿌리 표시도 지금 기록이 다시 정한다(가지 안에는 지연 요소가 없다).
        const bool own = i == begin || i == end - 1;
        moved.parentBody = own ? MaxSize : targetEntry + (moved.parentBody - begin);
        moved.deferredRoot = false;
        if (!moved.overlay) {
            moved.subtreeEnd = targetEntry + (moved.subtreeEnd - begin);
        }

        // 안쪽 판의 자리도 새 번호로 옮긴다. 다른 cache에 기록되어 자리가 바뀐 판은 그대로 둔다.
        if (moved.branch && i != begin) {
            CacheRoot* inner = moved.element->LocalPaintCache();
            if (inner && inner->place_.generation == generation_ && inner->place_.entry == i) {
                inner->place_.generation = nextGeneration_;
                inner->place_.entry = targetEntry + (i - begin);
            }
        }

        (void)next_.TryPushBack(moved);
    }

    highest = last.highest;
    ++stats_.reusedBranches;
    stats_.reusedEntries += end - begin;
    return Result<bool>::Success(true);
}

void CacheRoot::PlaceBranch(const Element& panel, CacheRoot& local, usize body) noexcept {
    next_[body].branch = true;
    local.place_ = {nextGeneration_,      body,
                    panel.planRevision_,  panel.volatilityRevision_,
                    panel.styleRevision_, panel.textRevision_};
}

Result<void> CacheRoot::Rebuild(const Element& root, int32 layer) noexcept {
    nextGeneration_ = ++LastRecordGeneration;
    scratch_.Clear();
    scratch_.foreground_ = rootForeground_;
    scratch_.disabled_ = rootDisabled_;
    scratch_.pixelSnap_ = rootPixelSnap_;
    next_.Clear();
    nextZones_.Clear();
    const uint64 plan = root.planRevision_;
    const uint64 paint = root.subtreePaintRevision_;
    const uint64 volatility = root.volatilityRevision_;
    int32 highest = layer;
    // 안쪽 cache의 루트가 자기도 지연이면, 받는 목록에서 지연 여부가 이미 정해졌으므로 기록
    // 안에서는 제자리로 그린다(48.3절 — 아니면 루트가 이 기록의 지연 목록에 들어가 버려져 내용이
    // 빈다).
    if (!resolvesDeferred_ && root.IsPaintDeferred()) {
        scratch_.resolvingDeferred_ = &root;
    }

    auto recorded = root.PaintSubtree(scratch_, layer, highest, this, false);
    if (!recorded) {
        return recorded;
    }

    // 창 cache는 지연 요소를 내용 위에 항목으로 기록한다(48.3절). root_는 아래 Publish 전이라
    // 아직 옛 값일 수 있어 지연 뿌리 상속은 root를 직접 쓴다. 안쪽 cache가 받은 지연은 Publish가
    // 버린다(주인이 QueueDeferredDescendants로 받는 목록에 넣는다).
    if (resolvesDeferred_) {
        const Element::InheritedPaint base{1.0f, rootForeground_, rootDisabled_, false,
                                           rootPixelSnap_};
        auto resolved = root.PaintDeferredQueue(scratch_, 0, 0, highest, this, base);
        if (!resolved) {
            return resolved;
        }
    }

    if (plan != root.planRevision_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto indexed = IndexVolatile(next_); !indexed) {
        return indexed;
    }

    stats_.rebuilt = true;
    generation_ = nextGeneration_;
    volatility_ = volatility;
    verticesOnly_ = false;
    root_ = &root;
    plan_ = plan;
    paint_ = paint;
    layer_ = layer;
    highest_ = highest;
    Publish();
    return Result<void>::Success();
}

Result<void> CacheRoot::Refresh(const Element& root, int32 layer) noexcept {
    const uint64 paint = root.subtreePaintRevision_;
    changed_.Clear();
    visited_.Clear();
    Span<const usize> dirty = volatileEntries_.View();
    if (paint != paint_) {
        for (usize i = 0; i < entries_.Size(); ++i) {
            Entry& entry = entries_[i];
            float inherited =
                entry.parentBody == MaxSize ? 1.0f : entries_[entry.parentBody].nextOpacity;
            LinearColor inheritedForeground = entry.parentBody == MaxSize
                                                  ? rootForeground_
                                                  : entries_[entry.parentBody].nextForeground;
            // 지연 뿌리는 부모 본문이 없어 조상 사슬로 다시 구한다(48.3절).
            if (entry.deferredRoot) {
                auto chain = DeferredInheritance(entry);
                if (!chain) {
                    return Result<void>::Failure(chain.Error());
                }

                inherited = chain.Value().opacity;
                inheritedForeground = chain.Value().foreground;
            }

            entry.nextOpacity = inherited * entry.element->GetRenderOpacity();
            entry.nextForeground = entry.element->ResolveForeground(
                scratch_.Theme(), inheritedForeground, entry.disabled);
            const bool inheritedChanged =
                entry.nextOpacity != entry.opacity || entry.nextForeground != entry.foreground;
            if (!entry.overlay) {
                if (entry.subtreeRevision == entry.element->subtreePaintRevision_ &&
                    !entry.subtreeVolatile && !inheritedChanged) {
                    i = entry.subtreeEnd - 1;
                    continue;
                }

                if (entry.subtreeRevision != entry.element->subtreePaintRevision_) {
                    auto visited = visited_.TryPushBack(i);
                    if (!visited) {
                        return visited;
                    }
                }
            }

            if (inheritedChanged || entry.everyFrame ||
                entry.revision != entry.element->paintRevision_) {
                auto queued = changed_.TryPushBack(i);
                if (!queued) {
                    return queued;
                }
            }
        }

        dirty = changed_.View();
    }

    if (dirty.IsEmpty()) {
        for (usize i : visited_) {
            entries_[i].subtreeRevision = entries_[i].element->subtreePaintRevision_;
        }

        paint_ = paint;
        return Result<void>::Success();
    }

    scratch_.Clear();
    next_.Clear();
    nextZones_.Clear();
    bool movedRanges = false;
    usize previousCount = 0;
    for (usize i : dirty) {
        const Entry& entry = entries_[i];
        if (entry.clipped) {
            auto pushed = scratch_.PushRecordedClip(
                entry.clip, entryZones_.View().Slice(entry.clip.zoneFirst, entry.clip.zoneCount),
                entry.clip.hasBarrier ? entryZones_.View().Slice(entry.clip.barrier.zoneFirst,
                                                                 entry.clip.barrier.zoneCount)
                                      : Span<const ClipZone>{});
            if (!pushed) {
                return pushed;
            }
        }

        int32 highest = entry.layer;
        scratch_.opacity_ = paint != paint_ ? entry.nextOpacity : entry.opacity;
        scratch_.foreground_ = paint != paint_ ? entry.nextForeground : entry.foreground;
        scratch_.disabled_ = entry.disabled;
        scratch_.pixelSnap_ = entry.pixelSnap;
        auto painted =
            Record(*entry.element, entry.layer, entry.overlay, entry.everyFrame, highest);
        if (entry.clipped) {
            scratch_.PopClip();
        }

        if (!painted) {
            return painted;
        }

        if (plan_ != root.planRevision_) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        // 형제와 전경의 시작 레이어가 바뀌면 트리 순서로 다시 계산한다.
        if (highest != entry.highest) {
            return Rebuild(root, layer);
        }

        movedRanges |= next_[next_.Size() - 1].count != entry.count;
        // 선·삼각형·유리·stencil clip 기록은 풀을 가리켜 제자리 덮어쓰기(정점만 갱신)를 할 수
        // 없다 — 다시 조립한다(Docs/Design/UiToolkit 30.2절·43.5절 2·45.7절 SH-F4 1항, topology를
        // 다시 만든다). 그래서 zone 각도만 바뀐 변경도 새 배치가 된다.
        const auto hasPoints = [](Span<const PaintBox> boxes) noexcept {
            for (const PaintBox& box : boxes) {
                if (box.kind != PaintBoxKind::Box || box.operation == PaintOperation::Glass ||
                    box.clipZoneCount != 0) {
                    return true;
                }
            }

            return false;
        };
        const Entry& replacement = next_[next_.Size() - 1];
        movedRanges = movedRanges || hasPoints(list_.Boxes().Slice(entry.first, entry.count)) ||
                      hasPoints(scratch_.Boxes().Slice(replacement.first, replacement.count));
        previousCount += entry.count;
    }

    bool different = movedRanges;
    if (movedRanges) {
        const usize unchanged = list_.Boxes().Size() - previousCount;
        if (scratch_.Boxes().Size() > MaxSize - unchanged) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        assembled_.Clear();
        auto reserve = assembled_.boxes_.TryEnsureCapacity(unchanged + scratch_.Boxes().Size());
        if (!reserve) {
            return reserve;
        }

        usize cursor = 0;
        for (usize i = 0; i < entries_.Size(); ++i) {
            Entry& entry = entries_[i];
            auto commands = list_.Boxes().Slice(entry.first, entry.count);
            PaintRecordPools pools = list_.Pools();
            if (cursor < dirty.Size() && dirty[cursor] == i) {
                const Entry& replacement = next_[cursor++];
                commands = scratch_.Boxes().Slice(replacement.first, replacement.count);
                pools = scratch_.Pools();
                entry.count = replacement.count;
                entry.opacity = replacement.opacity;
                entry.foreground = replacement.foreground;
                entry.revision = replacement.revision;
            }

            entry.first = assembled_.Boxes().Size();
            // 선·삼각형 점·유리 값은 조립 목록 풀로 옮긴다(상자 용량은 위에서 잡았다).
            auto appended = assembled_.AppendBoxesWithPools(commands, pools, 1.0f);
            if (!appended) {
                // 앞쪽 항목은 이미 새 번호라 옛 목록과 맞지 않는다. 다음 Update가 이 항목들을 쓰지
                // 않고(재사용 포함) 처음부터 기록하게 한다. 공개한 목록은 그대로 둔다.
                root_ = nullptr;
                generation_ = 0;
                return appended;
            }
        }

        auto previous = Move(list_);
        list_ = Move(assembled_);
        assembled_ = Move(previous);
        verticesOnly_ = false;
    } else {
        auto reserved = ranges_.TryEnsureCapacity(dirty.Size());
        if (!reserved) {
            return reserved;
        }

        // 같은 판을 뒤늦게 소비하는 호스트를 위해 실제 변경이 생긴 시점에만 이전 범위를 교체한다.
        bool compatible = true;
        // 개수가 같은 색·진행률·volatile 갱신은 바뀐 명령 범위만 덮어쓴다.
        for (usize i = 0; i < dirty.Size(); ++i) {
            Entry& entry = entries_[dirty[i]];
            const Entry& replacement = next_[i];
            bool changed = false;
            for (usize j = 0; j < entry.count; ++j) {
                auto& old = list_.boxes_[entry.first + j];
                const auto& updated = scratch_.boxes_[replacement.first + j];
                if (old == updated) {
                    continue;
                }

                compatible &=
                    old.layer == updated.layer && old.resource == updated.resource &&
                    old.material == updated.material && old.noEncode == updated.noEncode &&
                    old.blend == updated.blend && old.operation == updated.operation &&
                    old.cornerRadius == updated.cornerRadius &&
                    old.roundedBox == updated.roundedBox &&
                    old.roundedSize == updated.roundedSize &&
                    old.outlineWidth == updated.outlineWidth &&
                    old.outlineColor == updated.outlineColor &&
                    old.shadowSigma == updated.shadowSigma &&
                    old.shadowOffset == updated.shadowOffset &&
                    old.shadowSpread == updated.shadowSpread &&
                    old.shadowSourceRadius == updated.shadowSourceRadius &&
                    old.hasClip == updated.hasClip && old.emptyClip == updated.emptyClip &&
                    old.blurStrength == updated.blurStrength &&
                    old.blurKernel == updated.blurKernel &&
                    old.distanceField == updated.distanceField &&
                    (!old.hasClip || old.clip == updated.clip);
                old = updated;
                changed = true;
            }

            if (changed) {
                if (!different) {
                    ranges_.Clear();
                }

                different = true;
                (void)ranges_.TryPushBack({entry.first, entry.count});
            }

            entry.opacity = replacement.opacity;
            entry.foreground = replacement.foreground;
            entry.revision = replacement.revision;
        }

        if (different) {
            verticesOnly_ = compatible;
        }
    }

    if (root.subtreePaintRevision_ == paint) {
        for (usize i : visited_) {
            entries_[i].subtreeRevision = entries_[i].element->subtreePaintRevision_;
        }
    }

    paint_ = paint;
    if (different) {
        ++revision_;
    }

    return Result<void>::Success();
}

void CacheRoot::Publish() noexcept {
    // 공개 기록에는 지연 항목이 없다 — 창 cache는 풀어서 항목으로 두었고, 안쪽 cache와 Refresh의
    // 재기록 중 들어온 지연은 버린다(48.3절).
    scratch_.deferred_.Clear();
    scratch_.deferredPopups_.Clear();
    scratch_.resolvingDeferred_ = nullptr;
    auto previous = Move(list_);
    list_ = Move(scratch_);
    scratch_ = Move(previous);
    auto previousEntries = Move(entries_);
    entries_ = Move(next_);
    next_ = Move(previousEntries);
    auto previousZones = Move(entryZones_);
    entryZones_ = Move(nextZones_);
    nextZones_ = Move(previousZones);
    ++revision_;
}

} // namespace rocks::ui

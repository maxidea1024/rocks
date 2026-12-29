#include <ControlRig/RigHierarchy.h>

#include <Core/Math/MathUtility.h>

namespace rocks {

RigHierarchy::RigHierarchy(Allocator& allocator) noexcept
    : elements_(allocator), links_(allocator), controls_(allocator), curves_(allocator),
      tags_(allocator), metadata_(allocator), indices_(allocator), modules_(allocator),
      shortIndices_(allocator), stack_(allocator), visits_(allocator), ranks_(allocator) {
}

RigHierarchy::RigHierarchy(RigHierarchy&& other) noexcept
    : elements_(Move(other.elements_)), links_(Move(other.links_)),
      controls_(Move(other.controls_)), curves_(Move(other.curves_)), tags_(Move(other.tags_)),
      freeTag_(other.freeTag_), metadata_(Move(other.metadata_)),
      freeMetadata_(other.freeMetadata_), ownMetadata_(other.ownMetadata_),
      indices_(Move(other.indices_)), modules_(Move(other.modules_)),
      shortIndices_(Move(other.shortIndices_)), topologyVersion_(other.topologyVersion_),
      stack_(Move(other.stack_)), visits_(Move(other.visits_)), visit_(other.visit_),
      ranks_(Move(other.ranks_)) {
    other.MarkRanksStale();
    other.freeTag_ = NoElement;
    other.freeMetadata_ = NoElement;
    other.ownMetadata_ = NoElement;
    other.visit_ = 0;
    ++other.topologyVersion_;
}

RigHierarchy& RigHierarchy::operator=(RigHierarchy&& other) noexcept {
    if (this == &other) {
        return *this;
    }

    elements_ = Move(other.elements_);
    links_ = Move(other.links_);
    controls_ = Move(other.controls_);
    curves_ = Move(other.curves_);
    tags_ = Move(other.tags_);
    freeTag_ = other.freeTag_;
    metadata_ = Move(other.metadata_);
    freeMetadata_ = other.freeMetadata_;
    ownMetadata_ = other.ownMetadata_;
    indices_ = Move(other.indices_);
    modules_ = Move(other.modules_);
    shortIndices_ = Move(other.shortIndices_);
    stack_ = Move(other.stack_);
    visits_ = Move(other.visits_);
    ranks_ = Move(other.ranks_);
    MarkRanksStale();
    other.MarkRanksStale();
    visit_ = other.visit_;
    // 번호를 기억한 쪽이 어느 객체에서 왔든 다시 찾게 한다.
    topologyVersion_ = math::Max(topologyVersion_, other.topologyVersion_) + 1;
    other.freeTag_ = NoElement;
    other.freeMetadata_ = NoElement;
    other.ownMetadata_ = NoElement;
    other.visit_ = 0;
    ++other.topologyVersion_;
    return *this;
}

Result<void> RigHierarchy::CopyFrom(const RigHierarchy& source) noexcept {
    if (this == &source) {
        return Result<void>::Success();
    }

    // 자리를 모두 얻은 뒤에 바꾼다.
    const usize count = source.elements_.Size();
    if (auto reserved = elements_.TryEnsureCapacity(count); !reserved) {
        return reserved;
    }

    if (auto reserved = links_.TryEnsureCapacity(source.links_.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = controls_.TryEnsureCapacity(source.controls_.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = curves_.TryEnsureCapacity(source.curves_.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = tags_.TryEnsureCapacity(source.tags_.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = indices_.Reserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = modules_.TryEnsureCapacity(source.modules_.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = shortIndices_.Reserve(source.shortIndices_.Count()); !reserved) {
        return reserved;
    }

    if (auto reserved = stack_.TryEnsureCapacity(count); !reserved) {
        return reserved;
    }

    if (auto reserved = visits_.TryEnsureCapacity(count); !reserved) {
        return reserved;
    }

    if (auto reserved = ranks_.TryEnsureCapacity(count * PoseCount); !reserved) {
        return reserved;
    }

    if (auto reserved = ReserveMetadata(source); !reserved) {
        return reserved;
    }

    const auto copy = [](auto& to, const auto& from) noexcept {
        to.Clear();
        const auto copied = to.TryAppend(from.View());
        ROCKS_ASSERT(copied.IsOk());
    };
    copy(elements_, source.elements_);
    copy(links_, source.links_);
    copy(controls_, source.controls_);
    copy(curves_, source.curves_);
    copy(tags_, source.tags_);
    copy(visits_, source.visits_);
    copy(modules_, source.modules_);
    CopyMetadata(source);
    MarkRanksStale();
    freeTag_ = source.freeTag_;
    visit_ = source.visit_;
    stack_.Clear();
    indices_.Clear();
    shortIndices_.Clear();
    for (uint32 element = 0; element < ElementCount(); ++element) {
        const Element& entry = elements_[element];
        const auto inserted = indices_.Insert(entry.key, element);
        ROCKS_ASSERT(inserted.IsOk());
        if (entry.module != NoModule) {
            const auto added = shortIndices_.Insert(ShortKey(entry), element);
            ROCKS_ASSERT(added.IsOk());
        }
    }

    // 옮겨 온 메타데이터의 요소가 source의 번호를 기억할 수 있으므로 source의 앞 값과도 달라야
    // 한다.
    topologyVersion_ = math::Max(topologyVersion_, source.topologyVersion_) + 1;
    return Result<void>::Success();
}

uint32 RigHierarchy::Find(const RigElementKey& key) const noexcept {
    const uint32* found = indices_.Find(key);
    return found != nullptr ? *found : NoElement;
}

uint32 RigHierarchy::FindModule(Name name) const noexcept {
    for (uint32 module = 0; module < modules_.Size(); ++module) {
        if (modules_[module].name == name) {
            return module;
        }
    }

    return NoModule;
}

bool RigHierarchy::HasShortNamesake(const RigElementKey& key) const noexcept {
    for (uint32 module = 0; module < modules_.Size(); ++module) {
        if (shortIndices_.Find(RigModuleElementKey{module, key}) != nullptr) {
            return true;
        }
    }

    return false;
}

uint32 RigHierarchy::FindFrom(uint32 module, const RigElementKey& key) const noexcept {
    if (module != NoModule) {
        if (const uint32* const found = shortIndices_.Find(RigModuleElementKey{module, key})) {
            return *found;
        }
    }

    return Find(key);
}

double RigHierarchy::CurveValue(uint32 element) const noexcept {
    const Curve& curve = CurveOf(element);
    return curve.hasValue ? curve.value : 0.0;
}

bool RigHierarchy::HasCurveValue(uint32 element) const noexcept {
    return CurveOf(element).hasValue;
}

bool RigHierarchy::SetCurveValue(uint32 element, double value) noexcept {
    ROCKS_ASSERT(Kind(element) == RigElementKind::Curve);
    if (!math::IsFinite(value)) {
        return false;
    }

    curves_[elements_[element].detail] = Curve{value, true};
    return true;
}

void RigHierarchy::ClearCurveValue(uint32 element) noexcept {
    ROCKS_ASSERT(Kind(element) == RigElementKind::Curve);
    curves_[elements_[element].detail] = Curve{};
}

uint32 RigHierarchy::TagCount(uint32 element, uint32 module) const noexcept {
    uint32 count = 0;
    for (uint32 index = elements_[element].firstTag; index != NoElement;
         index = tags_[index].next) {
        count += tags_[index].module == module ? 1 : 0;
    }

    return count;
}

void RigHierarchy::CopyTags(uint32 element, Span<Name> out, uint32 module) const noexcept {
    uint32 count = 0;
    for (uint32 index = elements_[element].firstTag; index != NoElement;
         index = tags_[index].next) {
        if (tags_[index].module == module) {
            ROCKS_ASSERT(count < out.Size());
            out[count++] = tags_[index].name;
        }
    }
}

bool RigHierarchy::HasTag(uint32 element, Name tag, uint32 module) const noexcept {
    for (uint32 index = elements_[element].firstTag; index != NoElement;
         index = tags_[index].next) {
        ++visitedCount_;
        if (tags_[index].name == tag && tags_[index].module == module) {
            return true;
        }
    }

    return false;
}

Result<void> RigHierarchy::AddTag(uint32 element, Name tag, uint32 module) noexcept {
    if (!tag.IsValid() || tag.IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (HasTag(element, tag, module)) {
        return Result<void>::Success();
    }

    uint32 index = freeTag_;
    if (index != NoElement) {
        freeTag_ = tags_[index].next;
    } else {
        index = static_cast<uint32>(tags_.Size());
        if (auto added = tags_.TryPushBack(Tag{}); !added) {
            return added;
        }
    }

    tags_[index] = Tag{tag, module, NoElement};
    uint32* last = &elements_[element].firstTag;
    while (*last != NoElement) {
        last = &tags_[*last].next;
    }

    *last = index;
    return Result<void>::Success();
}

bool RigHierarchy::RemoveTag(uint32 element, Name tag, uint32 module) noexcept {
    uint32* previous = &elements_[element].firstTag;
    while (*previous != NoElement) {
        ++visitedCount_;
        const uint32 index = *previous;
        if (tags_[index].name == tag && tags_[index].module == module) {
            *previous = tags_[index].next;
            tags_[index].next = freeTag_;
            freeTag_ = index;
            return true;
        }

        previous = &tags_[index].next;
    }

    return false;
}

} // namespace rocks

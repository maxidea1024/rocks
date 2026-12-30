// 지형 GUID 색인(Docs/Design/Terrain 2.7절 TN2c1 — UE ULandscapeInfo).
#include <Base/Compiler.h>
#include <Core/Algorithms.h>
#include <Terrain/World/TerrainInfo.h>

namespace rocks {

namespace {

// 행 우선 정렬용 칸 키와 handle이다.
struct TerrainInfoOrderedComponent {
    IntVec2 key{};
    ObjectHandle component{};
};

bool TerrainInfoRowMajorLess(const TerrainInfoOrderedComponent& left,
                             const TerrainInfoOrderedComponent& right) noexcept {
    if (left.key.y != right.key.y) {
        return left.key.y < right.key.y;
    }

    return left.key.x < right.key.x;
}

} // namespace

TerrainInfo::TerrainInfo(const Guid& guid) noexcept : guid_(guid) {
}

bool TerrainInfo::IsRegistered(ObjectHandle proxy) const noexcept {
    for (const ObjectHandle registered : proxies_) {
        if (registered == proxy) {
            return true;
        }
    }

    return false;
}

#if ROCKS_WITH_EDITOR_DATA
const TerrainInfoLayer* TerrainInfo::FindLayer(Name layerName) const noexcept {
    for (const TerrainInfoLayer& layer : layers_) {
        if (layer.layerName == layerName) {
            return &layer;
        }
    }

    return nullptr;
}
#endif

ObjectHandle TerrainInfo::FindComponent(IntVec2 key) const noexcept {
    const ComponentEntry* found = components_.Find(PackKey(key));
    return found != nullptr ? found->component : ObjectHandle{};
}

ObjectHandle TerrainInfo::FindCollisionComponent(IntVec2 key) const noexcept {
    const ComponentEntry* found = collisionComponents_.Find(PackKey(key));
    return found != nullptr ? found->component : ObjectHandle{};
}

Optional<IntVec2> TerrainInfo::CollisionComponentKey(ObjectHandle component) const noexcept {
    const uint64* packed = collisionKeys_.Find(component);
    if (packed == nullptr) {
        return Optional<IntVec2>{};
    }

    return Optional<IntVec2>{UnpackKey(*packed)};
}

Optional<IntVec2> TerrainInfo::ComponentKey(ObjectHandle component) const noexcept {
    const uint64* packed = componentKeys_.Find(component);
    if (packed == nullptr) {
        return Optional<IntVec2>{};
    }

    return Optional<IntVec2>{UnpackKey(*packed)};
}

ObjectHandle TerrainInfo::ComponentProxy(IntVec2 key) const noexcept {
    const ComponentEntry* found = components_.Find(PackKey(key));
    return found != nullptr ? found->proxy : ObjectHandle{};
}

bool TerrainInfo::ComponentBounds(IntVec2& minimum, IntVec2& maximum) const noexcept {
    if (!hasBounds_) {
        return false;
    }

    minimum = boundsMin_;
    maximum = boundsMax_;
    return true;
}

Result<void> TerrainInfo::ComponentsInRowMajorOrder(Array<ObjectHandle>& out) const noexcept {
    out.Clear();
    Array<TerrainInfoOrderedComponent> ordered(TerrainAllocator());
    if (auto reserved = ordered.TryReserve(components_.Count()); !reserved) {
        return reserved;
    }

    components_.ForEach([&](const uint64 packed, const ComponentEntry& entry) noexcept {
        (void)ordered.TryPushBack(TerrainInfoOrderedComponent{UnpackKey(packed), entry.component});
    });
    algo::Sort(ordered.View(), &TerrainInfoRowMajorLess);
    if (auto reserved = out.TryReserve(ordered.Size()); !reserved) {
        return reserved;
    }

    for (const TerrainInfoOrderedComponent& entry : ordered) {
        (void)out.TryPushBack(entry.component);
    }

    return Result<void>::Success();
}

uint64 TerrainInfo::PackKey(IntVec2 key) noexcept {
    return (static_cast<uint64>(static_cast<uint32>(key.x)) << 32) |
           static_cast<uint64>(static_cast<uint32>(key.y));
}

IntVec2 TerrainInfo::UnpackKey(uint64 packed) noexcept {
    return IntVec2{static_cast<int32>(static_cast<uint32>(packed >> 32)),
                   static_cast<int32>(static_cast<uint32>(packed))};
}

void TerrainInfo::RecomputeBounds() noexcept {
    hasBounds_ = false;
    components_.ForEach([&](const uint64 packed, const ComponentEntry&) noexcept {
        const IntVec2 key = UnpackKey(packed);
        if (!hasBounds_) {
            boundsMin_ = key;
            boundsMax_ = key;
            hasBounds_ = true;
            return;
        }

        boundsMin_.x = key.x < boundsMin_.x ? key.x : boundsMin_.x;
        boundsMin_.y = key.y < boundsMin_.y ? key.y : boundsMin_.y;
        boundsMax_.x = key.x > boundsMax_.x ? key.x : boundsMax_.x;
        boundsMax_.y = key.y > boundsMax_.y ? key.y : boundsMax_.y;
    });
}

void TerrainInfo::ComponentsChanged() noexcept {
#if ROCKS_WITH_EDITOR_DATA
    ++componentsRevision_;
    DiscardHeightQuery();
#endif
}

uint64 TerrainInfo::RenderRevision(ObjectHandle component) const noexcept {
    const uint64* key = componentKeys_.Find(component);
    const ComponentEntry* entry = key == nullptr ? nullptr : components_.Find(*key);
    return entry == nullptr ? 0 : entry->renderRevision;
}

#if ROCKS_WITH_EDITOR_DATA
uint64 TerrainInfo::EditRevision(ObjectHandle component) const noexcept {
    const uint64* own = editRevisions_.Find(component);
    return own != nullptr && *own > fullEditRevision_ ? *own : fullEditRevision_;
}

uint64 TerrainInfo::MergedRevision(ObjectHandle component) const noexcept {
    const uint64* key = componentKeys_.Find(component);
    const ComponentEntry* entry = key == nullptr ? nullptr : components_.Find(*key);
    return entry == nullptr ? 0 : entry->mergedRevision;
}

void TerrainInfo::NoteEdited(ObjectHandle component) noexcept {
    ++editRevision_;
    if (uint64* own = editRevisions_.Find(component)) {
        *own = editRevision_;
        return;
    }

    // 적을 자리가 없으면 모두 바뀐 것으로 둔다. 더 많이 다시 만들 뿐 놓치지 않는다.
    if (!editRevisions_.Insert(component, editRevision_)) {
        fullEditRevision_ = editRevision_;
    }
}

void TerrainInfo::NoteAllEdited() noexcept {
    ++editRevision_;
    fullEditRevision_ = editRevision_;
}

void TerrainInfo::DiscardHeightQuery() noexcept {
    // 질의 객체가 사본 배열을 빌리므로 먼저 버린다.
    heightQuery_ = NullOpt;
    queryComponents_.Clear();
    queryIndices_.Clear();
    queryHeights_.Clear();
    queryHoles_.Clear();
    queryPartial_ = false;
    queryFailed_ = false;
}
#endif

} // namespace rocks

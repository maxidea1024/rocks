#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Renderer/RadiaMeshCardTable.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

namespace {

// 열쇠가 같은 메시가 정말 같은 카드를 가져왔는가다.
bool HasSameCards(const RadiaMeshCardSet& set, const RenderMeshCardsDesc& desc) noexcept {
    if (set.boundsMin != desc.boundsMin || set.boundsMax != desc.boundsMax ||
        set.mostlyTwoSided != desc.mostlyTwoSided || set.cards.Size() != desc.cards.Size()) {
        return false;
    }

    for (usize index = 0; index < desc.cards.Size(); ++index) {
        const RenderMeshCard& left = set.cards[index];
        const RenderMeshCard& right = desc.cards[index];
        if (left.center != right.center || left.halfExtent != right.halfExtent ||
            left.direction != right.direction) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<void> RadiaMeshCardTable::Track(uint32 meshIndex, const RenderMeshCardsDesc& desc,
                                       const RenderMeshShapeKey& shapeKey) noexcept {
    if (SetOf(meshIndex) != NoSet) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (meshIndex >= setOfMesh_.Size()) {
        if (auto grown = setOfMesh_.TryEnsureCapacity(usize{meshIndex} + 1); !grown) {
            return grown;
        }

        while (setOfMesh_.Size() <= meshIndex) {
            (void)setOfMesh_.TryPushBack(NoSet);
        }
    }

    bool isShareable = !shapeKey.IsNull();
    if (const uint32* const found = isShareable ? setOfShape_.Find(shapeKey) : nullptr;
        found != nullptr) {
        RadiaMeshCardSet& shared = *sets_[*found];
        if (HasSameCards(shared, desc)) {
            ++shared.meshes;
            setOfMesh_[meshIndex] = *found;
            return Result<void>::Success();
        }

        isShareable = false;
        Log::Error(LogRenderer,
                   "Mesh {Index} has the shape key of another mesh but different Radia cards; it "
                   "keeps its own copy",
                   meshIndex);
    }

    auto made = UniquePtr<RadiaMeshCardSet>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    RadiaMeshCardSet& set = *made.Value();
    if (auto copied = set.cards.TryAppend(desc.cards); !copied) {
        return copied;
    }

    // 새 자리면 빈 자리 목록도 함께 늘린다(지울 때 할당하지 않는다).
    if (freeSets_.IsEmpty()) {
        const usize count = sets_.Size() + 1;
        if (auto grown = sets_.TryEnsureCapacity(count); !grown) {
            return grown;
        }

        if (auto grown = freeSets_.TryEnsureCapacity(count); !grown) {
            return grown;
        }

        (void)freeSets_.TryPushBack(static_cast<uint32>(sets_.Size()));
        (void)sets_.TryPushBack(UniquePtr<RadiaMeshCardSet>());
    }

    const uint32 index = freeSets_.Last();
    if (isShareable) {
        if (auto keyed = setOfShape_.Insert(shapeKey, index); !keyed) {
            return Result<void>::Failure(keyed.Error());
        }

        set.shapeKey = shapeKey;
    }

    set.boundsMin = desc.boundsMin;
    set.boundsMax = desc.boundsMax;
    set.mostlyTwoSided = desc.mostlyTwoSided;
    set.serial = nextSerial_++;
    (void)freeSets_.TryPopBack();
    sets_[index] = Move(made.Value());
    setOfMesh_[meshIndex] = index;
    return Result<void>::Success();
}

void RadiaMeshCardTable::Untrack(uint32 meshIndex) noexcept {
    const uint32 index = SetOf(meshIndex);
    if (index == NoSet) {
        return;
    }

    setOfMesh_[meshIndex] = NoSet;
    RadiaMeshCardSet& set = *sets_[index];
    if (--set.meshes != 0) {
        return;
    }

    if (!set.shapeKey.IsNull()) {
        (void)setOfShape_.Erase(set.shapeKey);
    }

    sets_[index].Reset();
    (void)freeSets_.TryPushBack(index);
}

} // namespace rocks::render

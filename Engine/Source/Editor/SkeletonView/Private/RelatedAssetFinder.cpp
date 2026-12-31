#include <SkeletonView/RelatedAssetFinder.h>

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AssetDatabase/AssetIndex.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/NativeClass.h>
#include <Object/TypeRegistry.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>
#include <SkeletonView/RelatedAssetHistory.h>

namespace rocks::editor {

namespace related_asset_finder_file {

namespace {

constexpr uint32 HardKind = DependencyKindBit(PackageDependencyKind::Hard);
constexpr uint32 SoftKind = DependencyKindBit(PackageDependencyKind::Soft);

using Entries = Array<const AssetIndexEntry*>;

bool IsEarlierId(AssetId left, AssetId right) noexcept {
    return left.value.high != right.value.high ? left.value.high < right.value.high
                                               : left.value.low < right.value.low;
}

bool HasSortedId(Span<const AssetId> sorted, AssetId id) noexcept {
    const usize at = algo::LowerBound(sorted, id, IsEarlierId);
    return at < sorted.Size() && sorted[at] == id;
}

bool HasId(Span<const AssetId> ids, AssetId id) noexcept {
    for (const AssetId each : ids) {
        if (each == id) {
            return true;
        }
    }

    return false;
}

// entry가 ids 가운데 하나를 kinds 종류로 참조하는지다.
bool RefersToAny(const AssetIndexEntry& entry, uint32 kinds, Span<const AssetId> ids) noexcept {
    for (const PackageDependencyEntry& dependency : entry.dependencies) {
        if ((DependencyKindBit(dependency.kind) & kinds) != 0 && HasId(ids, dependency.asset)) {
            return true;
        }
    }

    return false;
}

template <class T>
bool SameItems(Span<const T> left, Span<const T> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize at = 0; at < left.Size(); ++at) {
        if (!(left[at] == right[at])) {
            return false;
        }
    }

    return true;
}

// 한 번의 찾기다(20.3절). slots와 related를 처음부터 채운다.
class RelatedAssetSearch {
public:
    RelatedAssetSearch(Allocator& allocator, const AssetIndex& index, TypeRegistry& types,
                       const RelatedAssetSubject& subject,
                       const RelatedAssetHistory& history) noexcept
        : allocator_(allocator), index_(index), types_(types), subject_(subject), history_(history),
          skeletons_(allocator), slots_(allocator), related_(allocator) {
    }

    Result<void> Run() noexcept {
        Result<void> done = CollectSkeletons();
        if (done) {
            done = AddKind(RelatedAssetKind::Skeleton, ObjectTypeIdOf<Skeleton>(), nullptr,
                           subject_.skeleton);
        }

        if (done) {
            done = AddKind(RelatedAssetKind::SkeletalMesh, ObjectTypeIdOf<SkeletalMesh>(), nullptr,
                           subject_.previewMesh);
        }

        // 물리 에셋의 기준이다. 스킨 메시 창이면 창의 메시다.
        const AssetId mesh =
            !slots_.IsEmpty() && slots_[slots_.Size() - 1].kind == RelatedAssetKind::SkeletalMesh
                ? slots_[slots_.Size() - 1].shown
                : AssetId{};
        if (done) {
            done = AddKind(RelatedAssetKind::Animation, ObjectTypeIdOf<AnimationAsset>(), &types_,
                           AssetId{});
        }

        if (done) {
            done = AddKind(RelatedAssetKind::AnimationGraph, ObjectTypeIdOf<AnimationGraph>(),
                           nullptr, AssetId{});
        }

        if (done) {
            done = AddPhysicsAssets(mesh);
        }

        return done;
    }

    Array<RelatedAssetSlot>& Slots() noexcept {
        return slots_;
    }

    Array<AssetId>& Related() noexcept {
        return related_;
    }

private:
    // 기준 스켈레톤과 서로 호환된다고 적은 스켈레톤이다. 한 단계만 본다.
    Result<void> CollectSkeletons() noexcept {
        if (subject_.skeleton.IsNull()) {
            return Result<void>::Success();
        }

        if (auto added = skeletons_.TryPushBack(subject_.skeleton); !added) {
            return added;
        }

        if (const auto own = index_.FindById(subject_.skeleton); own) {
            for (const PackageDependencyEntry& dependency : own.Value()->dependencies) {
                if ((DependencyKindBit(dependency.kind) & SoftKind) == 0 ||
                    HasId(skeletons_.View(), dependency.asset) ||
                    !IsOfType(dependency.asset, ObjectTypeIdOf<Skeleton>())) {
                    continue;
                }

                if (auto added = skeletons_.TryPushBack(dependency.asset); !added) {
                    return added;
                }
            }
        }

        Entries all(allocator_);
        if (auto listed = index_.ListByType(ObjectTypeIdOf<Skeleton>(), nullptr, all); !listed) {
            return listed;
        }

        const AssetId base[] = {subject_.skeleton};
        for (const AssetIndexEntry* const entry : all) {
            if (!RefersToAny(*entry, SoftKind, base) || HasId(skeletons_.View(), entry->id)) {
                continue;
            }

            if (auto added = skeletons_.TryPushBack(entry->id); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    bool IsOfType(AssetId id, TypeId type) const noexcept {
        const auto entry = index_.FindById(id);
        return entry && entry.Value()->type == type;
    }

    // 창의 에셋이 type인지다. derived가 있으면 파생도 맞다. 모르는 형식은 아니다.
    Result<bool> IsOwnType(TypeId type, TypeRegistry* derived) const noexcept {
        if (derived == nullptr || subject_.type == type || subject_.type == TypeId{}) {
            return Result<bool>::Success(subject_.type == type);
        }

        auto is = derived->IsA(subject_.type, type);
        const bool isUnknown =
            !is && (is.Error() == ErrorCode::NotFound || is.Error() == ErrorCode::TypeMismatch);
        if (isUnknown) {
            return Result<bool>::Success(false);
        }

        return is;
    }

    // 스켈레톤 칸은 후보 스켈레톤이고 나머지는 그것을 쓰는 에셋이다.
    Result<void> AddKind(RelatedAssetKind kind, TypeId type, TypeRegistry* derived,
                         AssetId preferred) noexcept {
        Entries found(allocator_);
        if (!skeletons_.IsEmpty()) {
            if (auto listed = index_.ListByType(type, derived, found); !listed) {
                return listed;
            }
        }

        usize count = 0;
        for (const AssetIndexEntry* const entry : found) {
            const bool matches = kind == RelatedAssetKind::Skeleton
                                     ? HasId(skeletons_.View(), entry->id)
                                     : RefersToAny(*entry, HardKind, skeletons_.View());
            if (matches) {
                found[count++] = entry;
            }
        }

        const auto own = IsOwnType(type, derived);
        if (!own) {
            return Result<void>::Failure(own.Error());
        }

        return AddSlot(kind, Span<const AssetIndexEntry* const>(found.Data(), count), preferred,
                       own.Value());
    }

    Result<void> AddPhysicsAssets(AssetId mesh) noexcept {
        const TypeId type = ObjectTypeIdOf<PhysicsAsset>();
        Entries found(allocator_);
        Result<void> collected = Result<void>::Success();
        if (subject_.type == ObjectTypeIdOf<SkeletalMesh>()) {
            // 창의 메시는 저장하지 않은 값을 안다.
            collected = AddPhysicsAsset(subject_.physicsAsset, found);
        } else if (const auto entry = index_.FindById(mesh); entry) {
            // 메시 몸의 것과 천의 충돌에 쓰는 것이 모두 Hard라 나눌 수 없다.
            for (const PackageDependencyEntry& dependency : entry.Value()->dependencies) {
                if (collected && dependency.kind == PackageDependencyKind::Hard) {
                    collected = AddPhysicsAsset(dependency.asset, found);
                }
            }
        } else if (mesh.IsNull() && !skeletons_.IsEmpty()) {
            collected = index_.ListByType(type, nullptr, found);
        }

        if (!collected) {
            return collected;
        }

        return AddSlot(RelatedAssetKind::PhysicsAsset, found.View(), AssetId{},
                       subject_.type == type);
    }

    Result<void> AddPhysicsAsset(AssetId id, Entries& out) const noexcept {
        const auto entry = index_.FindById(id);
        if (!entry || entry.Value()->type != ObjectTypeIdOf<PhysicsAsset>()) {
            return Result<void>::Success();
        }

        for (const AssetIndexEntry* const added : out) {
            if (added == entry.Value()) {
                return Result<void>::Success();
            }
        }

        return out.TryPushBack(entry.Value());
    }

    // 후보가 있으면 칸을 더한다. isOwn이면 창의 에셋도 후보이고 칸은 그것을 보인다.
    Result<void> AddSlot(RelatedAssetKind kind, Span<const AssetIndexEntry* const> entries,
                         AssetId preferred, bool isOwn) noexcept {
        const usize begin = related_.Size();
        const AssetIndexEntry* first = nullptr;
        bool hasOwn = false;
        for (const AssetIndexEntry* const entry : entries) {
            // 미리보기 사본과 같은 id의 파일이 여럿인 항목은 열 수 없다.
            if (!entry->copyOf.IsNull() || entry->duplicateId) {
                continue;
            }

            if (auto added = related_.TryPushBack(entry->id); !added) {
                return added;
            }

            hasOwn = hasOwn || entry->id == subject_.asset;
            if (first == nullptr ||
                StringView::CompareBytes(entry->key.View(), first->key.View()) < 0) {
                first = entry;
            }
        }

        if (isOwn && !hasOwn) {
            if (auto added = related_.TryPushBack(subject_.asset); !added) {
                return added;
            }
        }

        const usize count = related_.Size() - begin;
        if (count == 0) {
            return Result<void>::Success();
        }

        const Span<AssetId> ids(related_.Data() + begin, count);
        algo::Sort(ids, IsEarlierId);
        const AssetId shown = isOwn ? subject_.asset : Pick(ids, preferred, first->id);
        return slots_.TryPushBack({.kind = kind, .shown = shown, .count = count});
    }

    AssetId Pick(Span<const AssetId> sorted, AssetId preferred, AssetId first) const noexcept {
        if (HasSortedId(sorted, preferred)) {
            return preferred;
        }

        for (const AssetId opened : history_.Assets()) {
            if (HasSortedId(sorted, opened)) {
                return opened;
            }
        }

        return first;
    }

    Allocator& allocator_;
    const AssetIndex& index_;
    TypeRegistry& types_;
    const RelatedAssetSubject& subject_;
    const RelatedAssetHistory& history_;
    // 기준이 맨 앞이다. 기준이 없으면 비어 있다.
    Array<AssetId> skeletons_;
    Array<RelatedAssetSlot> slots_;
    Array<AssetId> related_;
};

} // namespace

} // namespace related_asset_finder_file

using namespace related_asset_finder_file;

Result<bool> RelatedAssetFinder::Refresh(const AssetIndex& index, TypeRegistry& types,
                                         const RelatedAssetSubject& subject) noexcept {
    if (hasSearched_ && indexRevision_ == index.Revision() && historyNumber_ == history_.Number() &&
        subject_ == subject) {
        return Result<bool>::Success(false);
    }

    hasSearched_ = true;
    indexRevision_ = index.Revision();
    historyNumber_ = history_.Number();
    subject_ = subject;
    RelatedAssetSearch search(allocator_, index, types, subject_, history_);
    if (auto done = search.Run(); !done) {
        return Result<bool>::Failure(done.Error());
    }

    const bool isSame = SameItems<RelatedAssetSlot>(slots_.View(), search.Slots().View()) &&
                        SameItems<AssetId>(related_.View(), search.Related().View());
    if (!isSame) {
        slots_ = Move(search.Slots());
        related_ = Move(search.Related());
    }

    return Result<bool>::Success(!isSame);
}

bool RelatedAssetFinder::IsRelated(RelatedAssetKind kind, AssetId asset) const noexcept {
    usize begin = 0;
    for (const RelatedAssetSlot& slot : slots_) {
        if (slot.kind == kind) {
            return HasSortedId(Span<const AssetId>(related_.Data() + begin, slot.count), asset);
        }

        begin += slot.count;
    }

    return false;
}

} // namespace rocks::editor

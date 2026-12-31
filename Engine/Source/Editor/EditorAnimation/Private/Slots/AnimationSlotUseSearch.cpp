#include "AnimationSlotUseSearch.h"

#include "../AssetObject.h"
#include "../EditorAnimationLog.h"

#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraphTools/AnimationGraphSlots.h>
#include <AnimationTools/AnimationSlotGroupDraft.h>
#include <AnimationTools/AnimationSlotTag.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageFormat.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabAsset.h>
#include <PrefabEditor/PrefabAssetHooks.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

namespace rocks::editor {

namespace animation_slot_use_search {

using AssetIdSet = HashSet<AssetId, SeededHash<AssetId>>;

// 에셋 하나의 지금 내용이나 저장된 파일에서 읽은 슬롯이다.
struct AssetSlots {
    explicit AssetSlots(Allocator& allocator) noexcept : slots(allocator) {
    }

    Array<Name> slots;
    // 찾는 스켈레톤을 쓰는 에셋이다. 거짓이면 slots는 비어 있다.
    bool isRelated = false;
    // slots에 없는 슬롯을 더 쓸 수 있다.
    bool isIncomplete = false;
};

class Search final {
public:
    Search(EditorPackageSet& packages, const AssetIndex& index, NamePool& names,
           ObjectHandle skeleton, AssetId skeletonId, const AnimationSlotGroupDraft& before,
           const AnimationSlotGroupDraft& after, AnimationSlotUses& out) noexcept
        : packages_(packages), index_(index), names_(names), skeleton_(skeleton),
          skeletonId_(skeletonId), before_(before), after_(after), out_(out),
          allocator_(out.users.GetAllocator()), untagged_(allocator_), repeated_(allocator_) {
        for (const AnimationSlotChange& change : out.changes) {
            hasLost_ = hasLost_ || change.isLost;
        }
    }

    Result<void> Run() noexcept {
        auto found = FindUnreadable();
        found = found ? FindClosed() : Move(found);
        found = found ? FindOpen() : Move(found);
        return found && hasLost_ ? FindWorlds() : Move(found);
    }

private:
    static bool HoldsSlots(TypeId type) noexcept {
        return type == ObjectTypeIdOf<AnimationComposition>() ||
               type == ObjectTypeIdOf<AnimationGraph>();
    }

    // ---- 읽기 ----

    // 글의 이름을 더한다. pool에 없는 이름은 스켈레톤에도 없으므로 뺀다.
    Result<void> AddSlot(StringView text, Array<Name>& slots) noexcept {
        const auto name = names_.TryFind(text);
        if (!name) {
            return name.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                       : Result<void>::Failure(name.Error());
        }

        return name.Value().IsNone() ? Result<void>::Success() : slots.TryPushBack(name.Value());
    }

    // key인 태그의 슬롯을 더한다. 그런 태그가 있으면 hasTag가 참이 된다.
    Result<void> ReadTags(const AssetIndexEntry& entry, StringView key, Array<Name>& slots,
                          bool& hasTag) noexcept {
        for (const PackageTag& tag : entry.tags) {
            if (tag.key.View() != key) {
                continue;
            }

            hasTag = true;
            if (auto added = AddSlot(tag.value.View(), slots); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 저장된 파일의 슬롯을 읽는다.
    Result<void> ReadSaved(const AssetIndexEntry& entry, AssetSlots& read) noexcept {
        for (const PackageDependencyEntry& dependency : entry.dependencies) {
            read.isRelated = read.isRelated || (dependency.asset == skeletonId_ &&
                                                dependency.kind == PackageDependencyKind::Hard);
        }

        if (!read.isRelated) {
            return Result<void>::Success();
        }

        read.isIncomplete = HasUnreadableTag(entry);
        bool hasTag = false;
        auto done = ReadTags(entry, AnimationSlotTagKey, read.slots, hasTag);
        // 태그가 없으면 태그를 쓰기 전에 저장한 것이다.
        read.isIncomplete = read.isIncomplete || !hasTag;
        return done;
    }

    Result<void> ReadGraph(const AnimationGraph& graph, AssetSlots& read) noexcept {
        read.isRelated = graph.skeleton.Handle() == skeleton_;
        if (!read.isRelated) {
            return Result<void>::Success();
        }

        AnimationGraphSlots found(allocator_);
        auto done = ReadAnimationGraphSlots(graph.document, names_, found);
        read.isIncomplete = found.hasUnreadable;
        for (usize at = 0; done && at < found.names.Size(); ++at) {
            done = AddSlot(found.names[at].View(), read.slots);
        }

        return done;
    }

    Result<void> ReadComposition(const AnimationComposition& composition,
                                 AssetSlots& read) noexcept {
        read.isRelated = composition.skeleton.Handle() == skeleton_;
        for (const AnimationCompositionSlotTrack& track : composition.slotTracks) {
            if (!read.isRelated || track.slot.IsNone()) {
                continue;
            }

            if (auto added = read.slots.TryPushBack(track.slot); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 열린 에셋의 지금 내용을 읽는다.
    Result<void> ReadContent(ObjectHandle object, TypeId type, AssetSlots& read) noexcept {
        ObjectRegistry& registry = packages_.Registry();
        const ObjectAccessContext access = packages_.Access();
        if (type == ObjectTypeIdOf<AnimationComposition>()) {
            return ReadObject<AnimationComposition>(
                registry, access, object, [&](const AnimationComposition& value) noexcept {
                    return ReadComposition(value, read);
                });
        }

        return ReadObject<AnimationGraph>(
            registry, access, object,
            [&](const AnimationGraph& value) noexcept { return ReadGraph(value, read); });
    }

    // ---- 판정 ----

    bool HasLostSlot(Span<const Name> slots) const noexcept {
        for (const AnimationSlotChange& change : out_.changes) {
            for (const Name slot : slots) {
                if (change.isLost && change.slot == slot) {
                    return true;
                }
            }
        }

        return false;
    }

    // 그대로 남는 슬롯이 앞에는 모두 한 그룹에 있고 뒤에는 갈리는지다.
    bool IsSplit(Span<const Name> slots) const noexcept {
        Optional<Name> was;
        Optional<Name> is;
        bool isApart = false;
        for (const Name slot : slots) {
            const auto from = before_.FindSlot(slot);
            const auto to = after_.FindSlot(slot);
            if (!from || !to) {
                continue;
            }

            const Name fromGroup = before_.Groups()[from->group].name;
            const Name toGroup = after_.Groups()[to->group].name;
            if (was && !(*was == fromGroup)) {
                return false;
            }

            isApart = isApart || (is && !(*is == toGroup));
            was = was ? was : Optional<Name>(fromGroup);
            is = is ? is : Optional<Name>(toGroup);
        }

        return isApart;
    }

    // content는 지금 내용이고 saved는 저장된 파일이다. 닫힌 에셋은 저장된 것이 지금 내용이다.
    Result<void> Judge(AssetId asset, TypeId type, const AssetSlots& content,
                       const AssetSlots* saved) noexcept {
        const bool usesNow = HasLostSlot(content.slots.View());
        const bool isIncomplete = content.isIncomplete || (saved != nullptr && saved->isIncomplete);
        const bool isComposition = type == ObjectTypeIdOf<AnimationComposition>();
        if (usesNow || (saved != nullptr && HasLostSlot(saved->slots.View()))) {
            const AnimationSlotUse use{asset, type,
                                       usesNow ? AnimationSlotUseReason::Content
                                               : AnimationSlotUseReason::SavedFile};
            if (auto added = out_.users.TryPushBack(use); !added) {
                return added;
            }
        } else if (isIncomplete && (hasLost_ || isComposition)) {
            if (auto added = out_.uncheckedAssets.TryPushBack(asset); !added) {
                return added;
            }
        }

        const bool isSplit = isComposition && (IsSplit(content.slots.View()) ||
                                               (saved != nullptr && IsSplit(saved->slots.View())));
        return isSplit ? out_.splitCompositions.TryPushBack(asset) : Result<void>::Success();
    }

    // ---- 읽을 수 없는 파일 ----

    // 색인하지 못한 까닭이 있는 진단인지다. 겹침은 두 파일 모두 색인에 있다. 이름이 틀린 파일은 쓸
    // 수 없고, 사라진 파일은 볼 것이 없다.
    static bool IsReadFailure(AssetDiagnosticCode code) noexcept {
        switch (code) {
        case AssetDiagnosticCode::DuplicateAssetId:
        case AssetDiagnosticCode::DuplicatePath:
        case AssetDiagnosticCode::InvalidPath:
        case AssetDiagnosticCode::MissingFile:
            return false;
        default:
            return true;
        }
    }

    // 색인하지 못한 파일은 세고, 태그만 읽지 못한 에셋은 모은다.
    Result<void> FindUnreadable() noexcept {
        for (const AssetIndexDiagnostic& diagnostic : index_.Diagnostics()) {
            if (!IsReadFailure(diagnostic.code)) {
                continue;
            }

            // id를 아는 파일이 열려 있으면 연 내용을 읽는다.
            const auto entry = index_.FindById(diagnostic.asset);
            const bool isIndexed = entry || entry.Error() != ErrorCode::NotFound;
            if (!isIndexed) {
                out_.uncheckedFiles += packages_.Find(diagnostic.asset) == nullptr ? 1 : 0;
                continue;
            }

            if (diagnostic.section != static_cast<uint32>(PackageSectionKind::Tags)) {
                continue;
            }

            if (const auto added = untagged_.Add(diagnostic.asset); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        return Result<void>::Success();
    }

    // ---- 컴포지션과 그래프 ----

    Result<void> FindClosed() noexcept {
        for (usize at = 0; at < index_.Count(); ++at) {
            const AssetIndexEntry& entry = index_.At(at);
            if (!HoldsSlots(entry.type) || packages_.Find(entry.id) != nullptr) {
                continue;
            }

            if (auto done = CheckClosed(entry); !done) {
                return done;
            }
        }

        return Result<void>::Success();
    }

    Result<void> CheckClosed(const AssetIndexEntry& entry) noexcept {
        AssetSlots content(allocator_);
        if (!entry.duplicateId) {
            auto done = ReadSaved(entry, content);
            return done ? Judge(entry.id, entry.type, content, nullptr) : Move(done);
        }

        // 같은 id의 파일이 여럿이면 어느 것이 쓰일지 모른다. 모두 읽어 한 번만 판정한다.
        const auto added = repeated_.Add(entry.id);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (added.Value() != InsertOutcome::Inserted) {
            return Result<void>::Success();
        }

        content.isIncomplete = true;
        for (usize at = 0; at < index_.Count(); ++at) {
            const AssetIndexEntry& same = index_.At(at);
            AssetSlots read(allocator_);
            auto done = same.id == entry.id ? ReadSaved(same, read) : Result<void>::Success();
            done = done ? content.slots.TryAppend(read.slots.View()) : Move(done);
            if (!done) {
                return done;
            }
        }

        return Judge(entry.id, entry.type, content, nullptr);
    }

    Result<void> FindOpen() noexcept {
        for (usize at = 0; at < packages_.Count(); ++at) {
            if (auto done = CheckOpen(packages_.At(at)); !done) {
                return done;
            }
        }

        return Result<void>::Success();
    }

    Result<void> CheckOpen(const EditorPackageInfo& info) noexcept {
        ObjectRegistry& registry = packages_.Registry();
        const ObjectAccessContext access = packages_.Access();
        const auto object = registry.FindChild(access, info.package, StringView());
        if (!object) {
            return object.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                         : Result<void>::Failure(object.Error());
        }

        const auto lease = registry.AcquireType(access, object.Value());
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        const TypeId type = lease.Value().Schema().id;
        if (!HoldsSlots(type)) {
            return Result<void>::Success();
        }

        AssetSlots saved(allocator_);
        if (!info.unsaved) {
            const auto entry = index_.FindById(info.id);
            if (entry && info.dirty) {
                if (auto done = ReadSaved(*entry.Value(), saved); !done) {
                    return done;
                }
            }

            // 저장된 파일이 색인에 없으면 읽을 수 없는 것이고, 같은 id의 파일이 둘이면 어느 쪽인지
            // 모른다. 고치지 않은 에셋이면 연 내용이 저장된 것이다.
            const bool isRepeated = !entry && entry.Error() != ErrorCode::NotFound;
            saved.isIncomplete = saved.isIncomplete || isRepeated || (info.dirty && !entry);
        }

        AssetSlots content(allocator_);
        const auto read = ReadContent(object.Value(), type, content);
        if (!read && read.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(read.Error());
        }

        if (!read) {
            // 스켈레톤이 다른 에셋일 수도 있지만 알 수 없다.
            Log::Warning(LogEditorAnimation,
                         "The slots of asset {Asset} could not be read: {Error}", info.id,
                         ErrorCodeName(read.Error()));
            content.isIncomplete = true;
        }

        return Judge(info.id, type, content, &saved);
    }

    // ---- 레벨과 prefab ----

    Result<void> FindWorlds() noexcept {
        AssetIdSet prefabs(allocator_);
        if (auto found = FindSkeletalPrefabs(prefabs); !found) {
            return found;
        }

        for (usize at = 0; at < index_.Count(); ++at) {
            const AssetIndexEntry& entry = index_.At(at);
            const bool isPrefab = entry.type == ObjectTypeIdOf<PrefabAsset>();
            if (!isPrefab && entry.type != ObjectTypeIdOf<LevelAsset>() && !HasLevelTags(entry)) {
                continue;
            }

            auto done = isPrefab ? CheckLayers(entry, prefabs, out_.prefabs, out_.uncheckedPrefabs)
                                 : CheckLayers(entry, prefabs, out_.levels, out_.uncheckedLevels);
            if (!done) {
                return done;
            }
        }

        return Result<void>::Success();
    }

    // 모든 레벨은 저장할 때 LevelObjectsTagKey를 남긴다.
    static bool HasLevelTags(const AssetIndexEntry& entry) noexcept {
        for (const PackageTag& tag : entry.tags) {
            if (tag.key.View() == LevelObjectsTagKey) {
                return true;
            }
        }

        return false;
    }

    static bool DependsOnAny(const AssetIndexEntry& entry, const AssetIdSet& assets) noexcept {
        for (const PackageDependencyEntry& dependency : entry.dependencies) {
            if (assets.Contains(dependency.asset)) {
                return true;
            }
        }

        return false;
    }

    // key인 태그의 타입에 SkeletalMeshComponent나 그 하위 타입이 있을 수 있는지다.
    Result<bool> MayHaveSkeletalMesh(const AssetIndexEntry& entry, StringView key) noexcept {
        for (const PackageTag& tag : entry.tags) {
            const auto type = tag.key.View() == key ? TryParseGuid(tag.value.View())
                                                    : Result<Guid>::Failure(ErrorCode::NotFound);
            if (!type) {
                continue;
            }

            const auto lease = packages_.Registry().Types().AcquireDerivedClass(
                type.Value(), ObjectTypeIdOf<SkeletalMeshComponent>());
            // 등록돼 있지 않은 타입(불러오지 않은 플러그인의 것)은 무엇의 하위 타입인지 모른다.
            if (lease || lease.Error() == ErrorCode::NotFound) {
                return Result<bool>::Success(true);
            }

            if (lease.Error() != ErrorCode::InvalidArgument) {
                return Result<bool>::Failure(lease.Error());
            }
        }

        return Result<bool>::Success(false);
    }

    // SkeletalMeshComponent가 있을 수 있는 prefab과 그것을 담은 prefab을 모은다.
    Result<void> FindSkeletalPrefabs(AssetIdSet& prefabs) noexcept {
        bool hasMore = true;
        for (bool isFirst = true; hasMore; isFirst = false) {
            hasMore = false;
            for (usize at = 0; at < index_.Count(); ++at) {
                const AssetIndexEntry& entry = index_.At(at);
                if (entry.type != ObjectTypeIdOf<PrefabAsset>() || prefabs.Contains(entry.id)) {
                    continue;
                }

                bool isSkeletal = DependsOnAny(entry, prefabs) || untagged_.Contains(entry.id);
                if (isFirst && !isSkeletal) {
                    const auto found = MayHaveSkeletalMesh(entry, PrefabBodyTypeTagKey);
                    if (!found) {
                        return Result<void>::Failure(found.Error());
                    }

                    isSkeletal = found.Value();
                }

                if (!isSkeletal) {
                    continue;
                }

                const auto added = prefabs.Add(entry.id);
                if (!added) {
                    return Result<void>::Failure(added.Error());
                }

                hasMore = true;
            }
        }

        return Result<void>::Success();
    }

    // 레벨이나 prefab이 저장한 슬롯 레이어를 본다. 없어지는 슬롯을 쓰면 users에 더하고, 알 수
    // 없으면 unchecked를 센다. prefabs는 SkeletalMeshComponent가 있을 수 있는 prefab이다.
    Result<void> CheckLayers(const AssetIndexEntry& entry, const AssetIdSet& prefabs,
                             Array<AssetId>& users, usize& unchecked) noexcept {
        Array<Name> slots(allocator_);
        bool hasTag = false;
        if (auto read = ReadTags(entry, AnimationSlotLayerTagKey, slots, hasTag); !read) {
            return read;
        }

        if (HasLostSlot(slots.View())) {
            // 같은 id의 파일이 여럿일 수 있다.
            return users.Contains(entry.id) ? Result<void>::Success() : users.TryPushBack(entry.id);
        }

        const auto isUnknown =
            hasTag ? Result<bool>::Success(HasUnreadableTag(entry)) : MayHoldLayers(entry, prefabs);
        if (!isUnknown) {
            return Result<void>::Failure(isUnknown.Error());
        }

        unchecked += isUnknown.Value() ? 1 : 0;
        return Result<void>::Success();
    }

    static bool HasUnreadableTag(const AssetIndexEntry& entry) noexcept {
        for (const PackageTag& tag : entry.tags) {
            if (tag.key.View() == AnimationSlotUnreadableTagKey) {
                return true;
            }
        }

        return false;
    }

    // 슬롯 레이어의 태그가 없는 레벨이나 prefab에 슬롯 레이어가 있을 수 있는지다.
    Result<bool> MayHoldLayers(const AssetIndexEntry& entry, const AssetIdSet& prefabs) noexcept {
        if (entry.type == ObjectTypeIdOf<PrefabAsset>()) {
            return Result<bool>::Success(prefabs.Contains(entry.id));
        }

        // 태그를 읽지 못한 레벨은 무엇이 있는지 모른다.
        return DependsOnAny(entry, prefabs) || !HasLevelTags(entry)
                   ? Result<bool>::Success(true)
                   : MayHaveSkeletalMesh(entry, LevelBodyTypeTagKey);
    }

    EditorPackageSet& packages_;
    const AssetIndex& index_;
    NamePool& names_;
    ObjectHandle skeleton_;
    AssetId skeletonId_;
    const AnimationSlotGroupDraft& before_;
    const AnimationSlotGroupDraft& after_;
    AnimationSlotUses& out_;
    Allocator& allocator_;
    // 색인에 있지만 태그를 읽지 못한 에셋이다.
    AssetIdSet untagged_;
    // 이미 판정한, 파일이 여럿인 에셋이다.
    AssetIdSet repeated_;
    bool hasLost_ = false;
};

} // namespace animation_slot_use_search

Result<void> FindAnimationSlotUses(EditorPackageSet& packages, ObjectHandle skeleton,
                                   const AnimationSlotGroupDraft& before,
                                   const AnimationSlotGroupDraft& after,
                                   AnimationSlotUses& out) noexcept {
    out.users.Clear();
    out.splitCompositions.Clear();
    out.uncheckedAssets.Clear();
    out.levels.Clear();
    out.prefabs.Clear();
    out.uncheckedLevels = 0;
    out.uncheckedPrefabs = 0;
    out.uncheckedFiles = 0;
    const AssetIndex* const index = packages.Index();
    NamePool* const names = index != nullptr ? packages.Registry().Names() : nullptr;
    if (names == nullptr) {
        out.changes.Clear();
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto compared = before.Compare(after, out.changes); !compared) {
        return compared;
    }

    if (out.changes.IsEmpty()) {
        return Result<void>::Success();
    }

    const auto id = AssetOfObject(packages, skeleton);
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    return animation_slot_use_search::Search(packages, *index, *names, skeleton, id.Value(), before,
                                             after, out)
        .Run();
}

} // namespace rocks::editor

#include "AnimationNameSearch.h"

#include "AssetObject.h"
#include "EditorAnimationLog.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace animation_name_search {

bool HoldsNames(TypeId type, AnimationNameKind kind) noexcept {
    // 컴포지션에는 동기 마커가 없다.
    return type == ObjectTypeIdOf<AnimationClip>() ||
           (type == ObjectTypeIdOf<AnimationComposition>() &&
            kind != AnimationNameKind::SyncMarker);
}

Result<void> AddText(StringView text, Array<String>& out) noexcept {
    if (text.IsEmpty()) {
        return Result<void>::Success();
    }

    String copy(out.GetAllocator());
    auto copied = copy.TryAssign(text);
    return copied ? out.TryPushBack(Move(copy)) : Move(copied);
}

Result<void> ReadIndexed(const AssetIndexEntry& entry, AssetId skeleton, AnimationNameKind kind,
                         Array<String>& out) noexcept {
    bool hasSkeleton = false;
    for (const PackageDependencyEntry& dependency : entry.dependencies) {
        hasSkeleton = hasSkeleton || (dependency.asset == skeleton &&
                                      dependency.kind == PackageDependencyKind::Hard);
    }

    if (!hasSkeleton) {
        return Result<void>::Success();
    }

    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() != AnimationNameTagKey(kind)) {
            continue;
        }

        if (auto added = AddText(tag.value.View(), out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 열린 패키지의 이름을 names에 읽는다. 클립도 컴포지션도 아니거나 스켈레톤이 다르면 비어 있다.
Result<void> ReadOpen(EditorPackageSet& packages, const EditorPackageInfo& info,
                      ObjectHandle skeleton, AnimationNameKind kind, Array<Name>& names) noexcept {
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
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
    if (!HoldsNames(type, kind)) {
        return Result<void>::Success();
    }

    if (type == ObjectTypeIdOf<AnimationComposition>()) {
        return ReadObject<AnimationComposition>(
            registry, access, object.Value(), [&](const AnimationComposition& value) noexcept {
                return value.skeleton.Handle() == skeleton
                           ? CollectCompositionNames(value, kind, names)
                           : Result<void>::Success();
            });
    }

    return ReadObject<AnimationClip>(
        registry, access, object.Value(), [&](const AnimationClip& value) noexcept {
            return value.skeleton.Handle() == skeleton ? CollectClipNames(value, kind, names)
                                                       : Result<void>::Success();
        });
}

Result<void> CollectClosed(const EditorPackageSet& packages, AssetId skeleton,
                           AnimationNameKind kind, Array<String>& out) noexcept {
    const AssetIndex* const index = packages.Index();
    for (usize at = 0; index != nullptr && at < index->Count(); ++at) {
        const AssetIndexEntry& entry = index->At(at);
        if (!HoldsNames(entry.type, kind) || packages.Find(entry.id) != nullptr) {
            continue;
        }

        if (auto read = ReadIndexed(entry, skeleton, kind, out); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> CollectOpen(EditorPackageSet& packages, ObjectHandle skeleton, AnimationNameKind kind,
                         Array<String>& out) noexcept {
    for (usize at = 0; at < packages.Count(); ++at) {
        const EditorPackageInfo& info = packages.At(at);
        Array<Name> names(out.GetAllocator());
        auto read = ReadOpen(packages, info, skeleton, kind, names);
        read =
            read ? AddAnimationNames(*packages.Registry().Names(), names.View(), out) : Move(read);
        if (!read && read.Error() == ErrorCode::OutOfMemory) {
            return read;
        }

        if (!read) {
            Log::Warning(LogEditorAnimation,
                         "The names of asset {Asset} could not be read: {Error}", info.id,
                         ErrorCodeName(read.Error()));
        }
    }

    return Result<void>::Success();
}

Result<void> SortAndMerge(Array<String>& names) noexcept {
    names.Sort([](const String& left, const String& right) noexcept {
        const int order = CompareIgnoringAsciiCase(left.View(), right.View());
        return order != 0 ? order < 0 : StringView::CompareBytes(left.View(), right.View()) < 0;
    });
    usize kept = 0;
    for (usize index = 0; index < names.Size(); ++index) {
        if (kept > 0 && EqualsIgnoringAsciiCase(names[kept - 1].View(), names[index].View())) {
            continue;
        }

        if (kept != index) {
            names[kept] = Move(names[index]);
        }

        ++kept;
    }

    return kept < names.Size() ? names.TryRemoveAt(kept, names.Size() - kept)
                               : Result<void>::Success();
}

} // namespace animation_name_search

Result<void> AddAnimationNames(NamePool& pool, Span<const Name> names,
                               Array<String>& out) noexcept {
    for (const Name name : names) {
        if (name.IsNone()) {
            continue;
        }

        const auto lease = pool.Acquire(name);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        if (auto added = animation_name_search::AddText(lease.Value().View(), out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> CollectAnimationNames(EditorPackageSet& packages, ObjectHandle skeleton,
                                   AnimationNameKind kind, Array<String>& out) noexcept {
    using namespace animation_name_search;
    const auto id = AssetOfObject(packages, skeleton);
    if (id) {
        auto read = CollectClosed(packages, id.Value(), kind, out);
        read = read ? CollectOpen(packages, skeleton, kind, out) : Move(read);
        if (!read) {
            return read;
        }
    }

    return SortAndMerge(out);
}

} // namespace rocks::editor

#include <AnimationTools/AnimationNameEditing.h>

#include <AnimationTools/NameReplacePlan.h>
#include <AnimationTools/NameText.h>
#include <Core/Containers/HashSet.h>
#include <Core/Move.h>

namespace rocks {

namespace animation_name_editing_file {

namespace {

// 이름이 있는 원소들에서 처음 나온 글을 모은다.
template <class Item, class KeyHash, class KeyEqual>
Result<void> CollectFirst(Span<const Item> items, Array<Name>& out) noexcept {
    HashSet<Name, KeyHash, KeyEqual> known(out.GetAllocator());
    for (const Item& item : items) {
        if (item.name.IsNone() || known.Contains(item.name)) {
            continue;
        }

        if (auto marked = known.Add(item.name); !marked) {
            return Result<void>::Failure(marked.Error());
        }

        if (auto added = out.TryPushBack(item.name); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// match(원소)인 것을 지우고 남은 것을 앞으로 당긴다.
template <class Item, class Match>
void RemoveItems(Array<Item>& items, const Match& match) noexcept {
    usize kept = 0;
    for (usize index = 0; index < items.Size(); ++index) {
        if (match(items[index])) {
            continue;
        }

        if (kept != index) {
            items[kept] = Move(items[index]);
        }

        ++kept;
    }

    while (items.Size() > kept) {
        (void)items.TryPopBack();
    }
}

#if ROCKS_WITH_EDITOR_DATA
// clip에서 kind의 이름을 가진 배열에 fn을 부른다.
template <class Clip, class Fn>
auto WithItems(Clip& clip, AnimationNameKind kind, Fn&& fn) noexcept {
    switch (kind) {
    case AnimationNameKind::Notify:
        return fn(clip.events);
    case AnimationNameKind::SyncMarker:
        return fn(clip.syncMarkers);
    case AnimationNameKind::Curve:
        break;
    }

    return fn(clip.source.curves);
}
#endif

SkeletonCurveInfo* FindInfo(Array<SkeletonCurveInfo>& curves, usize count, Name name) noexcept {
    for (usize index = 0; index < count; ++index) {
        if (curves[index].name == name) {
            return &curves[index];
        }
    }

    return nullptr;
}

// 이름이 바뀌는 index번이 합쳐질 것이다: 새 이름을 그대로 쓰고 있는 것, 없으면 같은 이름이 되는
// 앞의 것이다. 합쳐질 것이 없으면 null이다.
SkeletonCurveInfo* FindMergeTarget(Array<SkeletonCurveInfo>& curves, usize index,
                                   const NameReplacePlan& plan) noexcept {
    const Name from = curves[index].name;
    const Name to = plan.Resolve(from);
    if (IsSameNameText(from, to)) {
        return nullptr;
    }

    SkeletonCurveInfo* earlier = nullptr;
    for (usize other = 0; other < curves.Size(); ++other) {
        const Name name = curves[other].name;
        if (other == index || name.IsNone() || plan.Resolve(name) != to) {
            continue;
        }

        if (IsSameNameText(name, plan.Resolve(name))) {
            return &curves[other];
        }

        if (other < index && earlier == nullptr) {
            earlier = &curves[other];
        }
    }

    return earlier;
}

} // namespace

} // namespace animation_name_editing_file

using namespace animation_name_editing_file;

#if ROCKS_WITH_EDITOR_DATA
Result<void> CollectClipNames(const AnimationClip& clip, AnimationNameKind kind,
                              Array<Name>& out) noexcept {
    return WithItems(clip, kind, [&out]<class Item>(const Array<Item>& items) noexcept {
        return CollectFirst<Item, NameTextHash, NameTextEqual>(items.View(), out);
    });
}

void ReplaceClipNames(AnimationClip& clip, AnimationNameKind kind,
                      const NameReplacePlan& plan) noexcept {
    WithItems(clip, kind, [&plan](auto& items) noexcept {
        for (auto& item : items) {
            item.name = plan.Resolve(item.name);
        }
    });
}

void RemoveClipNames(AnimationClip& clip, AnimationNameKind kind, Span<const Name> names) noexcept {
    WithItems(clip, kind, [names](auto& items) noexcept {
        RemoveItems(items, [names](const auto& item) noexcept {
            for (const Name name : names) {
                if (IsSameNameText(name, item.name)) {
                    return true;
                }
            }

            return false;
        });
    });
}
#endif

Result<void> CollectCurveInfoNames(Span<const SkeletonCurveInfo> curves,
                                   Array<Name>& out) noexcept {
    return CollectFirst<SkeletonCurveInfo, Hash<Name>, Equal<Name>>(curves, out);
}

void ReplaceCurveInfoNames(Array<SkeletonCurveInfo>& curves, const NameReplacePlan& plan) noexcept {
    // 가려져 있던 것이 드러나지 않게 먼저 버린다.
    usize shown = 0;
    while (shown < curves.Size()) {
        if (curves[shown].name.IsNone() || FindInfo(curves, shown, curves[shown].name) != nullptr) {
            (void)curves.TryRemoveAt(shown);
        } else {
            ++shown;
        }
    }

    // 합쳐져 없어질 것은 이름을 비워 둔다. 이름은 자리를 모두 정한 뒤에 바꾼다.
    for (usize index = 0; index < curves.Size(); ++index) {
        SkeletonCurveInfo& curve = curves[index];
        if (SkeletonCurveInfo* const kept = FindMergeTarget(curves, index, plan)) {
            kept->isMaterial = kept->isMaterial || curve.isMaterial;
            kept->isMorphTarget = kept->isMorphTarget || curve.isMorphTarget;
            curve.name = Name();
        }
    }

    for (SkeletonCurveInfo& curve : curves) {
        curve.name = plan.Resolve(curve.name);
    }

    RemoveItems(curves,
                [](const SkeletonCurveInfo& curve) noexcept { return curve.name.IsNone(); });
}

void RemoveCurveInfoNames(Array<SkeletonCurveInfo>& curves, Span<const Name> names) noexcept {
    RemoveItems(curves, [names](const SkeletonCurveInfo& curve) noexcept {
        for (const Name name : names) {
            if (curve.name == name) {
                return true;
            }
        }

        return false;
    });
}

} // namespace rocks

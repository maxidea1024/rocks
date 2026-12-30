#include <AnimationTools/AnimationNameEditing.h>
#include <AnimationTools/CurveInfoImport.h>

#include <AnimationTools/NameReplacePlan.h>
#include <Base/Compiler.h>
#include <Core/Containers/HashSet.h>
#include <Core/Move.h>
#include <Core/Text/NameText.h>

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

bool HasNameText(Span<const Name> names, Name name) noexcept {
    for (const Name item : names) {
        if (IsSameNameText(item, name)) {
            return true;
        }
    }

    return false;
}

template <class Item>
Result<void> CollectItemNames(const Array<Item>& items, Array<Name>& out) noexcept {
    return CollectFirst<Item, NameTextHash, NameTextEqual>(items.View(), out);
}

template <class Item>
void ReplaceItemNames(Array<Item>& items, const NameReplacePlan& plan) noexcept {
    for (Item& item : items) {
        item.name = plan.Resolve(item.name);
    }
}

template <class Item>
void RemoveItemNames(Array<Item>& items, Span<const Name> names) noexcept {
    RemoveItems(items,
                [names](const Item& item) noexcept { return HasNameText(names, item.name); });
}

// timeStretchCurve가 가리키는 커브의 이름이다(대소문자 무시). 그런 커브가 없으면
// timeStretchCurve 그대로다.
Name TimeStretchCurveText(const AnimationComposition& composition) noexcept {
    for (const ClipCurve& curve : composition.curves) {
        if (curve.name == composition.timeStretchCurve) {
            return curve.name;
        }
    }

    return composition.timeStretchCurve;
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
    return WithItems(clip, kind,
                     [&out](const auto& items) noexcept { return CollectItemNames(items, out); });
}

void ReplaceClipNames(AnimationClip& clip, AnimationNameKind kind,
                      const NameReplacePlan& plan) noexcept {
    WithItems(clip, kind, [&plan](auto& items) noexcept { ReplaceItemNames(items, plan); });
}

void RemoveClipNames(AnimationClip& clip, AnimationNameKind kind, Span<const Name> names) noexcept {
    WithItems(clip, kind, [names](auto& items) noexcept { RemoveItemNames(items, names); });
}
#endif

Result<void> CollectCompositionNames(const AnimationComposition& composition,
                                     AnimationNameKind kind, Array<Name>& out) noexcept {
    if (kind == AnimationNameKind::Notify) {
        return CollectItemNames(composition.events, out);
    }

    if (kind == AnimationNameKind::SyncMarker) {
        return Result<void>::Success();
    }

    const usize first = out.Size();
    auto done = CollectItemNames(composition.curves, out);
    if (!done || composition.timeStretchCurve.IsNone()) {
        return done;
    }

    const Name stretch = TimeStretchCurveText(composition);
    const Span<const Name> added(out.Data() + first, out.Size() - first);
    return HasNameText(added, stretch) ? Result<void>::Success() : out.TryPushBack(stretch);
}

void ReplaceCompositionNames(AnimationComposition& composition, AnimationNameKind kind,
                             const NameReplacePlan& plan) noexcept {
    if (kind == AnimationNameKind::Notify) {
        ReplaceItemNames(composition.events, plan);
    } else if (kind == AnimationNameKind::Curve) {
        composition.timeStretchCurve = plan.Resolve(TimeStretchCurveText(composition));
        ReplaceItemNames(composition.curves, plan);
    }
}

void RemoveCompositionNames(AnimationComposition& composition, AnimationNameKind kind,
                            Span<const Name> names) noexcept {
    if (kind == AnimationNameKind::Notify) {
        RemoveItemNames(composition.events, names);
    } else if (kind == AnimationNameKind::Curve) {
        if (HasNameText(names, TimeStretchCurveText(composition))) {
            composition.timeStretchCurve = Name();
        }

        RemoveItemNames(composition.curves, names);
    }
}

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
            MergeCurveInfo(*kept, curve);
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

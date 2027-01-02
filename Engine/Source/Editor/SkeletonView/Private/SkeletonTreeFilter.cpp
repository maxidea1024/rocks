#include <SkeletonView/SkeletonTreeFilter.h>

namespace rocks::editor {

namespace skeleton_tree_filter_file {

namespace {

bool PassesBoneFilter(const SkeletonItem& item, SkeletonBoneFilter filter) noexcept {
    switch (filter) {
    case SkeletonBoneFilter::All:
        return true;
    case SkeletonBoneFilter::Mesh:
        return item.inMesh;
    case SkeletonBoneFilter::Lod:
        return item.inMesh && item.required;
    case SkeletonBoneFilter::Weighted:
        return item.inMesh && item.weighted;
    case SkeletonBoneFilter::None:
        break;
    }

    return false;
}

// 자손을 뺀 item만의 상태다.
SkeletonItemMatch MatchItem(const SkeletonModel& model, uint32 item, StringView text,
                            const SkeletonTreeFilter::Options& options) noexcept {
    if (item < options.hidden.Size() && options.hidden[item]) {
        return SkeletonItemMatch::Hidden;
    }

    const SkeletonItem& entry = model.Items()[item];
    const bool wantsBones = options.bonesOnly || options.skeletonBonesOnly;
    if (wantsBones && entry.ref.kind != SkeletonItemKind::Bone) {
        return SkeletonItemMatch::Hidden;
    }

    if (options.skeletonBonesOnly && entry.number == NoSkeletonItem) {
        return SkeletonItemMatch::Hidden;
    }

    // 가상 본은 본 거르기를 따르지 않는다(UE와 같다).
    if (entry.ref.kind == SkeletonItemKind::Bone && !PassesBoneFilter(entry, options.bones)) {
        return SkeletonItemMatch::Hidden;
    }

    if (entry.ref.IsSocket() && !PassesSocketFilter(entry, options.sockets)) {
        return SkeletonItemMatch::Hidden;
    }

    if (text.IsEmpty()) {
        return SkeletonItemMatch::Shown;
    }

    const bool isFound = options.found.IsEmpty()
                             ? model.TextOf(item).Contains(text)
                             : item < options.found.Size() && options.found[item];
    return isFound ? SkeletonItemMatch::Highlighted : SkeletonItemMatch::Hidden;
}

} // namespace

} // namespace skeleton_tree_filter_file

using namespace skeleton_tree_filter_file;

bool PassesSocketFilter(const SkeletonItem& item, SkeletonSocketFilter filter) noexcept {
    const bool ofMesh = item.ref.kind == SkeletonItemKind::MeshSocket;
    switch (filter) {
    case SkeletonSocketFilter::Active:
        return ofMesh || !item.shared;
    case SkeletonSocketFilter::Mesh:
        return ofMesh;
    case SkeletonSocketFilter::Skeleton:
        return !ofMesh;
    case SkeletonSocketFilter::All:
        return true;
    case SkeletonSocketFilter::None:
        break;
    }

    return false;
}

Result<void> SkeletonTreeFilter::Apply(const SkeletonModel& model,
                                       const Options& options) noexcept {
    Clear();
    const uint32 count = static_cast<uint32>(model.Items().Size());
    Result<void> sized = matches_.TryResize(count);
    if (sized) {
        sized = parents_.TryResize(count);
    }

    if (sized) {
        sized = children_.TryReserve(count);
    }

    if (sized) {
        sized = childBegin_.TryResize(static_cast<usize>(count) + 2);
    }

    if (!sized) {
        Clear();
        return sized;
    }

    const StringView text = options.text.TrimAscii();
    const bool flat = options.flatten && !text.IsEmpty();
    for (uint32 item = 0; item < count; ++item) {
        matches_[item] = MatchItem(model, item, text, options);
    }

    // 모델은 부모가 앞이므로 뒤에서부터 훑으면 자손의 상태가 먼저 정해진다.
    for (uint32 item = count; !flat && item > 0; --item) {
        const uint32 parent = model.Items()[item - 1].parent;
        if (parent != NoSkeletonItem && matches_[parent] == SkeletonItemMatch::Hidden &&
            matches_[item - 1] != SkeletonItemMatch::Hidden) {
            matches_[parent] = SkeletonItemMatch::Descendant;
        }
    }

    // 행이 있는 가장 가까운 조상이 트리의 부모다. 행이 없는 항목의 자리에는 잠시 그 조상을 둔다.
    const auto hasRow = [&](uint32 item) noexcept {
        return matches_[item] != SkeletonItemMatch::Hidden &&
               !(options.hideParents && matches_[item] == SkeletonItemMatch::Descendant);
    };
    for (uint32 item = 0; item < count; ++item) {
        const uint32 parent = model.Items()[item].parent;
        if (flat || parent == NoSkeletonItem) {
            parents_[item] = count;
        } else {
            parents_[item] = hasRow(parent) ? parent : parents_[parent];
        }
    }

    for (uint32& begin : childBegin_) {
        begin = 0;
    }

    uint32 rows = 0;
    for (uint32 item = 0; item < count; ++item) {
        if (hasRow(item)) {
            ++childBegin_[parents_[item] + 1];
            ++rows;
        } else {
            parents_[item] = HiddenParent;
        }
    }

    // 미리 잡아 둔 자리 안이라 실패하지 않는다.
    (void)children_.TryResize(rows);
    for (uint32 group = 0; group <= count; ++group) {
        childBegin_[group + 1] += childBegin_[group];
    }

    // 깊이 우선 차례로 넣으면 끌어올린 자손도 원래의 위아래 차례를 지킨다. childBegin_을 채운
    // 자리로 쓰고, 끝나면 한 칸씩 밀려 있는 값을 되돌린다.
    for (const uint32 item : model.PreOrder()) {
        if (parents_[item] != HiddenParent) {
            children_[childBegin_[parents_[item]]++] = item;
        }
    }

    for (uint32 group = count + 1; group > 0; --group) {
        childBegin_[group] = childBegin_[group - 1];
    }

    childBegin_[0] = 0;
    return Result<void>::Success();
}

Span<const uint32> SkeletonTreeFilter::Roots() const noexcept {
    return childBegin_.IsEmpty() ? Span<const uint32>()
                                 : ChildrenOf(static_cast<uint32>(matches_.Size()));
}

Span<const uint32> SkeletonTreeFilter::ChildrenOf(uint32 item) const noexcept {
    const uint32 begin = childBegin_[item];
    return children_.View().Slice(begin, childBegin_[item + 1] - begin);
}

uint32 SkeletonTreeFilter::ParentOf(uint32 item) const noexcept {
    return IsVisible(item) && parents_[item] < matches_.Size() ? parents_[item] : NoSkeletonItem;
}

void SkeletonTreeFilter::Clear() noexcept {
    matches_.Clear();
    parents_.Clear();
    children_.Clear();
    childBegin_.Clear();
}

} // namespace rocks::editor

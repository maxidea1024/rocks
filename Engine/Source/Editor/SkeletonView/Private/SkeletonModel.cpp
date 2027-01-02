#include <SkeletonView/SkeletonModel.h>

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <SkeletonView/SkeletonBlendProfiles.h>

namespace rocks::editor {

namespace skeleton_model_file {

namespace {

// 본의 형제 차례를 정하는 이름의 조각이다.
struct SortName {
    StringView full{};
    StringView prefix{};
    // 앞의 0을 뺀 끝 숫자다. 값이 0이면 비어 있다.
    StringView digits{};
};

SortName SplitForSort(StringView text) noexcept {
    usize digitBegin = text.ByteCount();
    while (digitBegin > 0 && text.Data()[digitBegin - 1] >= '0' &&
           text.Data()[digitBegin - 1] <= '9') {
        --digitBegin;
    }

    usize valueBegin = digitBegin;
    while (valueBegin < text.ByteCount() && text.Data()[valueBegin] == '0') {
        ++valueBegin;
    }

    return {.full = text,
            .prefix = text.SliceBytes(0, digitBegin),
            .digits = text.SliceBytes(valueBegin, text.ByteCount() - valueBegin)};
}

// UE FBoneSortInfo의 차례에서 깊이를 뺀 것이다(형제끼리만 견준다). 숫자는 자릿수로 견주므로
// 아무리 길어도 넘치지 않는다.
int32 CompareForSort(const SortName& a, const SortName& b) noexcept {
    if (const int32 prefix = StringView::CompareBytes(a.prefix, b.prefix); prefix != 0) {
        return prefix;
    }

    if (a.digits.ByteCount() != b.digits.ByteCount()) {
        return a.digits.ByteCount() < b.digits.ByteCount() ? -1 : 1;
    }

    if (const int32 digits = StringView::CompareBytes(a.digits, b.digits); digits != 0) {
        return digits;
    }

    if (a.full.ByteCount() == b.full.ByteCount()) {
        return 0;
    }

    // 값이 0이면 짧은 것이, 아니면 긴 것이 먼저다(bone_, bone_0, bone_00, bone_01, bone_1).
    const bool shorterFirst = a.digits.IsEmpty();
    return (a.full.ByteCount() < b.full.ByteCount()) == shorterFirst ? -1 : 1;
}

} // namespace

} // namespace skeleton_model_file

using namespace skeleton_model_file;

SkeletonModel::SkeletonModel(Allocator& allocator) noexcept
    : items_(allocator), children_(allocator), childBegin_(allocator), preOrder_(allocator),
      text_(allocator), bones_(allocator), virtualBones_(allocator), skeletonSockets_(allocator),
      meshSockets_(allocator), extraText_(allocator), extras_(allocator),
      blendProfiles_(allocator) {
}

Result<void> SkeletonModel::Build(const Input& input) noexcept {
    Clear();
    if (input.meshBones == nullptr || input.names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> built = AddMeshBones(input);
    if (built && input.skeleton != nullptr) {
        hasSkeleton_ = true;
        built = AddSkeletonBones(input);
        if (built) {
            built = AddVirtualBones(input);
        }

        if (built) {
            built = AddSockets(input.skeleton->sockets.View(), SkeletonItemKind::SkeletonSocket,
                               *input.names);
        }

        if (built) {
            built = CopyBlendProfiles(input.skeleton->blendProfiles.View(), blendProfiles_);
        }
    }

    if (built) {
        built = AddSockets(input.meshSockets, SkeletonItemKind::MeshSocket, *input.names);
    }

    if (built) {
        built = LinkChildren();
    }

    if (built) {
        built = OrderItems();
    }

    if (!built) {
        Clear();
        return built;
    }

    assetItems_ = items_.Size();
    return built;
}

Result<void> SkeletonModel::SetExtras(Span<const SkeletonExtraRow> rows) noexcept {
    // 줄이기는 실패하지 않는다.
    (void)items_.TryResize(assetItems_);
    extraText_.Clear();
    extras_.Clear();
    Result<void> added = Result<void>::Success();
    for (const SkeletonExtraRow& row : rows) {
        added = added ? AddExtra(row) : Move(added);
    }

    added = added ? LinkChildren() : Move(added);
    added = added ? OrderItems() : Move(added);
    if (!added) {
        Clear();
    }

    return added;
}

void SkeletonModel::SetLodBones(Span<const Name> required, Span<const Name> weighted) noexcept {
    for (SkeletonItem& item : items_) {
        item.required = false;
        item.weighted = false;
    }

    for (const Name name : required) {
        if (const uint32* bone = bones_.Find(name)) {
            items_[*bone].required = items_[*bone].inMesh;
        }
    }

    for (const Name name : weighted) {
        const uint32* bone = bones_.Find(name);
        // 이미 칠한 본의 조상은 모두 칠해져 있다.
        for (uint32 item = bone != nullptr ? *bone : NoSkeletonItem;
             item != NoSkeletonItem && !items_[item].weighted; item = items_[item].parent) {
            items_[item].weighted = true;
        }
    }
}

bool SkeletonModel::IsSame(const SkeletonModel& other) const noexcept {
    return HasSameItems(other) &&
           AreSameBlendProfiles(blendProfiles_.View(), other.blendProfiles_.View());
}

bool SkeletonModel::HasSameItems(const SkeletonModel& other) const noexcept {
    if (hasSkeleton_ != other.hasSkeleton_ || items_.Size() != other.items_.Size() ||
        StringView::CompareBytes(text_.View(), other.text_.View()) != 0 ||
        StringView::CompareBytes(extraText_.View(), other.extraText_.View()) != 0) {
        return false;
    }

    // 자식과 훑는 차례는 항목에서 정해지므로 견주지 않는다.
    for (usize index = 0; index < items_.Size(); ++index) {
        if (!(items_[index] == other.items_[index])) {
            return false;
        }
    }

    return true;
}

Span<const uint32> SkeletonModel::Roots() const noexcept {
    return childBegin_.IsEmpty() ? Span<const uint32>()
                                 : ChildrenOf(static_cast<uint32>(items_.Size()));
}

Span<const uint32> SkeletonModel::ChildrenOf(uint32 item) const noexcept {
    const uint32 begin = childBegin_[item];
    return children_.View().Slice(begin, childBegin_[item + 1] - begin);
}

StringView SkeletonModel::TextOf(uint32 item) const noexcept {
    const SkeletonItem& entry = items_[item];
    const String& text = entry.ref.kind == SkeletonItemKind::Extra ? extraText_ : text_;
    return text.View().SliceBytes(entry.textBegin, entry.textBytes);
}

uint32 SkeletonModel::Find(const SkeletonItemRef& ref) const noexcept {
    if (ref.kind == SkeletonItemKind::Extra) {
        const uint32* const extra = extras_.Find(ref.number);
        return extra != nullptr ? *extra : NoSkeletonItem;
    }

    const uint32* found = IndexOf(ref.kind).Find(ref.name);
    return found != nullptr ? *found : NoSkeletonItem;
}

Result<void> SkeletonModel::AddMeshBones(const Input& input) noexcept {
    const Array<BoneInfo>& bones = input.meshBones->bones;
    if (auto reserved = items_.TryReserve(bones.Size()); !reserved) {
        return reserved;
    }

    for (uint32 bone = 0; bone < bones.Size(); ++bone) {
        const int32 parent = bones[bone].parentIndex;
        const bool known = parent >= 0 && static_cast<uint32>(parent) < bone;
        const SkeletonItem item{
            .ref = {.kind = SkeletonItemKind::Bone, .name = bones[bone].name},
            .parent = known ? static_cast<uint32>(parent) : NoSkeletonItem,
            // 스켈레톤이 있으면 AddSkeletonBones가 채운다.
            .number = input.skeleton == nullptr ? bone : NoSkeletonItem,
            .inMesh = true,
            .required = true,
            .weighted = true,
        };
        if (auto added = AddItem(item, *input.names); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> SkeletonModel::AddSkeletonBones(const Input& input) noexcept {
    const Array<BoneInfo>& bones = input.skeleton->bones.bones;
    const Array<BoneTranslationRetarget>& modes = input.skeleton->retargetModes;
    for (uint32 bone = 0; bone < bones.Size(); ++bone) {
        const auto mode = modes.Size() == bones.Size()
                              ? Optional<BoneTranslationRetarget>(modes[bone])
                              : Optional<BoneTranslationRetarget>();
        if (const uint32* known = bones_.Find(bones[bone].name)) {
            items_[*known].number = bone;
            items_[*known].retargetMode = mode;
            continue;
        }

        const int32 parent = bones[bone].parentIndex;
        const bool hasParent = parent >= 0 && static_cast<uint32>(parent) < bone;
        const SkeletonItem item{
            .ref = {.kind = SkeletonItemKind::Bone, .name = bones[bone].name},
            .parent =
                hasParent ? FindJoint(bones[static_cast<uint32>(parent)].name) : NoSkeletonItem,
            .number = bone,
            .retargetMode = mode,
        };
        if (auto added = AddItem(item, *input.names); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> SkeletonModel::AddVirtualBones(const Input& input) noexcept {
    const uint32 boneCount = static_cast<uint32>(input.skeleton->bones.bones.Size());
    uint32 number = boneCount;
    for (const VirtualBone& bone : input.skeleton->virtualBones) {
        const SkeletonItem item{
            .ref = {.kind = SkeletonItemKind::VirtualBone, .name = bone.name},
            .parent = FindJoint(bone.sourceBone),
            .number = number++,
            .target = bone.targetBone,
        };
        if (auto added = AddItem(item, *input.names); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

SkeletonSocketPlace SocketPlaceOf(const BoneSocket& socket) noexcept {
    return {.location = socket.relativeLocation,
            .rotation = socket.relativeRotation.ToQuaternion(),
            .scale = socket.relativeScale};
}

Result<void> SkeletonModel::AddSockets(Span<const BoneSocket> sockets, SkeletonItemKind kind,
                                       NamePool& names) noexcept {
    for (const BoneSocket& socket : sockets) {
        SkeletonItem item{
            .ref = {.kind = kind, .name = socket.name},
            .parent = FindJoint(socket.boneName),
            .place = SocketPlaceOf(socket),
        };
        // 스켈레톤 소켓을 먼저 더하므로 메시 소켓을 더할 때 짝을 안다.
        if (kind == SkeletonItemKind::MeshSocket) {
            if (const uint32* pair = skeletonSockets_.Find(socket.name)) {
                items_[*pair].shared = true;
                item.shared = true;
            }
        }

        if (auto added = AddItem(item, names); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> SkeletonModel::AddItem(SkeletonItem item, NamePool& names) noexcept {
    const auto lease = names.Acquire(item.ref.name);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const uint32 index = static_cast<uint32>(items_.Size());
    if (auto added = AddRow(item, lease.Value().View()); !added) {
        return added;
    }

    if (auto indexed = IndexOf(item.ref.kind).FindOrAdd(item.ref.name, index); !indexed) {
        return Result<void>::Failure(indexed.Error());
    }

    return Result<void>::Success();
}

Result<void> SkeletonModel::AddRow(SkeletonItem item, StringView text) noexcept {
    String& texts = item.ref.kind == SkeletonItemKind::Extra ? extraText_ : text_;
    item.textBegin = static_cast<uint32>(texts.ByteCount());
    item.textBytes = static_cast<uint32>(text.ByteCount());
    auto kept = texts.TryAppend(text);
    return kept ? items_.TryPushBack(item) : Move(kept);
}

Result<void> SkeletonModel::AddExtra(const SkeletonExtraRow& row) noexcept {
    if (extras_.Find(row.number) != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 index = static_cast<uint32>(items_.Size());
    const SkeletonItem item{
        .ref = {.kind = SkeletonItemKind::Extra, .number = row.number},
        .parent = Find(row.parent),
    };
    if (auto added = AddRow(item, row.text); !added) {
        return added;
    }

    auto indexed = extras_.InsertOrAssign(row.number, index);
    return indexed ? Result<void>::Success() : Result<void>::Failure(indexed.Error());
}

uint32 SkeletonModel::FindJoint(Name name) const noexcept {
    if (const uint32* bone = bones_.Find(name)) {
        return *bone;
    }

    const uint32* virtualBone = virtualBones_.Find(name);
    return virtualBone != nullptr ? *virtualBone : NoSkeletonItem;
}

Result<void> SkeletonModel::LinkChildren() noexcept {
    const uint32 count = static_cast<uint32>(items_.Size());
    if (auto sized = childBegin_.TryResize(static_cast<usize>(count) + 2); !sized) {
        return sized;
    }

    if (auto sized = children_.TryResize(count); !sized) {
        return sized;
    }

    // 부모마다 자식을 세어 시작 자리를 정한다.
    const auto groupOf = [&](uint32 item) noexcept {
        return math::Min(items_[item].parent, count);
    };
    for (uint32& begin : childBegin_) {
        begin = 0;
    }

    for (uint32 item = 0; item < count; ++item) {
        ++childBegin_[groupOf(item) + 1];
    }

    for (uint32 group = 0; group <= count; ++group) {
        childBegin_[group + 1] += childBegin_[group];
    }

    // 뒤에서부터 넣으면 나중에 더한 소켓과 가상 본이 앞에 오고, 본이 뒤에 남는다. childBegin_을
    // 채운 자리로 쓰고, 끝나면 한 칸씩 밀려 있는 값을 되돌린다.
    for (uint32 item = count; item > 0; --item) {
        children_[childBegin_[groupOf(item - 1)]++] = item - 1;
    }

    for (uint32 group = count + 1; group > 0; --group) {
        childBegin_[group] = childBegin_[group - 1];
    }

    childBegin_[0] = 0;
    for (uint32 group = 0; group <= count; ++group) {
        // 더한 행은 맨 앞에 거꾸로 들어갔다. 받은 차례로 되돌린다.
        uint32 extraEnd = childBegin_[group];
        while (extraEnd < childBegin_[group + 1] &&
               items_[children_[extraEnd]].ref.kind == SkeletonItemKind::Extra) {
            ++extraEnd;
        }

        for (uint32 front = childBegin_[group], back = extraEnd; front + 1 < back; ++front) {
            --back;
            const uint32 first = children_[front];
            children_[front] = children_[back];
            children_[back] = first;
        }

        uint32 firstBone = extraEnd;
        while (firstBone < childBegin_[group + 1] &&
               items_[children_[firstBone]].ref.kind != SkeletonItemKind::Bone) {
            ++firstBone;
        }

        const Span<uint32> bones(children_.Data() + firstBone, childBegin_[group + 1] - firstBone);
        algo::Sort(bones, [&](uint32 a, uint32 b) noexcept {
            const int32 order = CompareForSort(SplitForSort(TextOf(a)), SplitForSort(TextOf(b)));
            return order != 0 ? order < 0 : a < b;
        });
    }

    return Result<void>::Success();
}

Result<void> SkeletonModel::OrderItems() noexcept {
    preOrder_.Clear();
    if (auto reserved = preOrder_.TryReserve(items_.Size()); !reserved) {
        return reserved;
    }

    // 쌓아 둔 항목을 뒤에서 꺼내므로 형제를 거꾸로 쌓는다.
    Array<uint32> waiting(items_.GetAllocator());
    const auto push = [&](Span<const uint32> siblings) noexcept -> Result<void> {
        for (usize index = siblings.Size(); index > 0; --index) {
            if (auto pushed = waiting.TryPushBack(siblings[index - 1]); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    };
    if (auto pushed = push(Roots()); !pushed) {
        return pushed;
    }

    while (!waiting.IsEmpty()) {
        const uint32 item = waiting[waiting.Size() - 1];
        (void)waiting.TryPopBack();
        if (auto added = preOrder_.TryPushBack(item); !added) {
            return added;
        }

        if (auto pushed = push(ChildrenOf(item)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

void SkeletonModel::Clear() noexcept {
    items_.Clear();
    children_.Clear();
    childBegin_.Clear();
    preOrder_.Clear();
    text_.Clear();
    bones_.Clear();
    virtualBones_.Clear();
    skeletonSockets_.Clear();
    meshSockets_.Clear();
    extraText_.Clear();
    extras_.Clear();
    assetItems_ = 0;
    blendProfiles_.Clear();
    hasSkeleton_ = false;
}

HashMap<Name, uint32>& SkeletonModel::IndexOf(SkeletonItemKind kind) noexcept {
    switch (kind) {
    case SkeletonItemKind::Bone:
    case SkeletonItemKind::Extra:
        break;
    case SkeletonItemKind::VirtualBone:
        return virtualBones_;
    case SkeletonItemKind::SkeletonSocket:
        return skeletonSockets_;
    case SkeletonItemKind::MeshSocket:
        return meshSockets_;
    }

    return bones_;
}

const HashMap<Name, uint32>& SkeletonModel::IndexOf(SkeletonItemKind kind) const noexcept {
    switch (kind) {
    case SkeletonItemKind::Bone:
    case SkeletonItemKind::Extra:
        break;
    case SkeletonItemKind::VirtualBone:
        return virtualBones_;
    case SkeletonItemKind::SkeletonSocket:
        return skeletonSockets_;
    case SkeletonItemKind::MeshSocket:
        return meshSockets_;
    }

    return bones_;
}

} // namespace rocks::editor

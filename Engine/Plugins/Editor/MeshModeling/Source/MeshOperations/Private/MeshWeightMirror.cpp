#include <Core/Math/VectorUtility.h>
#include <Core/Optional.h>
#include <Core/Text/EditDistance.h>
#include <DynamicMesh/DynamicMesh.h>
#include <MeshOperations/MeshBrushSurface.h>
#include <MeshOperations/MeshWeightMirror.h>

namespace rocks {

namespace mesh_weight_mirror_file {

// 건너편의 정점을 찾는 거리다. 작은 공부터 키우며 처음 나온 것을 쓴다(UE
// EnsureMirrorDataIsUpdated).
constexpr double SearchStep = 2.0;
constexpr double SearchLimit = 14.0;
// 건너편 자리에서 이 안의 본들은 겹친 것으로 보고 이름으로 고른다(UE SearchThreshold).
constexpr double SameBoneDistance = 2.0;

enum class SidePlace : uint8 {
    Start,
    End,
    // 앞뒤로 글이 있어도 된다. 여러 번 나오면 마지막 것이다.
    Inside
};

struct SideMark {
    StringView from;
    StringView to;
    SidePlace place = SidePlace::Start;
};

// UE UAnimationSettings::MirrorFindReplaceExpressions의 기본 차례다.
constexpr SideMark SideMarks[] = {
    {"r_", "l_", SidePlace::Start},
    {"l_", "r_", SidePlace::Start},
    {"R_", "L_", SidePlace::Start},
    {"L_", "R_", SidePlace::Start},
    {"_l", "_r", SidePlace::End},
    {"_r", "_l", SidePlace::End},
    {"_R", "_L", SidePlace::End},
    {"_L", "_R", SidePlace::End},
    {"right", "left", SidePlace::Start},
    {"left", "right", SidePlace::Start},
    {"Right", "Left", SidePlace::Start},
    {"Left", "Right", SidePlace::Start},
    {"right", "left", SidePlace::End},
    {"left", "right", SidePlace::End},
    {"Right", "Left", SidePlace::End},
    {"Left", "Right", SidePlace::End},
    {"_l_", "_r_", SidePlace::Inside},
    {"_r_", "_l_", SidePlace::Inside},
    {"_L_", "_R_", SidePlace::Inside},
    {"_R_", "_L_", SidePlace::Inside},
    {"_left_", "_right_", SidePlace::Inside},
    {"_right_", "_left_", SidePlace::Inside},
    {"_Left_", "_Right_", SidePlace::Inside},
    {"_Right_", "_Left_", SidePlace::Inside},
};

// 이것으로 시작하는 본은 가운데에 있어 자기가 거울 본이다.
constexpr StringView MiddleNames[] = {"spine", "Spine", "root", "Root", "pelvis",     "Pelvis",
                                      "neck",  "Neck",  "head", "Head", "ik_hand_gun"};

// 거울 이름을 세 조각으로 가진 것이다.
struct MirroredName {
    StringView before;
    StringView side;
    StringView after;

    // Name처럼 ASCII 대소문자를 가리지 않는다.
    bool Matches(StringView name) const noexcept {
        const usize size = before.ByteCount() + side.ByteCount() + after.ByteCount();
        if (name.ByteCount() != size || !name.StartsWith(before) || !name.EndsWith(after)) {
            return false;
        }

        const auto middle = name.TryMidBytes(before.ByteCount(), side.ByteCount());
        return middle && middle.Value().StartsWith(side);
    }
};

// 이름에 쪽 표시가 없으면 비었다.
Optional<MirroredName> MirrorName(StringView name) noexcept {
    for (const SideMark& mark : SideMarks) {
        usize at = StringView::NotFound;
        if (mark.place == SidePlace::Start) {
            at = name.StartsWith(mark.from, StringComparison::CaseSensitive) ? 0 : at;
        } else if (mark.place == SidePlace::End) {
            at = name.EndsWith(mark.from, StringComparison::CaseSensitive)
                     ? name.ByteCount() - mark.from.ByteCount()
                     : at;
        } else {
            at = name.Find(mark.from, StringComparison::CaseSensitive,
                           StringSearchDirection::FromEnd);
        }

        if (at != StringView::NotFound) {
            // 표시는 ASCII라 글자 가운데를 자르지 않는다.
            return MirroredName{name.TryLeftBytes(at).Value(), mark.to,
                                name.TryMidBytes(at + mark.from.ByteCount()).Value()};
        }
    }

    for (const StringView middle : MiddleNames) {
        if (name.StartsWith(middle, StringComparison::CaseSensitive)) {
            return MirroredName{name, {}, {}};
        }
    }

    return {};
}

// 두 이름이 얼마나 비슷한가다. 같으면 1이다.
double Likeness(StringView left, StringView right) noexcept {
    const usize length = left.ByteCount() + right.ByteCount();
    const auto distance = LevenshteinDistance(left, right, EditDistanceCase::AsciiInsensitive);
    return length == 0 || !distance
               ? 0.0
               : 1.0 - static_cast<double>(distance.Value()) / static_cast<double>(length);
}

} // namespace mesh_weight_mirror_file

using namespace mesh_weight_mirror_file;

uint32 FindMirroredBone(Span<const MeshMirrorBone> bones, uint32 bone,
                        const MeshMirrorPlane& plane) noexcept {
    const StringView name = bones[bone].name;
    if (const Optional<MirroredName> mirrored = MirrorName(name); mirrored.HasValue()) {
        for (uint32 index = 0; index < bones.Size(); ++index) {
            if (mirrored.Value().Matches(bones[index].name)) {
                return index;
            }
        }
    }

    const Vec3d across = plane.Reflect(bones[bone].position);
    uint32 closest = 0;
    uint32 likeliest = 0;
    uint32 near = 0;
    double best = 0.0;
    for (uint32 index = 0; index < bones.Size(); ++index) {
        const double distance = DistanceSquared(bones[index].position, across);
        if (distance < DistanceSquared(bones[closest].position, across)) {
            closest = index;
        }

        if (distance <= SameBoneDistance * SameBoneDistance) {
            ++near;
            if (const double likeness = Likeness(bones[index].name, name); likeness > best) {
                likeliest = index;
                best = likeness;
            }
        }
    }

    return near > 1 && best > 0.0 ? likeliest : closest;
}

MeshWeightMirror::MeshWeightMirror(Allocator& allocator) noexcept
    : bones_(allocator), sources_(allocator), isTarget_(allocator) {
}

Result<void> MeshWeightMirror::Build(const DynamicMesh& mesh, Span<const Vec3d> positions,
                                     Span<const MeshMirrorBone> bones,
                                     const MeshMirrorPlane& plane) noexcept {
    bones_.Clear();
    sources_.Clear();
    isTarget_.Clear();
    MeshBrushSurface surface(bones_.GetAllocator());
    Array<MeshBrushVertex> near(bones_.GetAllocator());
    Result<void> made = surface.Build(mesh, positions);
    if (made) {
        made = bones_.TryReserve(bones.Size());
    }

    if (made) {
        made = sources_.TryResize(mesh.VertexIdLimit());
    }

    if (made) {
        made = isTarget_.TryResize(mesh.VertexIdLimit());
    }

    if (!made) {
        return made;
    }

    for (uint32 bone = 0; bone < bones.Size(); ++bone) {
        (void)bones_.TryPushBack(FindMirroredBone(bones, bone, plane));
    }

    for (uint32& source : sources_) {
        source = InvalidMeshId;
    }

    for (const uint32 vertex : mesh.Vertices()) {
        isTarget_[vertex] = plane.IsTarget(positions[vertex]);
        if (!isTarget_[vertex]) {
            continue;
        }

        const Vec3d across = plane.Reflect(positions[vertex]);
        near.Clear();
        for (double radius = SearchStep; near.IsEmpty() && radius <= SearchLimit;
             radius += SearchStep) {
            if (auto found = surface.CollectBall(across, radius, near); !found) {
                return found;
            }
        }

        const MeshBrushVertex* nearest = nullptr;
        for (const MeshBrushVertex& item : near) {
            if (nearest == nullptr || item.distance < nearest->distance ||
                (item.distance == nearest->distance && item.vertex < nearest->vertex)) {
                nearest = &item;
            }
        }

        if (nearest != nullptr && !plane.IsTarget(positions[nearest->vertex])) {
            sources_[vertex] = nearest->vertex;
        }
    }

    return Result<void>::Success();
}

Result<void> MeshWeightMirror::Mirror(Span<const uint32> vertices,
                                      Span<const EditedBoneWeights> weights, Array<uint32>& targets,
                                      Array<EditedBoneWeights>& mirrored) noexcept {
    targets.Clear();
    mirrored.Clear();
    missing_ = 0;
    Array<bool> isPicked(bones_.GetAllocator());
    if (auto sized = isPicked.TryResize(sources_.Size()); !sized) {
        return sized;
    }

    for (const uint32 vertex : vertices) {
        isPicked[vertex] = true;
    }

    for (uint32 vertex = 0; vertex < sources_.Size(); ++vertex) {
        const uint32 source = sources_[vertex];
        if (source == InvalidMeshId) {
            missing_ += isTarget_[vertex] && isPicked[vertex] ? 1 : 0;
            continue;
        }

        if (!isPicked[vertex] && !isPicked[source]) {
            continue;
        }

        EditedBoneWeight items[EditedBoneWeights::MaxCount];
        uint32 count = 0;
        for (const EditedBoneWeight& item : weights[source].Items()) {
            const uint32 bone = item.bone < bones_.Size() ? bones_[item.bone] : item.bone;
            uint32 slot = 0;
            while (slot < count && items[slot].bone != bone) {
                ++slot;
            }

            if (slot == count) {
                items[count++] = {bone, 0.0f};
            }

            items[slot].weight += item.weight;
        }

        Result<void> added = targets.TryPushBack(vertex);
        if (added) {
            added = mirrored.TryPushBack(
                EditedBoneWeights::FromItems(Span<const EditedBoneWeight>(items, count)));
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

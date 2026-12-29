#include <MeshTools/SkeletalMeshLodPreset.h>

#include <Animation/BoneHierarchy.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Material/MaterialBase.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMeshLodSettings.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.generated.h>
#include <Platform/Memory.h>

#include "MeshImportCommon.h"
#include "SkeletalMeshLodChoice.h"

// LOD 설정 에셋과 메시 사이의 값 옮기기다(Docs/Design/MeshAnimationAssets 6.9.2절).
namespace rocks {

namespace {

namespace skeletal_mesh_lod_preset {

struct DefaultLod {
    float screenSize;
    float percentTriangles;
};

// 새 에셋의 LOD다(UE BaseEngine.ini).
constexpr DefaultLod DefaultLods[] = {
    {1.0f, 0.5f},
    {0.3f, 0.25f},
    {0.15f, 0.125f},
    {0.1f, 0.06f},
};

// 저장 byte가 같은지다(-0.0과 NaN도 값으로 본다).
template <class T>
bool SameBits(const T& left, const T& right) noexcept {
    return platform::MemoryEquals(&left, &right, sizeof(T));
}

template <class PerPlatform>
bool SamePerPlatform(const PerPlatform& left, const PerPlatform& right) noexcept {
    if (!SameBits(left.defaultValue, right.defaultValue) ||
        left.perPlatform.Count() != right.perPlatform.Count()) {
        return false;
    }

    for (const auto& item : left.perPlatform) {
        const auto* other = right.perPlatform.Find(item.key);
        if (other == nullptr || !SameBits(*other, item.value)) {
            return false;
        }
    }

    return true;
}

template <class T>
bool SameElements(const Array<T>& left, const Array<T>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

usize PresetLodCount(const SkeletalMesh& mesh, const SkeletalMeshLodSettings& settings) noexcept {
    return math::Min(mesh.sourceLods.Size(), settings.lods.Size());
}

// LOD lod에 쓸 축소 설정이다. 기준은 앞 LOD이거나, 제 원본이 있을 때의 자기 번호다.
SkeletalMeshReductionSettings ReductionFor(const SkeletalMeshSourceLod& source, usize lod,
                                           const SkeletalMeshLodPreset& preset) noexcept {
    SkeletalMeshReductionSettings made = preset.reduction;
    const int32 last = static_cast<int32>(lod) - (source.hasSource ? 0 : 1);
    // 원본 없는 LOD 0은 쓸 수 있는 기준이 없으므로 지금 값을 둔다.
    made.baseLod = last < 0 ? source.reduction.baseLod
                            : math::Min(math::Max(preset.reduction.baseLod, 0), last);
    return made;
}

// bone의 부모다. 부모가 앞에 있지 않은 틀린 계층은 쿠킹이 거부하므로 여기서는 루트로 본다.
int32 EarlierParent(const BoneHierarchy& bones, int32 bone) noexcept {
    const int32 parent = bones.bones[static_cast<usize>(bone)].parentIndex;
    return parent >= 0 && parent < bone ? parent : NoParentBone;
}

// 메시의 본마다 preset이 적은 본이 뜻하는 것(Remove면 뺄 본, Keep이면 남길 본)을 1로 적는다.
void MarkFilterBones(const BoneHierarchy& bones, const SkeletalMeshLodPreset& preset,
                     Array<uint8>& marked) noexcept {
    for (const SkeletalMeshBoneFilterEntry& entry : preset.bones) {
        const int32 found = FindBoneIndex(bones, entry.bone);
        if (found == NoParentBone) {
            continue;
        }

        if (preset.boneFilter == SkeletalMeshBoneFilter::Keep) {
            for (int32 bone = entry.excludeSelf ? EarlierParent(bones, found) : found;
                 bone != NoParentBone; bone = EarlierParent(bones, bone)) {
                marked[static_cast<usize>(bone)] = 1;
            }
        } else if (!entry.excludeSelf) {
            marked[static_cast<usize>(found)] = 1;
        } else {
            for (usize bone = static_cast<usize>(found) + 1; bone < marked.Size(); ++bone) {
                if (bones.bones[bone].parentIndex == found) {
                    marked[bone] = 1;
                }
            }
        }
    }
}

// preset이 뺄 본을 본 차례로 적는다. 쿠킹이 자손을 함께 빼므로 가지마다 가장 위의 본만 적는다.
// 쿠킹은 루트를 빼지 않고 그 자손도 그대로 두므로, 루트는 적지 않고 자손을 가리지도 않는다.
Result<void> CollectRemovedBones(const BoneHierarchy& bones, const SkeletalMeshLodPreset& preset,
                                 Array<Name>& out) noexcept {
    const usize count = bones.bones.Size();
    Array<uint8> marked(out.GetAllocator());
    Array<uint8> removed(out.GetAllocator());
    if (!marked.TryResize(count) || !removed.TryResize(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    MarkFilterBones(bones, preset, marked);
    const uint8 removes = preset.boneFilter == SkeletalMeshBoneFilter::Keep ? 0 : 1;
    for (usize bone = 0; bone < count; ++bone) {
        const int32 parent = EarlierParent(bones, static_cast<int32>(bone));
        if (parent == NoParentBone) {
            continue;
        }

        const bool covered = removed[static_cast<usize>(parent)] != 0;
        removed[bone] = covered || marked[bone] == removes ? 1 : 0;
        if (!covered && removed[bone] != 0) {
            if (auto pushed = out.TryPushBack(bones.bones[bone].name); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

template <class T>
bool Contains(const Array<T>& values, const T& value) noexcept {
    for (const T& one : values) {
        if (one == value) {
            return true;
        }
    }

    return false;
}

// 메시에 있는 본만 한 번씩 적는다.
Result<void> CollectBones(const BoneHierarchy& bones, const Array<Name>& wanted,
                          Array<Name>& out) noexcept {
    for (const Name& name : wanted) {
        if (FindBoneIndex(bones, name) == NoParentBone || Contains(out, name)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(name); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// LOD lod가 쓰는 원본에 있는 섹션만 한 번씩 적는다.
Result<void> CollectSections(const SkeletalMesh& mesh, usize lod, const Array<int32>& wanted,
                             Array<int32>& out) noexcept {
    const SkeletalLodBuildChoice choice = ChooseSkeletalLodBuild(mesh, static_cast<uint32>(lod));
    const uint32 count = choice.hasInput ? choice.data->polygonGroupCount : 0;
    for (const int32 section : wanted) {
        if (section < 0 || static_cast<uint32>(section) >= count || Contains(out, section)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(section); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 메시에 맞춰 고른 목록이다.
struct LodLists {
    explicit LodLists(Allocator& allocator) noexcept
        : bonesToRemove(allocator), bonesToPrioritize(allocator), sectionsToPrioritize(allocator) {
    }

    Array<Name> bonesToRemove;
    Array<Name> bonesToPrioritize;
    Array<int32> sectionsToPrioritize;
};

Result<void> CollectLists(const SkeletalMesh& mesh, usize lod, const SkeletalMeshLodPreset& preset,
                          LodLists& out) noexcept {
    if (auto collected = CollectRemovedBones(mesh.bones, preset, out.bonesToRemove); !collected) {
        return collected;
    }

    if (auto collected = CollectBones(mesh.bones, preset.bonesToPrioritize, out.bonesToPrioritize);
        !collected) {
        return collected;
    }

    return CollectSections(mesh, lod, preset.sectionsToPrioritize, out.sectionsToPrioritize);
}

// 축소 설정을 뺀 LOD의 값이 preset과 같은지다.
bool IsSameLod(const SkeletalMeshSourceLod& source, const SkeletalMeshLodPreset& preset,
               const LodLists& lists) noexcept {
    return SameBits(source.lodHysteresis, preset.lodHysteresis) &&
           SameBits(source.weightOfPrioritization, preset.weightOfPrioritization) &&
           SamePerPlatform(source.screenSize, preset.screenSize) &&
           SameElements(source.bonesToRemove, lists.bonesToRemove) &&
           SameElements(source.bonesToPrioritize, lists.bonesToPrioritize) &&
           SameElements(source.sectionsToPrioritize, lists.sectionsToPrioritize) &&
           source.bakePose == preset.bakePose;
}

template <class T>
Result<void> CopyElements(const Array<T>& from, Array<T>& to) noexcept {
    to.Clear();
    return to.TryAppend(from.View());
}

// 축소 설정을 뺀 LOD 하나의 값을 쓴다. 섹션은 축소 설정을 쓴 뒤의 원본으로 본다. 바꿨으면 참이다.
Result<bool> WriteLod(SkeletalMesh& mesh, usize lod, const SkeletalMeshLodPreset& preset) noexcept {
    LodLists lists(mesh.sourceLods.GetAllocator());
    if (auto collected = CollectLists(mesh, lod, preset, lists); !collected) {
        return Result<bool>::Failure(collected.Error());
    }

    SkeletalMeshSourceLod& source = mesh.sourceLods[lod];
    if (IsSameLod(source, preset, lists)) {
        return Result<bool>::Success(false);
    }

    source.lodHysteresis = preset.lodHysteresis;
    source.weightOfPrioritization = preset.weightOfPrioritization;
    Result<void> copied = mesh_import::CopyPerPlatform(preset.screenSize, source.screenSize);
    if (copied) {
        copied = CopyElements(lists.bonesToRemove, source.bonesToRemove);
    }

    if (copied) {
        copied = CopyElements(lists.bonesToPrioritize, source.bonesToPrioritize);
    }

    if (copied) {
        copied = CopyElements(lists.sectionsToPrioritize, source.sectionsToPrioritize);
    }

    if (copied) {
        copied = source.bakePose.TryAssign(preset.bakePose);
    }

    return copied ? Result<bool>::Success(true) : Result<bool>::Failure(copied.Error());
}

Result<void> MakePreset(const SkeletalMesh& mesh, usize lod, SkeletalMeshLodPreset& out) noexcept {
    const SkeletalMeshSourceLod& source = mesh.sourceLods[lod];
    out.lodHysteresis = source.lodHysteresis;
    out.weightOfPrioritization = source.weightOfPrioritization;
    out.reduction = source.reduction;
    for (const Name& name : source.bonesToRemove) {
        SkeletalMeshBoneFilterEntry entry;
        entry.bone = name;
        if (auto pushed = out.bones.TryPushBack(entry); !pushed) {
            return pushed;
        }
    }

    if (auto copied = mesh_import::CopyPerPlatform(source.screenSize, out.screenSize); !copied) {
        return copied;
    }

    if (auto copied = out.bonesToPrioritize.TryAppend(source.bonesToPrioritize.View()); !copied) {
        return copied;
    }

    if (auto collected =
            CollectSections(mesh, lod, source.sectionsToPrioritize, out.sectionsToPrioritize);
        !collected) {
        return collected;
    }

    return out.bakePose.TryAssign(source.bakePose);
}

} // namespace skeletal_mesh_lod_preset

} // namespace

bool SkeletalMeshLodPresetsChangeReduction(const SkeletalMesh& mesh,
                                           const SkeletalMeshLodSettings& settings) noexcept {
    using namespace skeletal_mesh_lod_preset;
    for (usize lod = 0; lod < PresetLodCount(mesh, settings); ++lod) {
        const SkeletalMeshSourceLod& source = mesh.sourceLods[lod];
        if (!AreSkeletalMeshReductionSettingsEqual(source.reduction,
                                                   ReductionFor(source, lod, settings.lods[lod]))) {
            return true;
        }
    }

    return false;
}

Result<bool> ApplySkeletalMeshLodPresets(SkeletalMesh& mesh,
                                         const SkeletalMeshLodSettings& settings,
                                         Span<const SkeletalLodGroupNames> groups,
                                         Array<LostClothBinding>& lost) noexcept {
    using namespace skeletal_mesh_lod_preset;
    const usize count = PresetLodCount(mesh, settings);
    Array<SkeletalMeshLodChange> changes(mesh.sourceLods.GetAllocator());
    if (auto reserved = changes.TryReserve(count); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (usize lod = 0; lod < count; ++lod) {
        (void)changes.TryPushBack(SkeletalMeshLodChange{
            .lod = static_cast<uint32>(lod),
            .reduction = ReductionFor(mesh.sourceLods[lod], lod, settings.lods[lod])});
    }

    auto reduced = ApplySkeletalMeshLodSettings(
        mesh, {.lodCount = {}, .changes = changes.View(), .groups = groups}, lost);
    if (!reduced) {
        return reduced;
    }

    bool changed = reduced.Value();
    if (!SamePerPlatform(mesh.minLod, settings.minLod)) {
        changed = true;
        if (auto copied = mesh_import::CopyPerPlatform(settings.minLod, mesh.minLod); !copied) {
            return Result<bool>::Failure(copied.Error());
        }
    }

    for (usize lod = 0; lod < count; ++lod) {
        auto written = WriteLod(mesh, lod, settings.lods[lod]);
        if (!written) {
            return written;
        }

        changed = changed || written.Value();
    }

    return Result<bool>::Success(changed);
}

Result<bool> SkeletalMeshLodPresetsDiffer(const SkeletalMesh& mesh,
                                          const SkeletalMeshLodSettings& settings) noexcept {
    using namespace skeletal_mesh_lod_preset;
    // 축소 설정이 같으면 섹션이 읽는 원본도 적용한 뒤와 같다.
    if (!SamePerPlatform(mesh.minLod, settings.minLod) ||
        SkeletalMeshLodPresetsChangeReduction(mesh, settings)) {
        return Result<bool>::Success(true);
    }

    for (usize lod = 0; lod < PresetLodCount(mesh, settings); ++lod) {
        LodLists lists(mesh.sourceLods.GetAllocator());
        if (auto collected = CollectLists(mesh, lod, settings.lods[lod], lists); !collected) {
            return Result<bool>::Failure(collected.Error());
        }

        if (!IsSameLod(mesh.sourceLods[lod], settings.lods[lod], lists)) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

Result<void> MakeDefaultSkeletalMeshLodPresets(SkeletalMeshLodSettings& settings) noexcept {
    using namespace skeletal_mesh_lod_preset;
    Array<SkeletalMeshLodPreset> lods(settings.lods.GetAllocator());
    for (const DefaultLod& values : DefaultLods) {
        SkeletalMeshLodPreset preset(settings.lods.GetAllocator());
        preset.screenSize.defaultValue = values.screenSize;
        preset.reduction.percentTriangles = values.percentTriangles;
        if (auto pushed = lods.TryPushBack(Move(preset)); !pushed) {
            return pushed;
        }
    }

    settings.lods = Move(lods);
    return Result<void>::Success();
}

Result<void> MakeSkeletalMeshLodPresets(const SkeletalMesh& mesh,
                                        SkeletalMeshLodSettings& settings) noexcept {
    using namespace skeletal_mesh_lod_preset;
    Allocator& allocator = settings.lods.GetAllocator();
    PerPlatformInt32 minLod(allocator);
    if (auto copied = mesh_import::CopyPerPlatform(mesh.minLod, minLod); !copied) {
        return copied;
    }

    Array<SkeletalMeshLodPreset> lods(allocator);
    if (auto reserved = lods.TryReserve(mesh.sourceLods.Size()); !reserved) {
        return reserved;
    }

    for (usize lod = 0; lod < mesh.sourceLods.Size(); ++lod) {
        SkeletalMeshLodPreset preset(allocator);
        if (auto made = MakePreset(mesh, lod, preset); !made) {
            return made;
        }

        (void)lods.TryPushBack(Move(preset));
    }

    settings.minLod = Move(minLod);
    settings.lods = Move(lods);
    return Result<void>::Success();
}

} // namespace rocks

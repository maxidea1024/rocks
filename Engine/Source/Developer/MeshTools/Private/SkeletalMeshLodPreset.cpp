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

// 값이 다를 때만 쓰고 changed를 참으로 둔다.
class ValueWriter {
public:
    void Write(float& target, float value) noexcept {
        if (!SameBits(target, value)) {
            target = value;
            changed_ = true;
        }
    }

    template <class PerPlatform>
    Result<void> WritePerPlatform(PerPlatform& target, const PerPlatform& value) noexcept {
        if (SamePerPlatform(target, value)) {
            return Result<void>::Success();
        }

        changed_ = true;
        return mesh_import::CopyPerPlatform(value, target);
    }

    template <class T>
    Result<void> WriteArray(Array<T>& target, const Array<T>& value) noexcept {
        if (SameElements(target, value)) {
            return Result<void>::Success();
        }

        changed_ = true;
        target.Clear();
        return target.TryAppend(value.View());
    }

    Result<void> WriteClip(SoftObjectRef<AnimationClip>& target,
                           const SoftObjectRef<AnimationClip>& value) noexcept {
        if (target == value) {
            return Result<void>::Success();
        }

        changed_ = true;
        return target.TryAssign(value);
    }

    void MarkChanged(bool changed) noexcept {
        changed_ = changed_ || changed;
    }

    bool IsChanged() const noexcept {
        return changed_;
    }

private:
    bool changed_ = false;
};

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

// 축소 설정을 뺀 LOD 하나의 값을 쓴다. 섹션은 축소 설정을 쓴 뒤의 원본으로 본다.
Result<void> WriteLod(SkeletalMesh& mesh, usize lod, const SkeletalMeshLodPreset& preset,
                      ValueWriter& writer) noexcept {
    Allocator& allocator = mesh.sourceLods.GetAllocator();
    Array<Name> removed(allocator);
    Array<Name> prioritized(allocator);
    Array<int32> sections(allocator);
    if (auto collected = CollectRemovedBones(mesh.bones, preset, removed); !collected) {
        return collected;
    }

    if (auto collected = CollectBones(mesh.bones, preset.bonesToPrioritize, prioritized);
        !collected) {
        return collected;
    }

    if (auto collected = CollectSections(mesh, lod, preset.sectionsToPrioritize, sections);
        !collected) {
        return collected;
    }

    SkeletalMeshSourceLod& source = mesh.sourceLods[lod];
    writer.Write(source.lodHysteresis, preset.lodHysteresis);
    writer.Write(source.weightOfPrioritization, preset.weightOfPrioritization);
    if (auto written = writer.WritePerPlatform(source.screenSize, preset.screenSize); !written) {
        return written;
    }

    if (auto written = writer.WriteArray(source.bonesToRemove, removed); !written) {
        return written;
    }

    if (auto written = writer.WriteArray(source.bonesToPrioritize, prioritized); !written) {
        return written;
    }

    if (auto written = writer.WriteArray(source.sectionsToPrioritize, sections); !written) {
        return written;
    }

    return writer.WriteClip(source.bakePose, preset.bakePose);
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

    ValueWriter writer;
    writer.MarkChanged(reduced.Value());
    if (auto written = writer.WritePerPlatform(mesh.minLod, settings.minLod); !written) {
        return Result<bool>::Failure(written.Error());
    }

    for (usize lod = 0; lod < count; ++lod) {
        if (auto written = WriteLod(mesh, lod, settings.lods[lod], writer); !written) {
            return Result<bool>::Failure(written.Error());
        }
    }

    return Result<bool>::Success(writer.IsChanged());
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

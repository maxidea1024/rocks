#include <MeshTools/MeshLodEditing.h>
#include <MeshTools/StaticMeshCook.h>

#include <Core/Math/MathUtility.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshSourceLod.h>

// 메시 LOD 설정 편집이다(Docs/Design/MeshEditor 9장).
namespace rocks {

namespace {

// LOD 0의 기본 화면 크기와, 겹친 뒤 LOD를 떼어 놓는 간격이다(UE StaticMeshEditorTools.cpp
// ApplyChanges).
constexpr float FirstLodScreenSize = 1.0f;
constexpr float ScreenSizeStep = 0.01f;

// value를 target에 쓴다(다르면 참).
bool AssignScreenSize(float& target, float value) noexcept {
    if (target == value) {
        return false;
    }

    target = value;
    return true;
}

// lod가 직접 만든 LOD인지다(UE SetNumSourceModels): 원본이 있고, 줄인다면 자기 원본을 줄인다.
bool IsAuthoredLod(const StaticMesh& mesh, usize lod) noexcept {
    const StaticMeshSourceLod& source = mesh.sourceLods[lod];
    return source.hasSource && (!IsStaticMeshLodGenerated(source) ||
                                source.reduction.baseLod == static_cast<int32>(lod));
}

// lod 앞에서 가장 가까운 직접 만든 LOD다(없으면 0).
int32 PreviousAuthoredLod(const StaticMesh& mesh, usize lod) noexcept {
    for (usize previous = lod; previous-- > 1;) {
        if (IsAuthoredLod(mesh, previous)) {
            return static_cast<int32>(previous);
        }
    }

    return 0;
}

} // namespace

// 정적 메시 축소기는 있다(ReduceStaticMeshLod). 편집기의 축소 묶음과 LOD 수 칸(MX2c4)이 그것을
// 적용할 수 있게 되면 참으로 바꾼다.
bool IsMeshReductionAvailable() noexcept {
    return false;
}

Result<bool> ApplyStaticMeshLodSettings(StaticMesh& mesh,
                                        Span<const StaticMeshLodBuildChange> changes) noexcept {
    for (const StaticMeshLodBuildChange& change : changes) {
        if (change.lod >= mesh.sourceLods.Size()) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }
    }

    bool changed = false;
    for (const StaticMeshLodBuildChange& change : changes) {
        MeshBuildSettings& build = mesh.sourceLods[change.lod].build;
        if (!AreMeshBuildSettingsEqual(build, change.build)) {
            build = change.build;
            changed = true;
        }
    }

    if (mesh.autoComputeLodScreenSize) {
        return Result<bool>::Success(changed);
    }

    for (usize lod = 0; lod < mesh.sourceLods.Size(); ++lod) {
        float& size = mesh.sourceLods[lod].screenSize.defaultValue;
        if (lod == 0) {
            changed = AssignScreenSize(size, FirstLodScreenSize) || changed;
        } else if (size >= mesh.sourceLods[lod - 1].screenSize.defaultValue) {
            const float apart = FirstLodScreenSize - ScreenSizeStep * static_cast<float>(lod);
            changed = AssignScreenSize(size, apart) || changed;
        }
    }

    return Result<bool>::Success(changed);
}

bool SetStaticMeshAutoScreenSize(StaticMesh& mesh, bool automatic) noexcept {
    if (mesh.autoComputeLodScreenSize == automatic) {
        return false;
    }

    mesh.autoComputeLodScreenSize = automatic;
    if (automatic) {
        return true;
    }

    // 상한을 넘는 LOD는 쿠킹이 거절한다. 그 값은 그대로 둔다.
    float sizes[StaticMeshMaxLods] = {};
    const usize count =
        mesh.sourceLods.Size() < StaticMeshMaxLods ? mesh.sourceLods.Size() : StaticMeshMaxLods;
    StaticMeshAutoScreenSizes(Span<float>(sizes, count));
    for (usize lod = 0; lod < count; ++lod) {
        mesh.sourceLods[lod].screenSize.defaultValue = lod == 0 ? FirstLodScreenSize : sizes[lod];
    }

    return true;
}

Result<void> RemoveStaticMeshLod(StaticMesh& mesh, uint32 lod) noexcept {
    if (lod == 0 || lod >= mesh.sourceLods.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto removed = mesh.sourceLods.TryRemoveAt(lod); !removed) {
        return removed;
    }

    // 표는 (LOD, 섹션) 차례다. 지운 LOD의 항목을 빼고 뒤를 당겨도 차례가 남는다.
    const int32 gone = static_cast<int32>(lod);
    usize kept = 0;
    for (usize index = 0; index < mesh.sectionInfo.Size(); ++index) {
        MeshSectionInfoEntry entry = mesh.sectionInfo[index];
        if (entry.lod == gone) {
            continue;
        }

        entry.lod -= entry.lod > gone ? 1 : 0;
        mesh.sectionInfo[kept++] = entry;
    }

    if (kept < mesh.sectionInfo.Size()) {
        (void)mesh.sectionInfo.TryRemoveAt(kept, mesh.sectionInfo.Size() - kept);
    }

    // 앞 LOD부터 고쳐야 직접 만든 LOD 판정이 새 번호로 맞는다.
    for (usize index = lod; index < mesh.sourceLods.Size(); ++index) {
        int32& base = mesh.sourceLods[index].reduction.baseLod;
        if (base > gone) {
            --base;
        } else if (base == gone) {
            base = PreviousAuthoredLod(mesh, index);
        }

        base = math::Clamp(base, 0, static_cast<int32>(index));
    }

    return Result<void>::Success();
}

} // namespace rocks

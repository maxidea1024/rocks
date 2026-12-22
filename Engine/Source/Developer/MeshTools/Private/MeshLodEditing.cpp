#include <MeshTools/MeshLodEditing.h>
#include <MeshTools/StaticMeshCook.h>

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

} // namespace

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

} // namespace rocks

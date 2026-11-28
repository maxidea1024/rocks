#pragma once

#include <MeshTools/Fbx/FbxImporter.h>
#include <MeshTools/StaticMeshImport.h>
#include <AnimationTools/SkeletonImport.h>
#include <ufbx.h>

namespace rocks::fbx {

inline StringView NameOf(ufbx_string value) noexcept {
    return {value.data, value.length};
}

inline Result<void> Invalid(AssetImportContext& ctx, uint64 detail = 0) noexcept {
    return ctx.Fail(AssetDiagnosticCode::InvalidMeshData, ErrorCode::InvalidArgument, detail);
}

inline Vec3 Vector(ufbx_vec3 v) noexcept {
    return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
}

struct Geometry {
    explicit Geometry(Allocator& allocator) noexcept
        : source(allocator), slots(allocator), bones(allocator), materialGroups(allocator),
          slotNames(allocator) {
    }

    MeshSource source;
    Array<StaticMeshImportSlot> slots;
    Array<SkeletonImportBone> bones;
    Array<uint32> materialGroups;
    Array<String> slotNames;
};

Result<void> ReadMesh(AssetImportContext& ctx, const ufbx_scene& scene, bool skinned,
                      Geometry& out) noexcept;
bool IsRenderNode(const ufbx_node& node) noexcept;
Result<void> PrepareMaterials(AssetImportContext& ctx, const ufbx_scene& scene, Geometry& out,
                              uint32 attribute) noexcept;
Result<void> ReadSkeleton(AssetImportContext& ctx, const ufbx_scene& scene, Geometry& out,
                          Array<int32>& nodeToBone) noexcept;
Result<void> AddWeights(AssetImportContext& ctx, const ufbx_skin_deformer& skin,
                        const Array<int32>& nodeToBone, MeshSource& source, uint32 firstVertex,
                        uint32 attribute) noexcept;
Result<void> ReadAnimation(AssetImportContext& ctx, const ufbx_scene& scene) noexcept;
ufbx_allocator_opts ParserAllocator(Allocator& allocator) noexcept;
Result<void> ParserFailure(AssetImportContext& ctx, ufbx_error_type error,
                           AssetDiagnosticCode diagnostic) noexcept;
Result<Transform> ToTransform(const ufbx_matrix& matrix) noexcept;

} // namespace rocks::fbx

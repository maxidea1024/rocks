#include "FbxImportInternal.h"
#include <Animation/AnimationClip.generated.h>
#include <Animation/Skeleton.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <MeshTools/Fbx/FbxAnimationOptions.generated.h>
#include <MeshTools/SkeletalMeshImport.h>

namespace rocks {
namespace fbx {

ufbx_allocator_opts ParserAllocator(Allocator& allocator) noexcept {
    ufbx_allocator_opts opts{};
    constexpr usize ParserMemoryBudget = 512u * 1024u * 1024u;
    opts.memory_limit = ParserMemoryBudget;
    opts.allocator.user = &allocator;
    opts.allocator.alloc_fn = [](void* user, size_t size) -> void* {
        auto block = static_cast<Allocator*>(user)->Allocate(size, 16);
        return block ? block.Value() : nullptr;
    };
    opts.allocator.free_fn = [](void* user, void* ptr, size_t) {
        (void)static_cast<Allocator*>(user)->Deallocate(ptr);
    };
    return opts;
}

Result<void> ParserFailure(AssetImportContext& ctx, ufbx_error_type error,
                           AssetDiagnosticCode diagnostic) noexcept {
    switch (error) {
    case UFBX_ERROR_OUT_OF_MEMORY:
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    case UFBX_ERROR_MEMORY_LIMIT:
    case UFBX_ERROR_ALLOCATION_LIMIT:
    case UFBX_ERROR_NODE_DEPTH_LIMIT:
        return ctx.Fail(diagnostic, ErrorCode::CapacityExceeded, error);
    case UFBX_ERROR_UNRECOGNIZED_FILE_FORMAT:
    case UFBX_ERROR_UNSUPPORTED_VERSION:
        return ctx.Fail(AssetDiagnosticCode::UnsupportedSourceFormat, ErrorCode::Unsupported,
                        error);
    default:
        return ctx.Fail(diagnostic, ErrorCode::CorruptData, error);
    }
}
} // namespace fbx

FbxImporter::FbxImporter(FbxAssetKind kind) noexcept : kind_(kind) {
    static constexpr StringView extensions[] = {"fbx"};
    static constexpr AssetImportNameRule outputNames[] = {
        {TypeIdOf<StaticMesh>(), "SM_", {}},
        {TypeIdOf<SkeletalMesh>(), "SK_", {}},
        {TypeIdOf<Skeleton>(), "SKEL_", "Skeleton"},
        {TypeIdOf<AnimationClip>(), "AS_", {}},
    };
    info_.outputNames = Span<const AssetImportNameRule>(outputNames);
    info_.version = 1;
    info_.tagPrefix = "fbx";
    switch (kind) {
    case FbxAssetKind::StaticMesh:
        info_.id = {0xb28d23191c714305ull, 0x8877d63a03833cf7ull};
        info_.name = "fbx_static_mesh";
        info_.extensions = Span<const StringView>(extensions);
        info_.outputType = TypeIdOf<StaticMesh>();
        break;
    case FbxAssetKind::SkeletalMesh:
        info_.id = {0xe65dbb66f0424f54ull, 0x9efaccb868a82602ull};
        info_.name = "fbx_skeletal_mesh";
        info_.outputType = TypeIdOf<SkeletalMesh>();
        break;
    case FbxAssetKind::Animation:
        info_.id = {0x34d3b268abad434bull, 0xb021d7b90713ce72ull};
        info_.name = "fbx_animation";
        info_.outputType = TypeIdOf<AnimationClip>();
        info_.optionsType = TypeIdOf<FbxAnimationOptions>();
        break;
    }
}

Result<void> FbxImporter::Import(AssetImportContext& ctx) noexcept {
    if (ctx.Sources().Size() != 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto& allocator = ctx.Registry().ObjectAllocator();
    const auto bytes = ctx.Sources()[0].bytes;
    ufbx_load_opts opts{};
    opts.file_format = UFBX_FILE_FORMAT_FBX;
    opts.temp_allocator = opts.result_allocator = fbx::ParserAllocator(allocator);

    // rocks는 +X 전방, +Y 오른쪽, +Z 위쪽이다. ufbx의 front는 관찰자 쪽(전방의 반대)이다.
    opts.target_axes = {UFBX_COORDINATE_AXIS_POSITIVE_Y, UFBX_COORDINATE_AXIS_POSITIVE_Z,
                        UFBX_COORDINATE_AXIS_NEGATIVE_X};
    opts.target_unit_meters = 0.01;
    opts.space_conversion = UFBX_SPACE_CONVERSION_ADJUST_TRANSFORMS;
    opts.handedness_conversion_axis = UFBX_MIRROR_AXIS_Y;
    opts.reverse_winding = true;
    opts.generate_missing_normals = true;
    opts.clean_skin_weights = true;
    opts.ignore_embedded = true;

    constexpr uint32 MaxHierarchyDepth = 512;
    opts.node_depth_limit = MaxHierarchyDepth;
    opts.index_error_handling = UFBX_INDEX_ERROR_HANDLING_ABORT_LOADING;

    ufbx_error error{};
    ufbx_unique_ptr<ufbx_scene> scene(ufbx_load_memory(bytes.Data(), bytes.Size(), &opts, &error));
    if (!scene) {
        return fbx::ParserFailure(ctx, error.type, AssetDiagnosticCode::InvalidSource);
    }

    if (kind_ == FbxAssetKind::Animation) {
        return fbx::ReadAnimation(ctx, *scene);
    }

    fbx::Geometry geometry(allocator);
    const bool skinned = kind_ == FbxAssetKind::SkeletalMesh;
    if (auto read = fbx::ReadMesh(ctx, *scene, skinned, geometry); !read) {
        return read;
    }

    auto output = ctx.Output({}, info_.outputType);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    if (skinned) {
        SkeletalMeshImportLod lod;
        lod.source = &geometry.source;
        lod.build.recomputeNormals = false;
        // 파일에서 가져온 LOD0는 원본 해상도다. 재임포트에서는 기존 LOD 설정을 보존한다.
        lod.reduction.percentTriangles = 1.0f;
        lod.reduction.percentVertices = 1.0f;

        SkeletalMeshImportSpec spec;
        spec.bones = geometry.bones.View();
        spec.slots = geometry.slots.View();
        spec.lods = {&lod, 1};
        return ImportSkeletalMesh(ctx, output.Value(), spec);
    }

    StaticMeshImportLod lod;
    lod.source = &geometry.source;
    lod.screenSize = 1;
    lod.build.recomputeNormals = false;

    StaticMeshImportSpec spec;
    spec.slots = geometry.slots.View();
    spec.lods = {&lod, 1};
    return ImportStaticMesh(ctx, output.Value(), spec);
}

} // namespace rocks

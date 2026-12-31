#include "MeshSourceBounds.h"

#include "MeshBuildInternal.h"
#include "SkeletalMeshLodChoice.h"
#include "StaticMeshLodInputs.h"

#include <AssetRuntime/Package.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <MeshSource/MeshSource.h>
#include <MeshSource/MeshSourceValidation.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <MeshTools/StaticMeshSourceBounds.h>
#include <Object/ObjectRegistry.h>

namespace rocks::mesh_source_bounds {
namespace {

using mesh_cook::InputData;
using mesh_cook::LodInput;
using mesh_cook::SelectLodInputs;

// 원본 LOD 하나에서 상자를 구하는 값이다. 빌드 입력과 같은 뜻이다.
struct SourceBoxInput {
    const MeshSourceData* data = nullptr;
    Vec3d buildScale{1.0, 1.0, 1.0};
    // 두 점이 이만큼 안에 있으면 같은 점으로 보고 그 삼각형을 뺀다(크기를 곱하기 전).
    float degenerateThreshold = 0.0f;
    Vec3d positiveExtension{};
    Vec3d negativeExtension{};
};

// 빌드가 렌더 정점으로 남기는 위치만 positions 앞쪽에 모으고 그 수를 준다: 퇴화하지 않은 삼각형의
// 코너가 쓰는 정점이다(BuildRenderVertices와 같은 규칙).
Result<usize> KeepRenderedPositions(Allocator& allocator, MeshSource& source,
                                    float degenerateThreshold) noexcept {
    const Span<Vec3> positions = source.Positions();
    Array<uint8> rendered(allocator);
    if (auto grown = rendered.TryResize(positions.Size()); !grown) {
        return Result<usize>::Failure(grown.Error());
    }

    for (uint8& mark : rendered) {
        mark = 0;
    }

    const Span<const uint32> cornerVertices = source.CornerVertices();
    for (const MeshTriangleCorners& triangle : source.TriangleCorners()) {
        const uint32 a = cornerVertices[triangle.corners[0]];
        const uint32 b = cornerVertices[triangle.corners[1]];
        const uint32 c = cornerVertices[triangle.corners[2]];
        if (mesh_build::PointsEqual(positions[a], positions[b], degenerateThreshold) ||
            mesh_build::PointsEqual(positions[a], positions[c], degenerateThreshold) ||
            mesh_build::PointsEqual(positions[b], positions[c], degenerateThreshold)) {
            continue;
        }

        rendered[a] = 1;
        rendered[b] = 1;
        rendered[c] = 1;
    }

    usize kept = 0;
    for (usize index = 0; index < positions.Size(); ++index) {
        if (rendered[index] != 0) {
            positions[kept++] = positions[index];
        }
    }

    return Result<usize>::Success(kept);
}

// input의 원본을 빌드한 LOD의 상자다(빌드하지 않고 위치만 본다 — float로 바꾼 buildScale을 곱하고
// bounds 확장을 더한다). 그려지는 삼각형이 없으면 빌드처럼 크기 0에서 시작한다.
Result<bool> ReadSourceBox(Allocator& allocator, ObjectRegistry& registry,
                           const ObjectAccessContext& access, ObjectHandle object,
                           const SourceBoxInput& input, Box<double>& box) noexcept {
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    auto outermost = registry.GetOutermost(access, object);
    if (!outermost) {
        return Result<bool>::Failure(outermost.Error());
    }

    auto borrowed = registry.Resolve<Package>(access, outermost.Value());
    if (!borrowed) {
        return Result<bool>::Failure(borrowed.Error());
    }

    auto package = borrowed.Value().Get();
    if (!package) {
        return Result<bool>::Failure(package.Error());
    }

    MeshSource source(allocator);
    if (auto loaded = source.Load(*input.data, *package.Value(), *names); !loaded) {
        return Result<bool>::Failure(loaded.Error());
    }

    // 빌드가 거부하는 원본은 크기도 주지 않는다. 통과하면 아래 번호가 모두 범위 안이다.
    MeshValidateOptions options;
    options.scratch = &allocator;
    if (auto valid = ValidateMeshSource(source, options); !valid) {
        return Result<bool>::Failure(valid.Error());
    }

    auto kept = KeepRenderedPositions(allocator, source, input.degenerateThreshold);
    if (!kept) {
        return Result<bool>::Failure(kept.Error());
    }

    const Span<Vec3> positions = Span<Vec3>(source.Positions().Data(), kept.Value());
    const Vec3 scale(static_cast<float>(input.buildScale.x), static_cast<float>(input.buildScale.y),
                     static_cast<float>(input.buildScale.z));
    for (Vec3& position : positions) {
        position = Vec3(position.x * scale.x, position.y * scale.y, position.z * scale.z);
    }

    const MeshBuildBounds bounds =
        mesh_build::ComputeBounds(positions, input.positiveExtension, input.negativeExtension);
    if (!bounds.boxMin.IsFinite() || !bounds.boxMax.IsFinite()) {
        return Result<bool>::Failure(ErrorCode::CorruptData);
    }

    box = Box<double>(bounds.boxMin, bounds.boxMax);
    return Result<bool>::Success(true);
}

Result<bool> ReadStaticMesh(Allocator& allocator, ObjectRegistry& registry,
                            const ObjectAccessContext& access, ObjectHandle object,
                            Box<double>& box) noexcept {
    auto borrowed = registry.Resolve<StaticMesh>(access, object);
    if (!borrowed) {
        return Result<bool>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<bool>::Failure(value.Error());
    }

    const StaticMesh& mesh = *value.Value();
    Array<LodInput> inputs(allocator);
    // 원본의 상자라 축소와 LOD 그룹의 보정은 상관없다.
    if (auto chosen = SelectLodInputs(mesh, Name(), {}, inputs, nullptr); !chosen) {
        return Result<bool>::Failure(chosen.Error());
    }

    if (inputs.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    SourceBoxInput input;
    input.data = &InputData(mesh, inputs[0]);
    input.buildScale = inputs[0].build.buildScale;
    input.degenerateThreshold = inputs[0].build.removeDegenerates ? MeshPointsSameThreshold : 0.0f;
    input.positiveExtension = mesh.positiveBoundsExtension;
    input.negativeExtension = mesh.negativeBoundsExtension;
    return ReadSourceBox(allocator, registry, access, object, input, box);
}

Result<bool> ReadSkeletalMesh(Allocator& allocator, ObjectRegistry& registry,
                              const ObjectAccessContext& access, ObjectHandle object,
                              Box<double>& box) noexcept {
    auto borrowed = registry.Resolve<SkeletalMesh>(access, object);
    if (!borrowed) {
        return Result<bool>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<bool>::Failure(value.Error());
    }

    const SkeletalMesh& mesh = *value.Value();
    // 쿠킹은 원본 없는 LOD를 빼고 남은 첫 LOD의 상자를 쓴다.
    for (uint32 lod = 0; lod < mesh.sourceLods.Size(); ++lod) {
        const SkeletalLodBuildChoice choice = ChooseSkeletalLodBuild(mesh, lod);
        if (!choice.hasInput) {
            continue;
        }

        // 스킨 메시 빌드는 buildScale을 쓰지 않는다(SkinnedMeshBuilder — 보존 필드).
        SourceBoxInput input;
        input.data = choice.data;
        input.degenerateThreshold =
            choice.settings.removeDegenerates ? choice.settings.thresholdPosition : 0.0f;
        input.positiveExtension = mesh.positiveBoundsExtension;
        input.negativeExtension = mesh.negativeBoundsExtension;
        return ReadSourceBox(allocator, registry, access, object, input, box);
    }

    return Result<bool>::Success(false);
}

} // namespace

const AssetBoundsHook StaticMeshBoundsHook{&ReadStaticMesh};
const AssetBoundsHook SkeletalMeshBoundsHook{&ReadSkeletalMesh};

} // namespace rocks::mesh_source_bounds

namespace rocks {

Result<bool> ReadStaticMeshSourceBounds(Allocator& allocator, ObjectRegistry& registry,
                                        const ObjectAccessContext& access, ObjectHandle mesh,
                                        Box<double>& box) noexcept {
    return mesh_source_bounds::StaticMeshBoundsHook.read(allocator, registry, access, mesh, box);
}

} // namespace rocks

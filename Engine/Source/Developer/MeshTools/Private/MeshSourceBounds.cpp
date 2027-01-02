#include "MeshSourceBounds.h"

#include "MeshAssemblyPlacement.h"
#include "MeshBuildInternal.h"
#include "SkeletalMeshLodChoice.h"
#include "StaticMeshLodInputs.h"

#include <AssetRuntime/Package.generated.h>
#include <Core/Math/MathUtility.h>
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

// 부품과 그것을 놓은 자리다. 부품을 읽는 동안 메시를 빌린 채 두지 않으려고 옮겨 둔다.
struct PlacedMesh {
    ObjectHandle mesh{};
    mesh_cook::MeshPlacement place;
};

// 조립 메시를 이보다 깊이 따라가지 않는다(쿠킹도 거절한다).
constexpr uint32 MaxAssemblyDepth = 16;

Result<bool> ReadStaticMeshBase(Allocator& allocator, ObjectRegistry& registry,
                                const ObjectAccessContext& access, ObjectHandle object,
                                Box<double>& box, Array<PlacedMesh>& placed) noexcept {
    auto borrowed = registry.Resolve<StaticMesh>(access, object);
    if (!borrowed) {
        return Result<bool>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<bool>::Failure(value.Error());
    }

    const StaticMesh& mesh = *value.Value();
    for (const MeshAssemblyAttachment& attachment : mesh.assembly.attachments) {
        // 틀린 붙임은 쿠킹이 알린다.
        const auto part = static_cast<usize>(attachment.part);
        if (attachment.part < 0 || part >= mesh.assembly.parts.Size()) {
            continue;
        }

        const PlacedMesh entry{mesh.assembly.parts[part].staticMesh.Handle(),
                               mesh_cook::PlacementOf(attachment.transform)};
        if (auto pushed = placed.TryPushBack(entry); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }
    }

    Array<LodInput> inputs(allocator);
    // 원본의 상자라 축소와 LOD 그룹의 보정은 상관없다.
    if (auto chosen = SelectLodInputs(mesh, Name(), {}, inputs, nullptr); !chosen) {
        return Result<bool>::Failure(chosen.Error());
    }

    if (inputs.IsEmpty() || inputs[0].empty) {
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

// 스킨 조립 메시의 부품과 자리다. 본에 상대적인 자리는 bind pose로 옮긴다(Docs/Design/Polyte
// 11.6.1절).
Result<void> ListSkeletalParts(Allocator& allocator, const SkeletalMesh& mesh,
                               Array<PlacedMesh>& placed) noexcept {
    if (mesh.assembly.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<Mat4d> bindPoses(allocator);
    if (auto read = mesh_cook::ReadBindPoses(mesh.bones, bindPoses); !read) {
        return read;
    }

    for (const MeshAssemblyAttachment& attachment : mesh.assembly.attachments) {
        // 틀린 붙임은 쿠킹이 알린다.
        const auto number = static_cast<usize>(attachment.part);
        if (attachment.part < 0 || number >= mesh.assembly.parts.Size() ||
            mesh_cook::FindMeshAssemblyBonesProblem(mesh.bones, attachment.bones.View()) !=
                nullptr) {
            continue;
        }

        const MeshAssemblyPart& part = mesh.assembly.parts[number];
        PlacedMesh entry;
        entry.mesh = part.staticMesh.Handle().IsNull() ? part.skeletalMesh.Handle()
                                                       : part.staticMesh.Handle();
        entry.place = mesh_cook::PlacementOf(attachment.transform);
        if (attachment.space == MeshAssemblySpace::BoneRelative) {
            entry.place = mesh_cook::PlaceOnBones(entry.place, mesh.bones, bindPoses.View(),
                                                  attachment.bones.View());
        }

        if (auto pushed = placed.TryPushBack(entry); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<bool> ReadSkeletalMeshBase(Allocator& allocator, ObjectRegistry& registry,
                                  const ObjectAccessContext& access, ObjectHandle object,
                                  Box<double>& box, Array<PlacedMesh>& placed) noexcept {
    auto borrowed = registry.Resolve<SkeletalMesh>(access, object);
    if (!borrowed) {
        return Result<bool>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<bool>::Failure(value.Error());
    }

    const SkeletalMesh& mesh = *value.Value();
    if (auto listed = ListSkeletalParts(allocator, mesh, placed); !listed) {
        return Result<bool>::Failure(listed.Error());
    }

    // 쿠킹은 원본 없는 LOD를 빼고 남은 첫 LOD의 상자를 쓴다.
    for (uint32 lod = 0; lod < mesh.sourceLods.Size(); ++lod) {
        const SkeletalLodBuildChoice choice = ChooseSkeletalLodBuild(mesh, lod);
        if (choice.emptyBase) {
            break;
        }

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

// 바탕의 상자를 box에, 부품과 자리를 placed에 쓴다.
Result<bool> ReadMeshBase(Allocator& allocator, ObjectRegistry& registry,
                          const ObjectAccessContext& access, ObjectHandle object, Box<double>& box,
                          Array<PlacedMesh>& placed) noexcept {
    auto type = registry.AcquireType(access, object);
    if (!type) {
        return Result<bool>::Failure(type.Error());
    }

    return type.Value().Id() == TypeIdOf<SkeletalMesh>()
               ? ReadSkeletalMeshBase(allocator, registry, access, object, box, placed)
               : ReadStaticMeshBase(allocator, registry, access, object, box, placed);
}

// 조립 메시는 바탕과, 놓은 자리마다의 부품 상자를 모두 감싼다(Docs/Design/Polyte 11.7절). 부품
// 패키지는 메시를 열 때 함께 열려 있다.
Result<bool> ReadMeshTree(Allocator& allocator, ObjectRegistry& registry,
                          const ObjectAccessContext& access, ObjectHandle object, uint32 depth,
                          Box<double>& box) noexcept {
    Array<PlacedMesh> placed(allocator);
    auto found = ReadMeshBase(allocator, registry, access, object, box, placed);
    if (!found || placed.IsEmpty()) {
        return found;
    }

    if (depth == MaxAssemblyDepth) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    bool any = found.Value();
    // 부품마다 한 번만 읽는다.
    for (usize first = 0; first < placed.Size(); ++first) {
        const ObjectHandle part = placed[first].mesh;
        bool seen = part.IsNull();
        for (usize before = 0; !seen && before < first; ++before) {
            seen = placed[before].mesh == part;
        }

        if (seen) {
            continue;
        }

        Box<double> partBox;
        auto read = ReadMeshTree(allocator, registry, access, part, depth + 1, partBox);
        if (!read) {
            return read;
        }

        for (usize index = first; read.Value() && index < placed.Size(); ++index) {
            if (placed[index].mesh != part) {
                continue;
            }

            for (uint32 corner = 0; corner < 8; ++corner) {
                const Vec3d point = mesh_cook::PlacePoint(
                    placed[index].place, Vec3d((corner & 1) != 0 ? partBox.max.x : partBox.min.x,
                                               (corner & 2) != 0 ? partBox.max.y : partBox.min.y,
                                               (corner & 4) != 0 ? partBox.max.z : partBox.min.z));
                if (!point.IsFinite()) {
                    return Result<bool>::Failure(ErrorCode::InvalidArgument);
                }

                box = any ? Box<double>(
                                Vec3d(math::Min(box.min.x, point.x), math::Min(box.min.y, point.y),
                                      math::Min(box.min.z, point.z)),
                                Vec3d(math::Max(box.max.x, point.x), math::Max(box.max.y, point.y),
                                      math::Max(box.max.z, point.z)))
                          : Box<double>(point, point);
                any = true;
            }
        }
    }

    return Result<bool>::Success(any);
}

Result<bool> ReadMesh(Allocator& allocator, ObjectRegistry& registry,
                      const ObjectAccessContext& access, ObjectHandle object,
                      Box<double>& box) noexcept {
    return ReadMeshTree(allocator, registry, access, object, 0, box);
}

} // namespace

const AssetBoundsHook StaticMeshBoundsHook{&ReadMesh};
const AssetBoundsHook SkeletalMeshBoundsHook{&ReadMesh};

} // namespace rocks::mesh_source_bounds

namespace rocks {

Result<bool> ReadStaticMeshSourceBounds(Allocator& allocator, ObjectRegistry& registry,
                                        const ObjectAccessContext& access, ObjectHandle mesh,
                                        Box<double>& box) noexcept {
    // hook은 조립 부품 때문에 스킨 메시도 읽으므로 맨 위의 타입은 여기서 본다.
    if (auto borrowed = registry.Resolve<StaticMesh>(access, mesh); !borrowed) {
        return Result<bool>::Failure(borrowed.Error());
    }

    return mesh_source_bounds::StaticMeshBoundsHook.read(allocator, registry, access, mesh, box);
}

} // namespace rocks

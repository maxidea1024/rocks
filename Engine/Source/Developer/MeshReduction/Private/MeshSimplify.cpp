#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <MeshReduction/MeshSimplify.h>
#include <Platform/FloatingPointEnvironment.h>

#include "MeshPartOrder.h"
#include "MeshPartPacking.h"
#include "MeshReductionRuntime.h"

#include <meshoptimizer.h>

namespace rocks {
namespace {

static_assert(MeshSimplifyVertexLocked == meshopt_SimplifyVertex_Lock);
static_assert(MeshSimplifyVertexKeepSeam == meshopt_SimplifyVertex_Protect);

usize AttributeStride(const MeshSimplifyInput& input) noexcept {
    return input.attributeStride != 0 ? input.attributeStride : input.attributeWeights.Size();
}

bool ValidSimplifyInput(const MeshSimplifyInput& input) noexcept {
    const usize vertexCount = input.positions.Size();
    const usize attributeCount = input.attributeWeights.Size();
    const usize stride = AttributeStride(input);
    if (attributeCount > MeshSimplifyMaxAttributes || stride < attributeCount ||
        input.attributes.Size() != vertexCount * stride ||
        (!input.vertexFlags.IsEmpty() && input.vertexFlags.Size() != vertexCount) ||
        !(input.maxError >= 0.0f)) {
        return false;
    }

    for (const float weight : input.attributeWeights) {
        if (!math::IsFinite(weight) || weight < 0.0f) {
            return false;
        }
    }

    for (const float value : input.attributes) {
        if (!math::IsFinite(value)) {
            return false;
        }
    }

    return mesh_reduction::ValidMeshInput(input.positions, input.indices);
}

// 라이브러리가 위치를 나누는 길이다: 상자의 가장 긴 변. 가중치와 오차 단위를 cm로 맞출 때 쓴다.
float LargestExtent(Span<const Vec3> positions) noexcept {
    return positions.IsEmpty() ? 0.0f
                               : meshopt_simplifyScale(mesh_reduction::PositionData(positions),
                                                       positions.Size(), sizeof(Vec3));
}

struct SimplifyJob {
    const MeshSimplifyInput* input = nullptr;
    // 위치가 같은 정점이 함께 가지는 표시다(비어 있으면 표시가 없다).
    Span<uint8> flags;
    // 정점마다 위치가 같은 첫 정점이다(flags와 함께만 쓴다).
    Span<uint32> positionOwner;
    // 줄이기 전의 입력이다(KeepsLargestPart일 때만 차 있다).
    Span<const Vec3> savedPositions;
    Span<const float> savedAttributes;
    Span<uint32> savedIndices;
    MeshSimplifyResult result;
};

// 조각을 없애다 모두 없어졌을 때를 따로 다루는 입력인지다.
bool KeepsLargestPart(const MeshSimplifyInput& input) noexcept {
    return input.keepLargestPart && input.removeSmallParts && input.targetTriangles != 0 &&
           input.mode != MeshSimplifyMode::IgnoreTopology;
}

// 모서리를 접어 줄이는 입력인지다. 이때는 떨어진 조각의 차례와 자리가 결과를 가르지 않게 한다.
// 위상을 보지 않는 축소는 조각을 넘어 정점을 모으므로 조각을 옮길 수 없다.
bool ReducesByEdges(const MeshSimplifyInput& input) noexcept {
    return input.mode != MeshSimplifyMode::IgnoreTopology &&
           static_cast<usize>(input.targetTriangles) * 3 < input.indices.Size();
}

// 위치가 같은 정점은 표시를 함께 가진다. 라이브러리는 한 위치의 정점들이 같은 표시를 갖기를 바란다.
void ShareFlagsByPosition(SimplifyJob& job) noexcept {
    const MeshSimplifyInput& input = *job.input;
    if (job.flags.IsEmpty()) {
        return;
    }

    meshopt_generatePositionRemap(job.positionOwner.Data(),
                                  mesh_reduction::PositionData(input.positions),
                                  input.positions.Size(), sizeof(Vec3));
    for (uint8& flags : job.flags) {
        flags = 0;
    }

    for (usize vertex = 0; vertex < job.flags.Size(); ++vertex) {
        job.flags[job.positionOwner[vertex]] |= input.vertexFlags[vertex];
    }

    for (usize vertex = 0; vertex < job.flags.Size(); ++vertex) {
        job.flags[vertex] = job.flags[job.positionOwner[vertex]];
    }
}

// 모서리를 접어 제자리에서 줄이고 남은 index 수를 준다. error는 cm다.
usize CollapseEdges(const SimplifyJob& job, usize targetIndices, bool removeSmallParts,
                    float& error) noexcept {
    const MeshSimplifyInput& input = *job.input;
    const uint8* const flags = job.flags.IsEmpty() ? nullptr : job.flags.Data();
    const usize attributeCount = input.attributeWeights.Size();
    unsigned int options = meshopt_SimplifyErrorAbsolute | meshopt_SimplifyErrorClamped;
    options |= input.lockBorders ? meshopt_SimplifyLockBorder : 0u;
    options |= input.mode == MeshSimplifyMode::CrossSeams ? meshopt_SimplifyPermissive : 0u;
    options |= removeSmallParts ? meshopt_SimplifyPrune : 0u;
    return meshopt_simplifyWithUpdate(
        input.indices.Data(), input.indices.Size(), &input.positions[0].x, input.positions.Size(),
        sizeof(Vec3), attributeCount != 0 ? input.attributes.Data() : nullptr,
        AttributeStride(input) * sizeof(float), input.attributeWeights.Data(), attributeCount,
        flags, targetIndices, input.maxError, options, &error);
}

// 가장 큰 조각이 남는 만큼만 작은 조각부터 없앤다. 라이브러리의 마지막 정리처럼 한도를 1.5배씩
// 키우되, 모두 없어지는 한도 바로 앞에서 멈춘다.
usize RemovePartsButLargest(const SimplifyJob& job, float extent, usize count, usize targetIndices,
                            float& error) noexcept {
    constexpr float FirstCutoff = 1.0e-4f;
    constexpr float CutoffGrowth = 1.5f;
    const MeshSimplifyInput& input = *job.input;
    const float limit = math::Min(input.maxError / extent, 1.0f);
    for (float cutoff = FirstCutoff; count > targetIndices && cutoff <= limit;
         cutoff *= CutoffGrowth) {
        const usize kept = meshopt_simplifyPrune(job.savedIndices.Data(), input.indices.Data(),
                                                 count, &input.positions[0].x,
                                                 input.positions.Size(), sizeof(Vec3), cutoff);
        if (kept == 0) {
            break;
        }

        if (kept != count) {
            for (usize index = 0; index < kept; ++index) {
                input.indices[index] = job.savedIndices[index];
            }

            count = kept;
            error = math::Max(error, cutoff * extent);
        }
    }

    return count;
}

// 처음 메시로 되돌려 조각을 없애지 않고 접은 뒤, 가장 큰 조각을 남기고 조각을 없앤다.
usize SimplifyKeepingLargestPart(const SimplifyJob& job, float extent, usize targetIndices,
                                 float& error) noexcept {
    const MeshSimplifyInput& input = *job.input;
    for (usize index = 0; index < input.positions.Size(); ++index) {
        input.positions[index] = job.savedPositions[index];
    }

    for (usize index = 0; index < input.attributes.Size(); ++index) {
        input.attributes[index] = job.savedAttributes[index];
    }

    for (usize index = 0; index < input.indices.Size(); ++index) {
        input.indices[index] = job.savedIndices[index];
    }

    const usize count = CollapseEdges(job, targetIndices, false, error);
    return RemovePartsButLargest(job, extent, count, targetIndices, error);
}

void RunSimplify(void* context) noexcept {
    SimplifyJob& job = *static_cast<SimplifyJob*>(context);
    const MeshSimplifyInput& input = *job.input;
    ShareFlagsByPosition(job);
    const float extent = LargestExtent(input.positions);
    const usize targetIndices =
        math::Min(static_cast<usize>(input.targetTriangles) * 3, input.indices.Size());
    if (extent <= 0.0f || targetIndices == input.indices.Size()) {
        job.result.triangleCount = static_cast<uint32>(input.indices.Size() / 3);
        return;
    }

    float error = 0.0f;
    usize count = 0;
    if (input.mode == MeshSimplifyMode::IgnoreTopology) {
        // 이 함수만 상대 오차를 쓴다. 표시는 잠금만 본다.
        for (uint8& value : job.flags) {
            value &= MeshSimplifyVertexLocked;
        }

        const uint8* const flags = job.flags.IsEmpty() ? nullptr : job.flags.Data();
        count =
            meshopt_simplifySloppy(input.indices.Data(), input.indices.Data(), input.indices.Size(),
                                   &input.positions[0].x, input.positions.Size(), sizeof(Vec3),
                                   flags, targetIndices, input.maxError / extent, &error);
        error *= extent;
    } else {
        count = CollapseEdges(job, targetIndices, input.removeSmallParts, error);
        if (count == 0 && !job.savedIndices.IsEmpty()) {
            error = 0.0f;
            count = SimplifyKeepingLargestPart(job, extent, targetIndices, error);
        }
    }

    job.result.triangleCount = static_cast<uint32>(count / 3);
    job.result.error = error;
}

} // namespace

Result<MeshSimplifyResult> SimplifyMesh(const MeshSimplifyInput& input) noexcept {
    if (!ValidSimplifyInput(input)) {
        return Result<MeshSimplifyResult>::Failure(ErrorCode::InvalidArgument);
    }

    mesh_reduction::EnsureMeshOptimizerRuntime();
    Array<uint8> flags(mesh_reduction::ReductionAllocator());
    Array<uint32> owners(mesh_reduction::ReductionAllocator());
    SimplifyJob job;
    job.input = &input;
    if (!input.vertexFlags.IsEmpty()) {
        if (auto sized = flags.TryResize(input.vertexFlags.Size()); !sized) {
            return Result<MeshSimplifyResult>::Failure(sized.Error());
        }

        if (auto sized = owners.TryResize(input.vertexFlags.Size()); !sized) {
            return Result<MeshSimplifyResult>::Failure(sized.Error());
        }

        job.flags = flags.View();
        job.positionOwner = owners.View();
    }

    mesh_reduction::MeshPartOrder parts(mesh_reduction::ReductionAllocator());
    mesh_reduction::MeshPartPacking packing(mesh_reduction::ReductionAllocator());
    if (ReducesByEdges(input)) {
        if (auto shuffled = parts.Shuffle(input.positions, input.indices); !shuffled) {
            return Result<MeshSimplifyResult>::Failure(shuffled.Error());
        }

        if (auto packed = packing.Pack(parts, input.positions); !packed) {
            return Result<MeshSimplifyResult>::Failure(packed.Error());
        }
    }

    Array<Vec3> positions(mesh_reduction::ReductionAllocator());
    Array<float> attributes(mesh_reduction::ReductionAllocator());
    Array<uint32> indices(mesh_reduction::ReductionAllocator());
    if (KeepsLargestPart(input)) {
        if (!positions.TryAppend(input.positions) || !attributes.TryAppend(input.attributes) ||
            !indices.TryAppend(input.indices)) {
            return Result<MeshSimplifyResult>::Failure(ErrorCode::OutOfMemory);
        }

        job.savedPositions = positions.View();
        job.savedAttributes = attributes.View();
        job.savedIndices = indices.View();
    }

    platform::RunWithDeterministicFloatingPoint(&RunSimplify, &job);
    packing.Unpack(input.positions);
    parts.Restore(input.indices.Left(static_cast<usize>(job.result.triangleCount) * 3));
    return Result<MeshSimplifyResult>::Success(job.result);
}

} // namespace rocks

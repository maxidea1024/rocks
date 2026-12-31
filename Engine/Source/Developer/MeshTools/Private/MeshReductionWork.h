#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Mesh/Common/MeshReductionSettings.h>
#include <MeshReduction/MeshSimplify.h>
#include <MeshTools/StaticMeshBuilder.h>

// 정적·스킨 메시 LOD 축소가 함께 쓰는 부분이다(Docs/Design/MeshAnimationAssets 5.7.1·6.8.1절): 빌드
// 결과를 축소기 입력으로 바꾸고, 목표까지 줄이고, 줄인 결과를 다시 빌드 결과로 만든다. 부르는 쪽은
// platform::RunWithDeterministicFloatingPoint 안에서 부른다.
namespace rocks::mesh_reduction {

inline constexpr uint32 NoVertex = MeshNoIndex;

// 축소기 입력을 만드는 방법이다. span은 BuildWorkMesh가 끝날 때까지만 쓴다.
struct WorkOptions {
    // 축마다 이 거리 안에 있는 정점의 위치를 먼저 합친다. 같은 점으로 보는 거리
    // (MeshPointsSameThreshold)보다 작으면 그 거리를 쓴다.
    float weldingThreshold = 0.0f;
    // 섹션마다 하나다. 0이 아니면 그 섹션의 삼각형을 뺀다. 비어 있으면 모두 쓴다.
    Span<const uint8> droppedSections{};
    // 삼각형마다의 묶음 번호다. 한 섹션 안에서도 번호가 다르면 머티리얼 경계처럼 나눈다. 비어
    // 있으면 섹션으로만 나눈다.
    Span<const uint32> triangleGroups{};
    // 정점마다의 번호다. 위치와 속성이 같아도 이 번호가 다르면 따로 둔다. 비어 있으면 보지 않는다.
    Span<const uint32> vertexKeys{};
    // 정점마다 extraValues개씩 더 견주는 속성과 그 가중치다(본 영향).
    Span<const float> extraAttributes{};
    uint32 extraValues = 0;
    float extraWeight = 0.0f;
};

// 축소기에 넣는 메시다. 머티리얼 경계를 지키려고 정점을 부분(섹션, 묶음)마다 따로 둔다.
struct WorkMesh {
    explicit WorkMesh(Allocator& allocator) noexcept
        : positions(allocator), attributes(allocator), flags(allocator), parts(allocator),
          partSections(allocator), sources(allocator), keys(allocator), indices(allocator) {
    }

    uint32 VertexCount() const noexcept {
        return static_cast<uint32>(positions.Size());
    }

    uint32 TriangleCount() const noexcept {
        return static_cast<uint32>(indices.Size() / 3);
    }

    Array<Vec3> positions;
    Array<float> attributes;
    Array<uint8> flags;
    // 정점이 속한 부분과 부분마다의 섹션이다.
    Array<uint32> parts;
    Array<uint32> partSections;
    // 정점마다 속성을 읽어 온 base 정점이다.
    Array<uint32> sources;
    // 정점마다 결과에서 하나가 될 정점들의 대표다. 묶음 경계에서 나눈 사본은 다시 하나가 된다.
    // 묶음이 없으면 자기 번호다.
    Array<uint32> keys;
    Array<uint32> indices;
    // 서로 다른 대표의 수다.
    uint32 distinctVertices = 0;
    uint32 attributeCount = 0;
    // 넓이(cm²)다.
    double area = 0.0;
    float weights[MeshSimplifyMaxAttributes] = {};
};

// 축소 한 번의 결과다(배열은 정점 수가 그대로다 — 쓰이지 않는 정점이 남는다).
struct Attempt {
    explicit Attempt(Allocator& allocator) noexcept
        : positions(allocator), attributes(allocator), indices(allocator) {
    }

    Array<Vec3> positions;
    Array<float> attributes;
    Array<uint32> indices;
    uint32 usedVertices = 0;
    float error = 0.0f;
};

struct Targets {
    uint32 triangles = 0;
    uint32 vertices = 0;
};

// 줄이는 방법이다.
struct SimplifyOptions {
    // 열린 모서리의 정점을 잠근다.
    bool lockBorders = false;
    // 목표에 못 미칠 때 떨어진 작은 조각을 통째로 없앤다. 잠근 정점도 함께 없어지므로, 잠근 정점을
    // 꼭 남기려면 끈다.
    bool removeSmallParts = true;
    // 늦게 없앨 정점의 단계다(작업 정점마다 하나, 0이면 바로 줄인다). 나머지의 오차가 holdError(cm)
    // × 단계에 이를 때까지 잠근다(이때는 작은 조각도 없애지 않는다). 비어 있거나 holdError가 0이면
    // 없다.
    Span<const uint8> heldVertices{};
    float holdError = 0.0f;
};

template <class T>
Result<void> Fill(Array<T>& array, usize count, const T& value) noexcept {
    array.Clear();
    auto items = array.TryAppendUninitialized(count);
    if (!items) {
        return Result<void>::Failure(items.Error());
    }

    for (T& item : items.Value()) {
        item = value;
    }

    return Result<void>::Success();
}

// 정점마다 위치를 빌려 올 정점을 고른다. threshold가 0이면 위치가 같은 첫 정점이고, 아니면 축마다
// threshold 안에 있는 정점 가운데 하나다. 빌려 주는 정점은 자기 번호를 갖는다. 오류: 할당 실패.
Result<void> FindPositionOwners(Span<const Vec3> positions, float threshold,
                                Array<uint32>& owners) noexcept;

// base의 배열 크기·index·위치가 바른지다.
bool ValidBase(const StaticMeshBuildResult& base) noexcept;

// base의 사본을 빈 out에 만든다(경고와 maxDeviation은 옮기지 않는다).
Result<void> CopyBase(const StaticMeshBuildResult& base, StaticMeshBuildResult& out) noexcept;

// base에서 축소기 입력을 만든다: 가까운 위치를 합치고, 퇴화 삼각형을 빼고, 정점을 부분마다 나누고,
// 여러 부분이 쓰는 위치에 경계 표시를 둔다.
Result<void> BuildWorkMesh(const StaticMeshBuildResult& base, const WorkOptions& options,
                           Allocator& scratch, WorkMesh& work) noexcept;

// 줄인 뒤의 수다: 비율을 올림한 값과 maximum 가운데 작은 쪽이고 minimum보다 작지 않다.
uint32 CountTarget(uint32 count, float percent, uint32 maximum, uint32 minimum) noexcept;

// 두 목표를 모두 맞출 때까지 줄인다.
Result<void> SimplifyToTargets(const WorkMesh& work, const Targets& targets,
                               const SimplifyOptions& options, Allocator& scratch,
                               Attempt& best) noexcept;

// 축소 결과를 섹션 차례의 빌드 결과로 만든다. 쓰이지 않는 정점은 뺀다. sources가 있으면 결과
// 정점마다의 base 정점을 쓴다.
Result<void> BuildResult(const StaticMeshBuildResult& base, const WorkMesh& work,
                         const Attempt& reduced, Allocator& scratch, StaticMeshBuildResult& out,
                         Array<uint32>* sources = nullptr) noexcept;

} // namespace rocks::mesh_reduction

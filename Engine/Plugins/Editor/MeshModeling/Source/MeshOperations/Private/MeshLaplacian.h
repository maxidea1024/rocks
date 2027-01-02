#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <DynamicMesh/MeshIndexPair.h>

namespace rocks {

class DynamicMesh;

// 이웃의 무게를 정하는 방법이다(UE ELaplacianWeightScheme 가운데 도구가 쓰는 셋).
enum class MeshLaplacianWeights : uint8 {
    // 모두 1이다. 정점 사이의 간격이 고르게 바뀌고 UV가 늘어난다.
    Uniform,
    // 코탄젠트 무게를 정점의 넓이로 나눈다. 넓이의 비는 0.5–5로 자른다. 삼각형의 모양을 지킨다.
    ClampedCotangent,
    // 각의 절반의 탄젠트를 모서리 길이로 나눈다. 음수가 없다.
    MeanValue,
};

// 경계가 아닌 정점마다 한 줄인 라플라스 행렬이다(UE ConstructLaplacian). 한 줄의 합은 0이다.
// 크기가 다른 메시도 같은 세기로 다듬도록 길이를 Unit으로 나눠 센다.
class MeshLaplacian {
public:
    explicit MeshLaplacian(Allocator& allocator) noexcept
        : vertices_(allocator), rowOf_(allocator), starts_(allocator), columns_(allocator),
          values_(allocator) {
    }

    // 지금의 자리로 만든다. 오류: 할당 실패.
    Result<void> Build(const DynamicMesh& mesh, MeshLaplacianWeights weights) noexcept;

    // 겉넓이를 6으로 나눈 것의 제곱근이다(정육면체면 한 변). 0.01보다 작지 않다.
    double Unit() const noexcept {
        return unit_;
    }

    uint32 RowCount() const noexcept {
        return static_cast<uint32>(vertices_.Size());
    }

    uint32 VertexOf(uint32 row) const noexcept {
        return vertices_[row];
    }

    // 경계의 정점과 빈 번호는 InvalidMeshId다.
    uint32 RowOf(uint32 vertex) const noexcept {
        return rowOf_[vertex];
    }

    // 줄의 정점 번호와 값이다. 첫 칸이 자기 자신이다.
    Span<const uint32> Columns(uint32 row) const noexcept {
        return columns_.View().Slice(starts_[row], starts_[row + 1] - starts_[row]);
    }

    Span<const double> Values(uint32 row) const noexcept {
        return values_.View().Slice(starts_[row], starts_[row + 1] - starts_[row]);
    }

    // row의 줄과 정점별 값의 곱이다.
    Vec3d Apply(uint32 row, Span<const Vec3d> vertexValues) const noexcept;

private:
    double unit_ = 1.0;
    Array<uint32> vertices_;
    Array<uint32> rowOf_;
    Array<uint32> starts_;
    Array<uint32> columns_;
    Array<double> values_;
};

} // namespace rocks

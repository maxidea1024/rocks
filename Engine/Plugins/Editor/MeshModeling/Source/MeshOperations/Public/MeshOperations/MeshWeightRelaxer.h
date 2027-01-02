#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MeshOperations/EditedBoneWeights.h>

namespace rocks {

class DynamicMesh;

// 정점의 가중치를 이웃의 평균 쪽으로 옮긴다(Docs/Design/MeshModeling 6.4절 — UE
// TSmoothBoneWeights). 이웃의 무게는 코탄젠트이고 음수는 0으로 본다.
//
// 사용 예:
//   MeshWeightRelaxer relaxer(allocator);
//   if (auto built = relaxer.Build(mesh); !built) { return built; }
//   ...
//   // vertices[i]의 새 값을 relaxed[i]에 쓴다. 모두 weights의 지금 값에서 센다.
//   if (auto done = relaxer.Relax(vertices, amounts, weights, relaxed); !done) { return done; }
//
// 수명: mesh보다 먼저 부순다. 이웃이 바뀌면 다시 짓는다. 한 번에 한 스레드만 쓴다.
class ROCKS_MESHOPERATIONS_API MeshWeightRelaxer {
public:
    explicit MeshWeightRelaxer(Allocator& allocator) noexcept;

    // mesh의 지금 자리로 이웃의 무게를 센다. 오류: 할당 실패.
    Result<void> Build(const DynamicMesh& mesh) noexcept;

    // vertices[i]를 amounts[i](0–1)만큼 평균 쪽으로 옮긴 값을 out[i]에 쓴다. weights는 정점 번호로
    // 찾는다. 이웃이 없으면 그대로다. 오류: 길이가 다르면 InvalidArgument, 할당 실패.
    Result<void> Relax(Span<const uint32> vertices, Span<const float> amounts,
                       Span<const EditedBoneWeights> weights,
                       Array<EditedBoneWeights>& out) noexcept;

private:
    Result<void> Add(uint32 bone, float weight) noexcept;

    const DynamicMesh* mesh_ = nullptr;
    // 모서리 번호로 찾는다.
    Array<float> edges_;
    Array<EditedBoneWeight> sum_;
};

} // namespace rocks

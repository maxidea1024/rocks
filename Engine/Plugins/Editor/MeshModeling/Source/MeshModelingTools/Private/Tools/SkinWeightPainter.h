#pragma once

#include "SkinWeightStroke.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <DynamicMesh/DynamicMesh.h>
#include <MeshOperations/EditedBoneWeights.h>
#include <MeshOperations/MeshBrushHit.h>
#include <MeshOperations/MeshBrushVertex.h>
#include <MeshOperations/MeshWeightRelaxer.h>

namespace rocks {

class MeshBrushSurface;

} // namespace rocks

namespace rocks::editor {

// 붓으로 고치는 가중치와 그것을 담은 메시다(Docs/Design/MeshModeling 6.4절 — UE
// FSkinToolWeights). 화면과 되돌리기는 모른다. 셸 UI 스레드 전용이다.
//
// 사용 예:
//   painter.BeginStroke({.mode = EditSkinWeightsMode::Add, .radius = 5.0, .bone = 3});
//   (void)painter.Stamp(surface, hit, changed);   // 바뀐 정점의 번호가 changed에 온다
//   ...
//   painter.KeepStroke();                         // 또는 DropStroke로 획 앞의 값으로 돌린다
class SkinWeightPainter {
public:
    explicit SkinWeightPainter(Allocator& allocator) noexcept;

    // original을 베끼고 정점의 가중치를 읽는다. 기본 가중치 층이 없으면 사본에 만든다. original은
    // 이 객체가 쓰이는 동안 바뀌지 않는다. 오류: 할당 실패, 층을 켜는 오류.
    Result<void> Start(const DynamicMesh& original) noexcept;
    // 넘기다 만 메시를 지금 가중치로 다시 만든다. 오류: Start와 같다.
    Result<void> RebuildMesh() noexcept;

    DynamicMesh& Mesh() noexcept {
        return mesh_;
    }
    // 정점 번호로 찾는다.
    Span<const EditedBoneWeights> Weights() const noexcept {
        return weights_.View();
    }
    // 가중치가 원래와 다른 정점이 있는가다.
    bool HasChanges() const noexcept {
        return changedCount_ > 0;
    }

    void BeginStroke(const SkinWeightStroke& stroke) noexcept;
    // 앞서 last에 찍었을 때 position에 또 찍을 것인가다. 쌓는 Relax는 충분히 움직였을 때만이다.
    bool NeedsStampAt(const Vec3d& position, const Optional<Vec3d>& last) const noexcept;
    // hit에 한 번 찍는다. changed는 값이 바뀐 정점이다. 오류: 할당 실패. 실패하면 이번 찍기는
    // 없던 것이다.
    Result<void> Stamp(MeshBrushSurface& surface, const MeshBrushHit& hit,
                       Array<uint32>& changed) noexcept;
    // vertices[i]의 가중치를 weights[i]로 바꾼다. 한 획에서 여러 번 불러도 되돌리는 것은 획 앞의
    // 값이다. changed는 값이 바뀐 정점이다. 오류: 할당 실패. 실패하면 아무것도 바꾸지 않는다.
    Result<void> Change(Span<const uint32> vertices, Span<const EditedBoneWeights> weights,
                        Array<uint32>& changed) noexcept;
    // vertices를 이웃의 평균 쪽으로 amount(0–1)만큼 옮긴 값을 지금 가중치에서 세어 relaxed에 쓴다.
    // 오류: 할당 실패.
    Result<void> RelaxTogether(Span<const uint32> vertices, float amount,
                               Array<EditedBoneWeights>& relaxed) noexcept;
    // 메시에 넣는 값과 가진 본이 획 앞과 같은 정점을 획 앞의 값으로 돌린다.
    void DropRounding() noexcept;
    // 획을 시작할 때의 가중치다. 정점 번호로 찾는다.
    Span<const EditedBoneWeights> StartWeights() const noexcept {
        return start_.View();
    }

    // 이 획이 닿은 정점이다. KeepStroke나 DropStroke까지 유효하다.
    Span<const uint32> StrokeVertices() const noexcept {
        return touched_.View();
    }
    // 이 획이 바꾼 정점과 앞뒤의 가중치를 담는다. 오류: 할당 실패.
    Result<void> CollectStroke(Array<uint32>& vertices, Array<EditedBoneWeights>& before,
                               Array<EditedBoneWeights>& after) const noexcept;
    void KeepStroke() noexcept;
    // 닿은 정점을 획 앞의 값으로 돌린다. 획은 KeepStroke로 끝낸다.
    void RevertStroke() noexcept;

    // vertices[i]의 가중치를 weights[i]로 바꾼다. 획 밖에서 부른다.
    void SetWeights(Span<const uint32> vertices, Span<const EditedBoneWeights> weights) noexcept;

private:
    Result<void> CopyOriginal() noexcept;
    Result<void> Relax() noexcept;
    float PaintedValue(float value, double amount) const noexcept;
    MeshBoneWeights OriginalOf(uint32 vertex) const noexcept;
    void Write(uint32 vertex, const EditedBoneWeights& weights) noexcept;

    const DynamicMesh* original_ = nullptr;
    DynamicMesh mesh_;
    uint32 layer_ = 0;
    uint32 changedCount_ = 0;
    MeshWeightRelaxer relaxer_;
    SkinWeightStroke stroke_{};
    // 정점 번호로 찾는다. start_는 획을 시작할 때의 값이고, 획 밖에서는 weights_와 같다.
    Array<EditedBoneWeights> weights_;
    Array<EditedBoneWeights> start_;
    // 이 획에서 가장 셌던 세기다. 0이면 아직 닿지 않았다.
    Array<float> strongest_;
    Array<uint32> touched_;

    // 찍기 하나 동안 쓰는 자리다.
    Array<MeshBrushVertex> near_;
    Array<uint32> vertices_;
    Array<float> amounts_;
    Array<EditedBoneWeights> made_;
};

} // namespace rocks::editor

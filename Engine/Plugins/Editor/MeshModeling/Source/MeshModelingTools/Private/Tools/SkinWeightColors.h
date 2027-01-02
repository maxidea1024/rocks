#pragma once

#include <Core/Math/Color.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <CurveAssets/ColorCurveSource.h>
#include <MeshModelingTools/Tools/EditSkinWeightsColor.h>

namespace rocks {

class EditedBoneWeights;

} // namespace rocks

namespace rocks::editor {

struct EditSkinWeightsToolSettings;

// 가중치를 정점 색으로 바꾼다(Docs/Design/MeshModeling 6.5절 — UE
// USkinWeightsPaintTool::GetColorOfVertex).
class SkinWeightColors {
public:
    explicit SkinWeightColors(Allocator& allocator) noexcept;

    // 설정과 지금 본을 받는다. 색이 달라지면 참이다. 오류: 할당 실패.
    Result<bool> Update(const EditSkinWeightsToolSettings& settings,
                        const Optional<uint32>& bone) noexcept;
    // 거짓이면 머티리얼 그대로 보인다.
    bool AreShown() const noexcept {
        return mode_ != EditSkinWeightsColor::FullMaterial;
    }
    LinearColor ColorOf(const EditedBoneWeights& weights) const noexcept;

private:
    bool isStarted_ = false;
    EditSkinWeightsColor mode_ = EditSkinWeightsColor::Greyscale;
    Optional<uint32> bone_{};
    ColorCurveSource ramp_;
};

} // namespace rocks::editor

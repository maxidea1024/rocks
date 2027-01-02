#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <MeshModelingTools/Tools/EditSkinWeightsBoneAverage.h>
#include <MeshModelingTools/Tools/EditSkinWeightsCommand.h>
#include <MeshModelingTools/Tools/EditSkinWeightsElement.h>
#include <MeshModelingTools/Tools/EditSkinWeightsSlide.h>
#include <MeshOperations/MeshSelectionAction.h>

namespace rocks {

class String;

} // namespace rocks

namespace rocks::editor {

// 패널이 켜진 Edit Skin Weights 도구를 부르는 자리다(Docs/Design/MeshModeling 7.9절).
// EditSkinWeightsToolSettings::actions가 가리킨다. 도구가 켜질 때 생기고 부서질 때 null이 된다.
//
// 명령은 고른 것이 없거나, 누름이나 다른 끌기가 이어지거나, 도구가 끝나는 중이면 아무 일도 하지
// 않는다. 실패는 도구가 viewport에 알린다. 셸 UI 스레드 전용이다.
//
// 사용 예(끌기 하나가 되돌리기 하나다):
//   if (actions->BeginSlide(EditSkinWeightsSlide::Add)) {
//       actions->Slide(0.1f);
//       actions->Slide(0.2f);   // 시작할 때의 값에서 센다
//       actions->EndSlide();
//   }
class EditSkinWeightsActions {
public:
    // 고른 것, 가중치, 지금 본이 바뀔 때마다 커진다.
    virtual uint64 Revision() const noexcept = 0;
    virtual bool HasSelection() const noexcept = 0;

    virtual void Run(EditSkinWeightsCommand command) noexcept = 0;
    // 누르면 잡히는 것을 바꾼다. converts면 고른 것을 그 종류로 바꾸고, 아니면 푼다.
    virtual void SetElement(EditSkinWeightsElement element, bool converts) noexcept = 0;
    // 창에서 고른 본을 따르는 정점을 고른다. Remove는 모두 골라져 있을 때만 빼고 아니면 더한다.
    virtual void SelectAffected(MeshSelectionAction action) noexcept = 0;

    // 숫자를 끌기 시작한다. Scale이면 bone을, 아니면 지금 본을 고친다. 시작하지 못하면 거짓이고
    // 나머지 둘은 아무 일도 하지 않는다.
    virtual bool BeginSlide(EditSkinWeightsSlide slide, uint32 bone = 0) noexcept = 0;
    // 다음 프레임에 적용한다.
    virtual void Slide(float value) noexcept = 0;
    virtual void EndSlide() noexcept = 0;

    // 고른 정점이 가진 본을 번호 차례로 채운다. 오류: 할당 실패.
    virtual Result<void>
    ReadBoneAverages(Array<EditSkinWeightsBoneAverage>& averages) const noexcept = 0;
    // 오류: 그런 본이 없으면 NotFound, 할당 실패.
    virtual Result<void> ReadBoneName(uint32 bone, String& name) const noexcept = 0;
    // 고른 정점 모두에서 bone의 가중치를 weight로 바꾼다.
    virtual void SetBoneWeight(uint32 bone, float weight) noexcept = 0;
    // 고른 정점에서 bone을 뺀다.
    virtual void PruneBone(uint32 bone) noexcept = 0;
    virtual Optional<uint32> CurrentBone() const noexcept = 0;
    // 창의 지금 본을 바꾼다.
    virtual void SelectBone(uint32 bone) noexcept = 0;

protected:
    ~EditSkinWeightsActions() noexcept = default;
};

} // namespace rocks::editor

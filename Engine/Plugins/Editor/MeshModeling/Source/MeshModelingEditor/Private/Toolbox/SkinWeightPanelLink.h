#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct FieldValue;

} // namespace rocks

namespace rocks::editor {

class EditSkinWeightsActions;
struct EditSkinWeightsToolSettings;
struct SkeletalMeshModelingLink;

// Edit Skin Weights의 패널 조각들이 켜진 도구와 그 설정에 닿는 길이다(Docs/Design/MeshModeling
// 7.9절). 부를 때마다 새로 찾으므로 도구가 끝난 뒤에 불러도 된다. 값으로 복사해 쥔다. UI 스레드
// 전용이다.
//
// 사용 예:
//   if (EditSkinWeightsActions* const actions = link.Actions(); actions != nullptr) {
//       actions->Run(EditSkinWeightsCommand::Relax);
//   }
class SkinWeightPanelLink {
public:
    SkinWeightPanelLink(Allocator& allocator, SharedPtr<SkeletalMeshModelingLink> link) noexcept;
    ~SkinWeightPanelLink() noexcept;
    SkinWeightPanelLink(const SkinWeightPanelLink&) noexcept;

    SkinWeightPanelLink& operator=(const SkinWeightPanelLink&) = delete;

    // 켜진 도구의 설정이다. 도구가 없거나 다른 도구면 null이다.
    EditSkinWeightsToolSettings* Settings() const noexcept;
    // 켜진 도구다. 도구가 없거나 끝나는 중이면 null이다.
    EditSkinWeightsActions* Actions() const noexcept;
    ObjectHandle SettingsHandle() const noexcept;
    SkeletalMeshModelingLink& Link() const noexcept {
        return *link_;
    }

    // 설정을 세부 창에서처럼 고친다. 되돌릴 수 있다. 실패는 로그에 남는다.
    void SetEnum(StringView field, TypeId type, uint64 value) const noexcept;
    void SetNumber(StringView field, double value) const noexcept;
    void SetInteger(StringView field, int64 value) const noexcept;

private:
    void Set(StringView field, const FieldValue& value) const noexcept;

    Allocator& allocator_;
    SharedPtr<SkeletalMeshModelingLink> link_;
};

} // namespace rocks::editor

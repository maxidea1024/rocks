#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector4.h>
#include <Core/Text/Name.h>
#include <EditorMaterial/MaterialFontValue.h>
#include <EditorMaterial/MaterialMaskValue.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/Nodes/Parameters/ParametersNodeEnums.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks::editor {

// 인스턴스 창에서 줄 하나의 값이다(Docs/Design/MaterialEditor 15.5절 — UE UDEditorParameterValue와
// 파생형들). 인스턴스의 override는 배열이라 줄마다의 켜고 끔과 값을 바로 고칠 수 없다. 창이 줄마다
// 이 객체를 만들어 보이고, 고친 값을 인스턴스에 쓴다. 저장하지 않는다.
//
// 줄은 종류에 맞는 값 칸 하나만 보인다. 꺼진 줄의 값은 부모의 값이다.
ROCKS_CLASS()
class MaterialParameterObject final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit MaterialParameterObject(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // 인스턴스가 값을 덮는가다. 이름 앞의 체크다.
    ROCKS_PROPERTY(Edit, Category = "Parameter", InlineToggle) bool isOverridden = false;

    // Scalar. 커브 atlas의 행이면 행 번호이고, 칸은 curve를 보인다.
    ROCKS_PROPERTY(Edit, Category = "Parameter", EnableIf = "isOverridden") float scalar = 0.0f;

    // Static Enum의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter", EnableIf = "isOverridden") int32 number = 0;

    ROCKS_PROPERTY(Edit, Category = "Parameter", EnableIf = "isOverridden") LinearColor color;

    // 채널 마스크로 쓰는 Vector의 채널이다(UE bIsUsedAsChannelMask).
    ROCKS_PROPERTY(Edit, Category = "Parameter", EnableIf = "isOverridden")
    material::ChannelMaskParameterColor channel = material::ChannelMaskParameterColor::Red;

    ROCKS_PROPERTY(Edit, Category = "Parameter", EnableIf = "isOverridden") Vec4d vector;

    // Static Switch·Dynamic Bool의 값과, 사용 대상을 쓰는가다.
    ROCKS_PROPERTY(Edit, Category = "Parameter", EnableIf = "isOverridden") bool toggle = false;

    ROCKS_PROPERTY(Edit, Category = "Parameter", EnableIf = "isOverridden") MaterialMaskValue mask;

    ROCKS_PROPERTY(Edit, Category = "Parameter", EnableIf = "isOverridden")
    material::MaterialAssetReference texture;

    ROCKS_PROPERTY(Edit, Category = "Parameter", EnableIf = "isOverridden")
    material::MaterialAssetReference sparseVolumeTexture;

    ROCKS_PROPERTY(Edit, Category = "Parameter", EnableIf = "isOverridden")
    material::MaterialAssetReference virtualTexture;

    ROCKS_PROPERTY(Edit, Category = "Parameter", EnableIf = "isOverridden") MaterialFontValue font;

    // 커브 atlas의 행으로 쓰는 Scalar의 커브다. 문서에는 행 번호로 저장된다.
    ROCKS_PROPERTY(Edit, Category = "Parameter", EnableIf = "isOverridden")
    material::MaterialAssetReference curve;

    // 사용자 scene texture의 새 이름이다. 비면 원래 이름을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") Name sceneTexture;
};

} // namespace rocks::editor

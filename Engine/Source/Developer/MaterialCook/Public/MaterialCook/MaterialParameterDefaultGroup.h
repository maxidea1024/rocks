#pragma once

#include <Base/Types.h>
#include <MaterialSchema/MaterialParameterType.h>

// 이름 없는 파라미터를 인스턴스 편집기에서 종류로 나누는 묶음이다(Docs/Design/MaterialEditor
// MED105 — UE UDEditorParameterValue::GetDefaultGroupName). 값의 차례가 화면의 차례다(UE처럼 이름
// 순).
namespace rocks {

enum class MaterialParameterDefaultGroup : uint8 {
    DoubleVector,
    Font,
    ParameterCollection,
    Scalar,
    StaticComponentMask,
    StaticEnum,
    // static switch와 dynamic bool이다. UE도 둘이 한 묶음이다.
    StaticSwitch,
    // 텍스처, 텍스처 컬렉션, 가상 텍스처, sparse volume texture다.
    Texture,
    Vector,
};

constexpr MaterialParameterDefaultGroup
DefaultGroupOf(material::MaterialParameterType type) noexcept {
    switch (type) {
    case material::MaterialParameterType::DoubleVector:
        return MaterialParameterDefaultGroup::DoubleVector;
    case material::MaterialParameterType::Font:
        return MaterialParameterDefaultGroup::Font;
    case material::MaterialParameterType::ParameterCollection:
        return MaterialParameterDefaultGroup::ParameterCollection;
    case material::MaterialParameterType::Scalar:
        return MaterialParameterDefaultGroup::Scalar;
    case material::MaterialParameterType::StaticComponentMask:
        return MaterialParameterDefaultGroup::StaticComponentMask;
    case material::MaterialParameterType::StaticEnum:
        return MaterialParameterDefaultGroup::StaticEnum;
    case material::MaterialParameterType::StaticSwitch:
    case material::MaterialParameterType::DynamicBool:
        return MaterialParameterDefaultGroup::StaticSwitch;
    case material::MaterialParameterType::Texture:
    case material::MaterialParameterType::TextureCollection:
    case material::MaterialParameterType::RuntimeVirtualTexture:
    case material::MaterialParameterType::SparseVolumeTexture:
        return MaterialParameterDefaultGroup::Texture;
    case material::MaterialParameterType::Vector:
        return MaterialParameterDefaultGroup::Vector;
    }

    return MaterialParameterDefaultGroup::Scalar;
}

} // namespace rocks

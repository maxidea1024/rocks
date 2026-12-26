#include <MaterialSchema/Nodes/Functions/FunctionInputPinType.h>

// 함수 입력 종류의 핀 타입이다(Docs/Design/MaterialSystem 19.13.3절).
namespace rocks::material {

bool IsKnownFunctionInputType(int64 value) noexcept {
    return value >= static_cast<int64>(FunctionInputType::Scalar) &&
           value <= static_cast<int64>(FunctionInputType::Surface);
}

MaterialPinType FunctionInputPinType(FunctionInputType type) noexcept {
    switch (type) {
    case FunctionInputType::Scalar:
        return MaterialPinType::Float1;
    case FunctionInputType::Vector2:
        return MaterialPinType::Float2;
    case FunctionInputType::Vector3:
        return MaterialPinType::Float3;
    case FunctionInputType::Vector4:
        return MaterialPinType::Float4;
    case FunctionInputType::Texture2D:
        return MaterialPinType::Texture2D;
    case FunctionInputType::TextureCube:
        return MaterialPinType::TextureCube;
    case FunctionInputType::Texture2DArray:
        return MaterialPinType::Texture2DArray;
    case FunctionInputType::Texture3D:
        return MaterialPinType::Texture3D;
    case FunctionInputType::StaticBool:
        return MaterialPinType::StaticBool;
    case FunctionInputType::MaterialAttributes:
        return MaterialPinType::MaterialAttributes;
    case FunctionInputType::TextureExternal:
        return MaterialPinType::TextureExternal;
    case FunctionInputType::Bool:
        return MaterialPinType::Bool;
    case FunctionInputType::Surface:
        return MaterialPinType::Surface;
    }

    return MaterialPinType::Any;
}

Optional<FunctionInputType> FunctionInputTypeForPin(MaterialPinType type) noexcept {
    switch (type) {
    case MaterialPinType::Numeric:
    case MaterialPinType::Float1:
    case MaterialPinType::Int1:
    case MaterialPinType::UInt1:
    case MaterialPinType::Double1:
    case MaterialPinType::StaticInt:
        return FunctionInputType::Scalar;
    case MaterialPinType::Float2:
    case MaterialPinType::Int2:
    case MaterialPinType::UInt2:
    case MaterialPinType::Double2:
        return FunctionInputType::Vector2;
    case MaterialPinType::Float3:
    case MaterialPinType::Int3:
    case MaterialPinType::UInt3:
    case MaterialPinType::Double3:
        return FunctionInputType::Vector3;
    case MaterialPinType::Float4:
    case MaterialPinType::Int4:
    case MaterialPinType::UInt4:
    case MaterialPinType::Double4:
        return FunctionInputType::Vector4;
    case MaterialPinType::Texture2D:
    case MaterialPinType::TextureAny:
        return FunctionInputType::Texture2D;
    case MaterialPinType::Texture2DArray:
        return FunctionInputType::Texture2DArray;
    case MaterialPinType::TextureCube:
        return FunctionInputType::TextureCube;
    case MaterialPinType::Texture3D:
        return FunctionInputType::Texture3D;
    case MaterialPinType::TextureExternal:
        return FunctionInputType::TextureExternal;
    case MaterialPinType::Bool:
        return FunctionInputType::Bool;
    case MaterialPinType::StaticBool:
        return FunctionInputType::StaticBool;
    case MaterialPinType::Surface:
        return FunctionInputType::Surface;
    case MaterialPinType::MaterialAttributes:
        return FunctionInputType::MaterialAttributes;
    default:
        return {};
    }
}

StringView FunctionInputTypeDisplayName(FunctionInputType type) noexcept {
    switch (type) {
    case FunctionInputType::Scalar:
        return "Scalar";
    case FunctionInputType::Vector2:
        return "Vector2";
    case FunctionInputType::Vector3:
        return "Vector3";
    case FunctionInputType::Vector4:
        return "Vector4";
    case FunctionInputType::Texture2D:
        return "Texture2D";
    case FunctionInputType::TextureCube:
        return "TextureCube";
    case FunctionInputType::Texture2DArray:
        return "Texture2DArray";
    case FunctionInputType::Texture3D:
        return "VolumeTexture";
    case FunctionInputType::StaticBool:
        return "StaticBool";
    case FunctionInputType::MaterialAttributes:
        return "MaterialAttributes";
    case FunctionInputType::TextureExternal:
        return "TextureExternal";
    case FunctionInputType::Bool:
        return "Bool";
    case FunctionInputType::Surface:
        return "Surface";
    }

    return "Unknown";
}

} // namespace rocks::material

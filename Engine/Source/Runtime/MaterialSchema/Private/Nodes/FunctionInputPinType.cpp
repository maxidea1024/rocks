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

} // namespace rocks::material

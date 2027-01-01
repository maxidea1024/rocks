#include <Core/Containers/Array.h>
#include <MaterialSchema/MaterialContextValue.h>

#include "IrResultQueries.h"
#include "PixelShapeQueries.h"

// 화소의 모양이 달라지는지 찾기다(Docs/Design/VirtualShadows 9.7절).
namespace rocks::material::detail {

namespace {

// 물체가 가만히 있어도 그림자를 그릴 때마다 달라질 수 있는 문맥 값이다. 입자의 값은 넣지 않는다.
// 입자를 그리는 물체는 머티리얼과 상관없이 늘 다시 그린다. 테이블에 문맥 값을 더하면 여기와
// MaterialPixelShapeTests의 목록 가운데 한쪽에 적는다(시험이 빠진 이름을 찾는다).
constexpr StringView ChangingContextValues[] = {"CameraPosition",
                                                "CameraVector",
                                                "ReflectionVector",
                                                "PixelDepth",
                                                "Time",
                                                "RealTime",
                                                "DeltaTime",
                                                "WorldViewOrigin",
                                                "PreViewTranslation",
                                                "PeriodicWorldOrigin",
                                                "PeriodicWorldOriginPow2",
                                                "TranslatedWorldPosition",
                                                "TranslatedWorldPositionNoShaderOffsets",
                                                "ObjectTranslatedPosition",
                                                "ActorTranslatedPosition",
                                                "CameraViewToTranslatedWorld",
                                                "ViewToTranslatedWorld",
                                                "TranslatedWorldToCameraView",
                                                "TranslatedWorldToView",
                                                "TransformLocalPositionToTranslatedWorld",
                                                "TransformInstancePositionToTranslatedWorld",
                                                "TransformTranslatedWorldPositionToCamera",
                                                "TransformTranslatedWorldVectorToCamera",
                                                "TransformTranslatedWorldPositionToView",
                                                "TransformTranslatedWorldVectorToView",
                                                "TransformTranslatedWorldPositionToLocal",
                                                "TransformTranslatedWorldPositionToInstance",
                                                "TransformCameraPositionToTranslatedWorld",
                                                "TransformCameraVectorToTranslatedWorld",
                                                "TransformViewPositionToTranslatedWorld",
                                                "TransformViewVectorToTranslatedWorld",
                                                "TransformToFirstPerson",
                                                "FirstPersonFieldOfView",
                                                "FirstPersonTanHalfFieldOfView",
                                                "FirstPersonCotanHalfFieldOfView",
                                                "FirstPersonScale",
                                                "IsOrthographic",
                                                "ViewFieldOfView",
                                                "ViewTanHalfFieldOfView",
                                                "ViewCotanHalfFieldOfView",
                                                "NearPlane",
                                                "PreExposure",
                                                "OneOverPreExposure",
                                                "EyeAdaptation",
                                                "EyeAdaptationInverse",
                                                "ResolutionFraction",
                                                "ResolutionFractionInverse",
                                                "DepthOfFieldFunction",
                                                "PostVolumeUserFlags",
                                                "PostProcessVolumeFlagTest",
                                                "XrPassthroughCameraUv0",
                                                "XrPassthroughCameraUv1",
                                                "DistanceCullFade",
                                                "AtmosphericLightVector",
                                                "AtmosphericLightColor",
                                                "LightVector",
                                                "MainDirectionalLightIlluminance",
                                                "MainDirectionalLightDirection",
                                                "SkyAtmosphereAerialPerspective",
                                                "SkyAtmosphereDistantLightScatteredLuminance",
                                                "SkyAtmosphereLightDirection",
                                                "SkyAtmosphereLightDiskLuminance",
                                                "SkyAtmosphereLightIlluminance",
                                                "SkyAtmosphereLightIlluminanceOnGround",
                                                "SkyAtmosphereViewLuminance",
                                                "SkyLightEnvironmentSample",
                                                "SceneDepthAt",
                                                "SceneColorAt",
                                                "SceneDepthWithoutWaterAt",
                                                "SceneTextureLookup",
                                                "DBufferTextureLookup",
                                                "PathTracingBufferTextureLookup",
                                                "SphericalParticleOpacity",
                                                "NeuralTextureOutput",
                                                "NeuralBufferOutput",
                                                "DistanceToNearestSurface",
                                                "DistanceFieldGradient",
                                                "DistanceFieldApproxAo",
                                                "SamplePhysicsVectorField",
                                                "SamplePhysicsScalarField",
                                                "SamplePhysicsIntegerField",
                                                "EvaluatePhysicsVectorField",
                                                "EvaluatePhysicsScalarField",
                                                "EvaluatePhysicsIntegerField",
                                                "SpeedTreeVertexOffset"};

// 그림자를 그리는 동안 참인 문맥 값이다(ShadowPassSwitch 노드의 조건).
constexpr StringView ShadowPassName = "ShadowPass";

StringView ContextValueName(const IrValue& value) noexcept {
    return MaterialContextValues()[static_cast<usize>(value.immediate[0])].name;
}

bool IsShadowPassTest(const IrValue& value) noexcept {
    return value.op == IrOp::Extern && ContextValueName(value) == ShadowPassName;
}

// 값 자체가 달라질 수 있는가다(피연산자는 보지 않는다).
bool IsChangingValue(const IrValue& value) noexcept {
    switch (value.op) {
    case IrOp::Extern:
        return IsChangingContextValue(ContextValueName(value));
    case IrOp::CustomCall:
        // 코드가 View나 Time을 이름으로 읽을 수 있다.
        return true;
    case IrOp::VirtualTextureLoad:
        // 가상 텍스처의 내용은 실행 중에 그리는 것이고, 페이지도 늦게 올라온다.
        return true;
    default:
        return false;
    }
}

} // namespace

bool IsChangingContextValue(StringView name) noexcept {
    for (const StringView changing : ChangingContextValues) {
        if (name == changing) {
            return true;
        }
    }

    return false;
}

Result<bool> PixelShapeChanges(const IrModule& module, bool usesMask,
                               Allocator& allocator) noexcept {
    const Span<const IrValue> values = module.Values();
    Array<bool> reached(allocator);
    if (auto sized = reached.TryResize(values.Size()); !sized) {
        return Result<bool>::Failure(sized.Error());
    }

    const IrResult* const shapes[] = {
        usesMask ? FindIrResult(module, IrEntry::OpacityMask, "OpacityMask") : nullptr,
        FindIrResult(module, IrEntry::PixelDepthOffset, "PixelDepthOffset")};
    for (const IrResult* const shape : shapes) {
        if (shape != nullptr) {
            reached[shape->value] = true;
        }
    }

    // 피연산자의 번호는 늘 그 값보다 작다. 큰 번호부터 내려가면 한 번에 끝난다.
    for (usize index = values.Size(); index > 0; --index) {
        if (!reached[index - 1]) {
            continue;
        }

        const IrValue& value = values[index - 1];
        if (IsChangingValue(value)) {
            return Result<bool>::Success(true);
        }

        const bool chooses = value.op == IrOp::Select || value.op == IrOp::Branch;
        if (chooses && IsShadowPassTest(values[value.operands[0]])) {
            // 피연산자는 조건, 참일 때, 거짓일 때다. 그림자는 참일 때의 값만 쓴다.
            reached[value.operands[1]] = true;
            continue;
        }

        for (uint8 operand = 0; operand < value.operandCount; ++operand) {
            reached[value.operands[operand]] = true;
        }
    }

    return Result<bool>::Success(false);
}

} // namespace rocks::material::detail

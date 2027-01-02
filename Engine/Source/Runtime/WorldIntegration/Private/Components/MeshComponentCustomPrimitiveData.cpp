#include <WorldIntegration/Components/MeshComponent.h>

#include <Core/Math/MathUtility.h>
#include <World/Materials/RenderMaterialScene.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

// 메시 컴포넌트의 custom primitive data다(Docs/Design/Renderer 58.7절): 값만 보내는 길과 파라미터
// 이름으로 넣는 함수.
namespace rocks {

namespace {

// 번호 index부터 넣을 색의 성분이다. 마지막 번호를 넘는 성분은 뺀다.
Span<const float> FittingComponents(uint32 index, const float (&components)[4]) noexcept {
    const usize left =
        PrimitiveComponent::MaxCustomPrimitiveDataFloats -
        math::Min(static_cast<usize>(index), PrimitiveComponent::MaxCustomPrimitiveDataFloats);
    return Span<const float>(components, math::Min(left, static_cast<usize>(4)));
}

} // namespace

void MeshComponent::OnCustomPrimitiveDataChanged() noexcept {
    // 프리미티브가 없으면 만들 때 지금 값을 싣는다.
    if (renderPrimitiveGeneration_ != 0 && HasWorld()) {
        if (auto* scene = GetWorld().GetSubsystem<RenderSceneSubsystem>()) {
            scene->MarkCustomPrimitiveDataDirty(
                RenderPrimitiveId{SlotHandle{renderPrimitiveIndex_, renderPrimitiveGeneration_}});
        }
    }
}

Result<uint32>
MeshComponent::FindCustomPrimitiveDataIndex(Name parameter,
                                            RuntimeMaterialValueKind kind) const noexcept {
    if (!parameter.IsValid() || parameter.IsNone()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    const RenderMaterialScene* scene =
        HasWorld() && IsRegistered() ? GetWorld().GetRenderMaterialScene() : nullptr;
    const usize slots = NumMaterials();
    if (scene == nullptr || slots == 0) {
        return Result<uint32>::Failure(ErrorCode::NotReady);
    }

    for (usize slot = 0; slot < slots; ++slot) {
        const SceneMaterialRef material = RenderMaterial(static_cast<uint32>(slot));
        if (material.IsNull()) {
            continue;
        }

        // 앞 슬롯을 모르면 뒤 슬롯의 번호가 답인지 알 수 없다.
        auto found = scene->FindPrimitiveDataIndex(material, parameter, kind);
        if (found || found.Error() != ErrorCode::NotFound) {
            return found;
        }
    }

    return Result<uint32>::Failure(ErrorCode::NotFound);
}

Result<uint32> MeshComponent::CustomPrimitiveDataIndexForScalar(Name parameter) const noexcept {
    return FindCustomPrimitiveDataIndex(parameter, RuntimeMaterialValueKind::Scalar);
}

Result<uint32> MeshComponent::CustomPrimitiveDataIndexForVector(Name parameter) const noexcept {
    return FindCustomPrimitiveDataIndex(parameter, RuntimeMaterialValueKind::Vector);
}

Result<void> MeshComponent::SetScalarForCustomPrimitiveData(Name parameter, float value) noexcept {
    auto index = CustomPrimitiveDataIndexForScalar(parameter);
    return index ? SetCustomPrimitiveDataFloat(index.Value(), value)
                 : Result<void>::Failure(index.Error());
}

Result<void> MeshComponent::SetVectorForCustomPrimitiveData(Name parameter,
                                                            const LinearColor& value) noexcept {
    auto index = CustomPrimitiveDataIndexForVector(parameter);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const float components[4] = {value.r, value.g, value.b, value.a};
    return SetCustomPrimitiveData(index.Value(), FittingComponents(index.Value(), components));
}

Result<void> MeshComponent::SetScalarForDefaultCustomPrimitiveData(Name parameter,
                                                                   float value) noexcept {
    auto index = CustomPrimitiveDataIndexForScalar(parameter);
    return index ? SetDefaultCustomPrimitiveData(index.Value(), Span<const float>(&value, 1))
                 : Result<void>::Failure(index.Error());
}

Result<void>
MeshComponent::SetVectorForDefaultCustomPrimitiveData(Name parameter,
                                                      const LinearColor& value) noexcept {
    auto index = CustomPrimitiveDataIndexForVector(parameter);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const float components[4] = {value.r, value.g, value.b, value.a};
    return SetDefaultCustomPrimitiveData(index.Value(),
                                         FittingComponents(index.Value(), components));
}

} // namespace rocks

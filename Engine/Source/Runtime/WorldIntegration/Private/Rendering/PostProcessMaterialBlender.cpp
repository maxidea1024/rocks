#include <WorldIntegration/Rendering/PostProcessMaterialBlender.h>

#include <Core/Math/MathUtility.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/MaterialParameterType.h>
#include <MaterialSchema/MaterialPostProcessTraits.h>
#include <MaterialSchema/ParameterKey.h>
#include <RenderData/RenderMaterialDesc.h>

// 가중 후처리 머티리얼 섞기다(Docs/Design/Renderer 51.9.7절 PP6d — UE Material.cpp
// OverrideBlendableSettings, MaterialInstance.cpp CopyScalarAndVectorParameters·
// K2_InterpolateMaterialInstanceParams).
namespace rocks {

namespace {

// 섞는 숫자 값인가다. UE는 DoubleVector를 섞지 않아 기반 값이 남는다 — Rocks는 섞는다(51.9.7절).
bool IsBlendedParameter(material::MaterialParameterType type) noexcept {
    return type == material::MaterialParameterType::Scalar ||
           type == material::MaterialParameterType::Vector ||
           type == material::MaterialParameterType::DoubleVector;
}

Vec4d DefaultsOf(const material::MaterialParameterInfo& parameter) noexcept {
    return Vec4d(parameter.defaults[0], parameter.defaults[1], parameter.defaults[2],
                 parameter.defaults[3]);
}

// 가중치 1이면 정확히 to다.
Vec4d Lerp(const Vec4d& from, const Vec4d& to, float weight) noexcept {
    if (weight >= 1.0f) {
        return to;
    }

    const double amount = weight;
    const double rest = 1.0 - amount;
    return Vec4d(from.x * rest + to.x * amount, from.y * rest + to.y * amount,
                 from.z * rest + to.z * amount, from.w * rest + to.w * amount);
}

// 사용자 장면 텍스처에 쓰는가다(UE GetUserSceneTextureOutput != NAME_None). 이름 바꾸기는 이름을
// None으로 만들지 않으므로 기반의 이름만 본다.
bool WritesUserSceneTexture(const render::RenderMaterialDesc& desc) noexcept {
    return !desc.postProcess->userSceneTexture.IsNone();
}

} // namespace

PostProcessMaterialBlender::PostProcessMaterialBlender(Allocator& allocator) noexcept
    : nodes_(allocator), values_(allocator), list_(allocator) {
}

void PostProcessMaterialBlender::Reset() noexcept {
    nodes_.Clear();
    values_.Clear();
    list_.Clear();
}

Result<void>
PostProcessMaterialBlender::AddFixed(const render::ViewPostMaterial& material) noexcept {
    Node node;
    node.entry = material;
    return nodes_.TryPushBack(node);
}

Result<void> PostProcessMaterialBlender::Add(render::RenderMaterialId material,
                                             const MaterialRenderInfo& info,
                                             float weight) noexcept {
    if (info.desc == nullptr || info.desc->postProcess == nullptr ||
        info.baseValues.Size() != info.desc->parameters.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // NaN도 여기서 빠진다.
    if (!(weight > 0.0f)) {
        return Result<void>::Success();
    }

    const float amount = math::Min(weight, 1.0f);
    const material::MaterialPostProcessTraits& traits = *info.desc->postProcess;
    const bool blendable = traits.blendable && !WritesUserSceneTexture(*info.desc);
    if (blendable) {
        for (Node& node : nodes_) {
            if (node.blendable && node.rootMaterial == info.rootMaterial &&
                node.location == traits.location && node.priority == traits.priority) {
                // 기반 머티리얼 자신은 섞을 값이 없다(중립 상태라는 약속 — UE와 같다).
                return info.isInstance ? Blend(node, info, amount) : Result<void>::Success();
            }
        }
    }

    Node node;
    node.entry.material = material;
    node.rootMaterial = info.rootMaterial;
    node.location = traits.location;
    node.priority = traits.priority;
    node.blendable = blendable;
    node.parameters = info.desc->parameters;
    node.baseValues = info.baseValues;
    const usize valueCount = values_.Size();
    if (info.isInstance && amount < 1.0f) {
        if (auto made = MakeValues(node, true); !made) {
            return made;
        }

        if (auto blended = Blend(node, info, amount); !blended) {
            (void)values_.TryResize(valueCount);
            return blended;
        }
    }

    if (auto pushed = nodes_.TryPushBack(node); !pushed) {
        (void)values_.TryResize(valueCount);
        return pushed;
    }

    return Result<void>::Success();
}

Result<void> PostProcessMaterialBlender::MakeValues(Node& node, bool fromBase) noexcept {
    const usize offset = values_.Size();
    if (auto reserved = values_.TryReserve(offset + node.parameters.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < node.parameters.Size(); ++index) {
        const material::MaterialParameterInfo& parameter = node.parameters[index];
        const bool base = fromBase && IsBlendedParameter(parameter.type);
        (void)values_.TryPushBack(base ? node.baseValues[index] : DefaultsOf(parameter));
    }

    node.values = offset;
    return Result<void>::Success();
}

Result<void> PostProcessMaterialBlender::Blend(Node& node, const MaterialRenderInfo& info,
                                               float weight) noexcept {
    if (node.values == NoValues) {
        if (auto made = MakeValues(node, false); !made) {
            return made;
        }
    }

    // 두 표는 같은 기반이어도 static 변형이 다르면 항목이 다를 수 있다. 둘 다 key 순이라 나란히
    // 훑는다.
    const Span<const material::MaterialParameterInfo> source = info.desc->parameters;
    usize at = 0;
    for (usize index = 0; index < node.parameters.Size(); ++index) {
        const material::MaterialParameterInfo& parameter = node.parameters[index];
        int32 order = 1;
        while (at < source.Size()) {
            order = material::CompareParameterKeys(source[at].key, parameter.key);
            if (order >= 0) {
                break;
            }

            ++at;
        }

        if (!IsBlendedParameter(parameter.type)) {
            continue;
        }

        // source에 없는 파라미터는 기반 값으로 옮겨 간다(UE와 같다).
        const bool found = at < source.Size() && order == 0 && source[at].type == parameter.type;
        Vec4d& value = values_[node.values + index];
        value = Lerp(value, found ? DefaultsOf(source[at]) : node.baseValues[index], weight);
    }

    return Result<void>::Success();
}

Result<Span<const render::ViewPostMaterial>> PostProcessMaterialBlender::Finish() noexcept {
    using ListResult = Result<Span<const render::ViewPostMaterial>>;
    list_.Clear();
    if (auto reserved = list_.TryReserve(nodes_.Size()); !reserved) {
        return ListResult::Failure(reserved.Error());
    }

    for (const Node& node : nodes_) {
        render::ViewPostMaterial entry = node.entry;
        if (node.values != NoValues) {
            entry.parameterValues =
                Span<const Vec4d>(values_.Data() + node.values, node.parameters.Size());
        }

        (void)list_.TryPushBack(entry);
    }

    return ListResult::Success(list_.View());
}

} // namespace rocks

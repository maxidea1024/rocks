#pragma once

#include "RenderSceneTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Text/NamePool.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/MaterialTextureKind.h>
#include <MaterialSchema/MaterialTextureSample.h>
#include <MaterialSchema/MaterialTextureSampleFactor.h>

// 런타임 머티리얼 시험의 부모 머티리얼이다(Docs/Design/Terrain 14.4.1절 TNR1c1): 파라미터 테이블과
// 가짜 자원의 머티리얼 기술.
namespace rocks::test::runtime_material_test_support {

constexpr AssetId ParentAsset{Guid{0x524d504100000000ull, 1}};
constexpr AssetId FirstTexture{Guid{0x524d504100000000ull, 2}};
constexpr AssetId SecondTexture{Guid{0x524d504100000000ull, 3}};

// 부모 파라미터 번호다(parameterId 순).
enum ParentParameter : uint32 {
    WetnessParameter,
    TintParameter,
    OffsetParameter,
    SnowParameter,
    // 2D 텍스처 둘이고 부모 테이블의 같은 칸(0)을 쓴다.
    WeightsParameter,
    DetailParameter,
    // 함수 호출 scope의 Wetness다(키로만 찾는다).
    CallWetnessParameter,
    ParentParameterCount
};

inline constexpr uint32 ParentTextureCount = 1;
inline constexpr SlotHandle ParentTextureSlot{90, 1};
inline constexpr render::RenderTextureExtent ParentTextureExtent{32, 16, 1};
// 렌더 lane 텍스처(지형 weightmap)의 시험 크기다.
inline constexpr render::RenderTextureExtent LaneExtent{128, 64, 1};

// 텍스처 slot 하나를 메시 UV 0 그대로 읽는 표본이다.
inline material::MaterialTextureSample PlainSample(uint32 slot) noexcept {
    material::MaterialTextureSample sample;
    sample.texture = slot;
    sample.kind = material::MaterialTextureSampleKind::Measured;
    sample.slopes[0] = 1.0f;
    sample.slopes[3] = 1.0f;
    return sample;
}

struct ParentMaterial {
    explicit ParentMaterial(Allocator& allocator) noexcept
        : names(allocator), parameters(allocator), artifacts(allocator) {
        using material::MaterialParameterType;
        ready =
            names.Initialize().IsOk() && Add(MaterialParameterType::Scalar, "Wetness") &&
            Add(MaterialParameterType::Vector, "Tint") &&
            Add(MaterialParameterType::DoubleVector, "Offset") &&
            Add(MaterialParameterType::DynamicBool, "Snow") &&
            Add(MaterialParameterType::Texture, "Weights", 0) &&
            Add(MaterialParameterType::Texture, "Detail", 0) &&
            Add(MaterialParameterType::Scalar, "Wetness", material::NoMaterialReference, true) &&
            artifacts.TryEmplaceBack(allocator).IsOk();
        if (!ready) {
            return;
        }

        parameters[WetnessParameter].defaults[0] = 0.25;
        for (const uint32 parameter : {WeightsParameter, DetailParameter}) {
            material::MaterialTextureSlot slot;
            slot.source = material::MaterialTextureSource::Parameter;
            slot.kind = material::MaterialTextureKind::Texture2D;
            slot.parameter = parameter;
            slot.texture = 0;
            const uint32 number = static_cast<uint32>(artifacts[0].textures.Size());
            ready = ready && artifacts[0].textures.TryPushBack(slot).IsOk() &&
                    artifacts[0].textureSamples.TryPushBack(PlainSample(number)).IsOk();
        }
    }

    bool Add(material::MaterialParameterType type, StringView name,
             uint32 texture = material::NoMaterialReference, bool functionScope = false) noexcept {
        Allocator& allocator = parameters.GetAllocator();
        auto interned = names.TryIntern(name);
        if (!interned || !parameters.TryEmplaceBack(allocator)) {
            return false;
        }

        material::MaterialParameterInfo& parameter = parameters.Last();
        parameter.key.parameterId = Guid{0x100 + parameters.Size(), 1};
        parameter.name = interned.Value();
        parameter.type = type;
        parameter.texture = texture;
        if (functionScope) {
            parameter.key.scope.kind = material::ParameterScopeKind::FunctionCall;
            return parameter.key.scope.callPath.TryPushBack(Guid{0x900, 9}).IsOk();
        }

        return true;
    }

    // Wetness와 Tint가 custom primitive data의 번호 scalar와 vector를 읽게 한다.
    void ReadPrimitiveData(int32 scalar, int32 vector) noexcept {
        parameters[WetnessParameter].primitiveDataIndex = scalar;
        parameters[TintParameter].primitiveDataIndex = vector;
    }

    // Weights를 읽는 좌표에 Wetness를 곱한다: 배율이 Wetness의 값이 된다.
    bool TileWeightsByWetness() noexcept {
        material::MaterialArtifact& artifact = artifacts[0];
        material::MaterialTextureSampleFactor factors[2];
        factors[1].row = 1;
        artifact.textureSamples[0].factorCount = 2;
        return artifact.parameters.TryPushBack(WetnessParameter).IsOk() &&
               artifact.textureSampleFactors.TryAppend(factors).IsOk();
    }

    // 이름이 text인 파라미터다.
    RuntimeMaterialParameter Named(StringView text) noexcept {
        auto interned = names.TryIntern(text);
        return RuntimeMaterialParameter(interned ? interned.Value() : Name{});
    }

    // 가짜 자원의 머티리얼 기술을 이 부모로 채운다(자원은 모든 머티리얼에 같은 기술을 준다).
    void Install(render_scene_test_support::FakeResources& resources) noexcept {
        resources.materialDesc.parameters = parameters.View();
        resources.materialDesc.artifacts = artifacts.View();
        resources.materialDesc.referencedTextureCount = ParentTextureCount;
        resources.materialDesc.textures =
            Span<const render::RenderTextureRef>(textures, ParentTextureCount);
        resources.materialDesc.textureExtents =
            Span<const render::RenderTextureExtent>(extents, ParentTextureCount);
    }

    NamePool names;
    Array<material::MaterialParameterInfo> parameters;
    Array<material::MaterialArtifact> artifacts;
    render::RenderTextureRef textures[ParentTextureCount] = {{ParentTextureSlot}};
    render::RenderTextureExtent extents[ParentTextureCount] = {ParentTextureExtent};
    bool ready = false;
};

// 이 id의 머티리얼 추가다(없으면 null).
inline const render::RenderMaterialAdd* FindAdd(const RenderSceneFrame& frame,
                                                render::RenderMaterialId id) noexcept {
    for (const render::RendererFramePacket& packet : frame.packets) {
        for (const render::RenderMaterialAdd& add : packet.changes.materialAdds) {
            if (add.id == id) {
                return &add;
            }
        }
    }

    return nullptr;
}

} // namespace rocks::test::runtime_material_test_support

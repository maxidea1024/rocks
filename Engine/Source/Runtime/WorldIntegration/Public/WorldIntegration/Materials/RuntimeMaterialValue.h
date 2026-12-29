#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <MaterialSchema/MaterialParameterMetadata.h>
#include <MaterialSchema/MaterialParameterType.h>
#include <MaterialSchema/ParameterKey.h>
#include <Object/AssetId.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderMaterialDesc.h>
#include <World/Textures/RenderTargetRef.h>

// 런타임 머티리얼(RuntimeMaterialStore)이 갖는 값이다(Docs/Design/Terrain 14.4.1절 TNR1c1).
namespace rocks {

// 런타임 머티리얼 텍스처 값이다: 텍스처 에셋, 실행 중에 만든 render target, 렌더 lane에 직접 만든
// 텍스처(삽입 텍스처 — 지형 weightmap 등) 가운데 하나, 또는 없음(모두 null — 렌더러의 기본 텍스처).
struct RuntimeMaterialTexture {
    AssetId asset;
    RuntimeRenderTargetId renderTarget;
    render::RenderHandle lane;
    // 삽입 텍스처의 크기다(나머지 둘은 캐시가 알므로 비워 둔다). 머티리얼의 텍스처 크기 노드가
    // 읽는다.
    render::RenderTextureExtent laneExtent;

    RuntimeMaterialTexture() noexcept = default;

    explicit RuntimeMaterialTexture(AssetId value) noexcept : asset(value) {
    }

    explicit RuntimeMaterialTexture(RuntimeRenderTargetId value) noexcept : renderTarget(value) {
    }

    RuntimeMaterialTexture(render::RenderHandle value,
                           const render::RenderTextureExtent& extent) noexcept
        : lane(value), laneExtent(extent) {
    }

    bool IsNull() const noexcept {
        return asset.IsNull() && renderTarget.IsNull() && lane.IsNull();
    }

    // 텍스처 캐시가 아는 텍스처다(삽입 텍스처와 없음이면 null).
    RenderTargetRef Cached() const noexcept {
        return renderTarget.IsNull() ? RenderTargetRef(asset) : RenderTargetRef(renderTarget);
    }

    bool operator==(const RuntimeMaterialTexture&) const noexcept = default;
};

// 값을 바꿀 파라미터를 가리킨다(부르는 동안만 쓴다 — key는 빌린 값). 이름은 전역 scope
// 파라미터만 찾는다(UE SetScalarParameterValue(FName)). 함수 호출·레이어 scope는 키로 찾는다(UE
// FMaterialParameterInfo).
struct RuntimeMaterialParameter {
    Name name;
    const material::ParameterKey* key = nullptr;

    RuntimeMaterialParameter(Name value) noexcept : name(value) {
    }

    RuntimeMaterialParameter(const material::ParameterKey& value) noexcept : key(&value) {
    }
};

// 바꾼 값 하나다. type이 numbers(성분 수만큼)와 texture 가운데 쓰는 칸을 정한다.
struct RuntimeMaterialValue {
    explicit RuntimeMaterialValue(Allocator& allocator) noexcept : key(allocator) {
    }

    // byKey가 참이면 key, 아니면 name이 파라미터다.
    Name name;
    material::ParameterKey key;
    bool byKey = false;
    material::MaterialParameterType type = material::MaterialParameterType::Scalar;
    double numbers[material::MaterialParameterComponents] = {0.0, 0.0, 0.0, 0.0};
    // 가상 텍스처 값(RuntimeVirtualTexture)이면 asset만 쓴다.
    RuntimeMaterialTexture texture;
    // 이 머티리얼 안에서 겹치지 않는 번호다(종류가 바뀌면 새 번호 — 같은 문제를 한 번만 알릴 때
    // 쓴다).
    uint32 serial = 0;
    // 부모에 없거나 종류가 달라도 알리지 않는다(값 하나를 여러 머티리얼에 뿌릴 때 —
    // RuntimeMaterialMissing::Ignore).
    bool optional = false;
};

} // namespace rocks

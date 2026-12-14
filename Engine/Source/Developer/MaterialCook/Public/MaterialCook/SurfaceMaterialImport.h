#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 입력은 factor 또는 sample * factor + bias다. 텍스처는 이 임포트에서 만든 Texture2D 출력이다.
struct SurfaceMaterialInput {
    StringView pin;
    bool vector = false;
    Vec3 factor{1, 1, 1};
    Vec3 bias{};
    ObjectHandle texture{};
    StringView channel = "RGB";
    uint32 uv = 0;
    material::SamplerType sampler = material::SamplerType::Color;
    bool multiplyVertexColor = false;
    // 불투명 BaseColor의 선형 알파를 높이로 사용한다. 이후 같은 UV 채널의 표본에 적용한다.
    float parallaxRatio = 0.0f;
};

// UV0.x가 고정단에서 자유단으로 0~1 증가하는 천의 정점 변형이다.
enum class SurfaceDeformation {
    None,
    WindCloth,
    // UV1은 뿌리에서 잎 끝으로 증가하는 가중치와 위치별 위상이다.
    WindFoliage
};

// 소유 스레드에서 그래프와 텍스처 참조를 같은 트랜잭션에 저장한다. 입력 뷰는 호출 동안 빌린다.
ROCKS_MATERIALCOOK_API Result<ObjectHandle>
ImportSurfaceMaterial(AssetImportContext& context, StringView key,
                      const material::MaterialTraitsDesc& traits,
                      Span<const SurfaceMaterialInput> inputs,
                      SurfaceDeformation deformation = SurfaceDeformation::None) noexcept;

} // namespace rocks

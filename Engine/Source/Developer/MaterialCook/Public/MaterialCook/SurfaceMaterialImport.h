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
};

// 원본 색 텍스처에 두 음영 색을 섞고, 폭과 밝기를 지정한 림을 더하는 툰 재질 입력이다.
struct SurfaceToonSettings {
    Vec3 shadeColor{1, 1, 1};
    Vec3 deepShadeColor{1, 1, 1};
    Vec3 rimColor{};
    Vec3 lightDirection{-1, 0, 0};
    Vec3 bands{0.8f, 0.5f, 0.2f};
    Vec3 rim{0.6f, 0.2f, 0.0f};
};

// 소유 스레드에서 그래프와 텍스처 참조를 같은 트랜잭션에 저장한다. 입력 뷰는 호출 동안 빌린다.
ROCKS_MATERIALCOOK_API Result<ObjectHandle> ImportSurfaceMaterial(
    AssetImportContext& context, StringView key, const material::MaterialTraitsDesc& traits,
    Span<const SurfaceMaterialInput> inputs, const SurfaceToonSettings* toon = nullptr) noexcept;

} // namespace rocks

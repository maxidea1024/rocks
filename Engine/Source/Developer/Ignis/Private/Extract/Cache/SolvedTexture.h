#pragma once

#include "../../Texture/BakeTexture.h"
#include "../../Texture/BakeTextureFailure.h"
#include "../../Texture/BakeTextureSource.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Object/AssetId.h>
#include <World/Lights/LightProfileBrightness.h>

namespace rocks::bake_extract {

// 하늘 cube나 광원의 텍스처 하나를 푼 결과다(BakeExtractCache).
struct SolvedTexture {
    explicit SolvedTexture(Allocator& allocator) noexcept
        : source(allocator), texture(allocator), faces(allocator), dependencies(allocator) {
    }

    SolvedTexture(SolvedTexture&&) noexcept = default;
    SolvedTexture& operator=(SolvedTexture&&) noexcept = default;

    // 풀기를 마쳤다(실패도 결과다). 거짓이면 간직하지 않는다.
    bool isComplete = false;
    // 쓸 수 없는 까닭이다(IGN030 — cause는 원인 진단 코드).
    bake_texture::BakeTextureFailure failure;
    // IES 에셋 밝기다(TextureLightProfile).
    LightProfileBrightness brightness;
    // 검사 결과다(source.cooked면 IGN023).
    bake_texture::BakeTextureSource source;
    // 광원 텍스처의 푼 첫 mip이다. 하늘은 다시 표본한 면만 남긴다.
    bake_texture::BakeTexture texture;
    // 다시 표본한 하늘 면(한 변 resolution)이다.
    Array<LinearColor> faces;
    uint32 resolution = 0;
    // 내용을 읽은 에셋이다.
    Array<AssetId> dependencies;
};

} // namespace rocks::bake_extract

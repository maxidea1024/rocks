#pragma once

#include "../../Material/BakeMaterialValues.h"
#include "../../Texture/BakeTextureSource.h"

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <MaterialCompiler/MaterialIrType.h>
#include <Object/AssetId.h>

namespace rocks::bake_extract {

// 머티리얼이 읽는 텍스처 에셋 하나의 검사다(14.9.4절, BakeExtractCache). slot과 견주는 일은
// 추출마다 한다(ExtractMaterialTextures.cpp).
struct MaterialTextureCheck {
    MaterialTextureCheck(AssetId asset, Allocator& allocator) noexcept
        : texture(asset), source(allocator), dependencies(allocator) {
    }

    MaterialTextureCheck(MaterialTextureCheck&&) noexcept = default;
    MaterialTextureCheck& operator=(MaterialTextureCheck&&) noexcept = default;

    AssetId texture;
    // 검사를 마쳤다(실패도 결과다). 거짓이면 간직하지 않는다.
    bool isComplete = false;
    // 잠깐의 실패라 다음 추출에서 다시 읽는다.
    bool isPassing = false;
    // 에셋을 열지 못했다.
    bool unavailable = false;
    bool renderTarget = false;
    // 클래스가 정하는 종류다. 텍스처 클래스가 아니면 None이다.
    material::IrTextureKind kind = material::IrTextureKind::None;
    // 렌더 타깃이 아닌 텍스처의 검사 결과와 해시다. 추출하는 동안에는 ExtractState로 옮겨 쓴다.
    bake_texture::BakeTextureSource source;
    ContentHash digest{};
    // 이번 추출의 ExtractState::materialTextures 번호다. 처음 쓰는 slot이 매긴다.
    uint32 number = bake_material::NoBakeTextureSource;
    // 내용을 읽은 에셋이다.
    Array<AssetId> dependencies;
};

} // namespace rocks::bake_extract

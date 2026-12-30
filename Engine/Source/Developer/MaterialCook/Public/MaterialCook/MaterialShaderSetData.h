#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

// 셰이더 집합 하나의 컴파일 입력이다(Docs/Design/MaterialSystem 12.8절 MS3d3 9단계·MS3d4 — 셰이더
// 묶음 Record의 원소, MaterialShaderBundle의 원천). shaderSetId = MaterialShaderSetIdOf(source,
// layoutSignature, traits)다.
namespace rocks {

struct MaterialShaderSetData {
    explicit MaterialShaderSetData(Allocator& allocator) noexcept
        : source(allocator), traits(allocator) {
    }

    MaterialShaderSetData(MaterialShaderSetData&&) noexcept = default;
    MaterialShaderSetData& operator=(MaterialShaderSetData&&) noexcept = default;
    MaterialShaderSetData(const MaterialShaderSetData&) = delete;
    MaterialShaderSetData& operator=(const MaterialShaderSetData&) = delete;

    ContentHash shaderSetId{};
    ContentHash layoutSignature{};
    // 생성 원문(/Engine/Generated/Material.rsh 텍스트)이다.
    String source;
    // MaterialShaderTraits 정규 바이트다.
    Array<uint8> traits;
};

} // namespace rocks

#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <MaterialSchema/MaterialQualityLevel.h>

// (셰이더 형식, 품질) → 셰이더 집합 번호다(Docs/Design/MaterialSystem 12.8절 MS3d3 9단계 — 셰이더
// 묶음 Record의 원소, Material::formatArtifacts와 같은 대상 순).
namespace rocks {

struct MaterialShaderBundleEntry {
    explicit MaterialShaderBundleEntry(Allocator& allocator) noexcept : formatId(allocator) {
    }

    MaterialShaderBundleEntry(MaterialShaderBundleEntry&&) noexcept = default;
    MaterialShaderBundleEntry& operator=(MaterialShaderBundleEntry&&) noexcept = default;
    MaterialShaderBundleEntry(const MaterialShaderBundleEntry&) = delete;
    MaterialShaderBundleEntry& operator=(const MaterialShaderBundleEntry&) = delete;

    String formatId;
    material::MaterialQualityLevel quality = material::MaterialQualityLevel::None;
    // MaterialShaderBundleRecord::sets 번호다.
    uint32 set = 0;
};

} // namespace rocks

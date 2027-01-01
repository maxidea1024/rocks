#pragma once

#include <Base/Types.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/DrawItemKey.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/VoxelRowTracker.h>

// 장면 행이 voxel에 남기는 것을 가르는 값이다(Docs/Design/Renderer 36.7.3절). 낱개 행
// (VoxelRowTracker)과 인스턴스 묶음(VoxelGroupTracker)이 같은 규칙을 쓴다.
namespace rocks::render {

// voxel화할 수 있는 상태의 행인가다(종류는 부르는 쪽이 본다).
inline bool HasVoxelizedItems(const RenderScene& scene, uint32 row) noexcept {
    if (!scene.IsRowAlive(row) || !IsVoxelizedFlags(scene.Flags(row))) {
        return false;
    }

    for (const DrawItemKey& item : scene.IndirectDrawItems(row)) {
        if (IsVoxelizedPass(item.pass)) {
            return true;
        }
    }

    return false;
}

struct VoxelRowKeys {
    // voxel화 section 번호이고, materials가 있으면 그리는 머티리얼 배정을 더한 해시(FNV-1a)다.
    uint64 sectionKey = 0;
    // 그 머티리얼들의 revision(장면에서 읽는 컬렉션 값의 번호 포함)과 행의 custom primitive data의
    // 해시다.
    uint64 materialKey = 0;
};

inline VoxelRowKeys MakeVoxelRowKeys(const RenderScene& scene, uint32 row,
                                     const RenderMaterialTable* materials) noexcept {
    constexpr uint64 FnvOffset = 0xCBF2'9CE4'8422'2325ull;
    constexpr uint64 FnvPrime = 0x0000'0100'0000'01B3ull;
    VoxelRowKeys keys{FnvOffset, FnvOffset};
    const auto add = [](uint64& key, uint64 value) noexcept { key = (key ^ value) * FnvPrime; };
    for (const DrawItemKey& item : scene.IndirectDrawItems(row)) {
        if (IsVoxelizedPass(item.pass)) {
            add(keys.sectionKey,
                static_cast<uint64>(item.section) * 2u + static_cast<uint64>(item.pass));
        } else if (materials != nullptr && item.pass == MeshPass::BasePass) {
            add(keys.sectionKey, (static_cast<uint64>(item.material.slot.generation) << 32) |
                                     item.material.slot.index);
            const RenderMaterial* material = materials->Find(item.material);
            add(keys.materialKey, material != nullptr ? scene.ParameterCollections().MixRevision(
                                                            *material, material->revision)
                                                      : 0u);
        }
    }

    if (materials != nullptr) {
        add(keys.materialKey, scene.CustomPrimitiveDataHash(row));
    }

    return keys;
}

} // namespace rocks::render

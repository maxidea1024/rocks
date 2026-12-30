#include "ExtractMeshUse.h"

namespace rocks::bake_extract {

namespace extract_mesh_use {

namespace {

// 메시 에셋의 번호다(처음 만난 순서 — 조립이 정렬한다).
Result<uint32> MeshNumber(ExtractState& state, const AssetId& mesh, bool skyOnly) noexcept {
    if (const uint32* found = state.meshIndex.Find(mesh.value)) {
        return Result<uint32>::Success(*found);
    }

    const auto number = static_cast<uint32>(state.meshes.Size());
    auto added = state.meshes.TryEmplaceBack(state.allocator);
    if (!added) {
        return Result<uint32>::Failure(added.Error());
    }

    added.Value()->asset = mesh;
    added.Value()->skyOnly = skyOnly;
    if (auto inserted = state.meshIndex.Insert(mesh.value, number); !inserted) {
        return Result<uint32>::Failure(inserted.Error());
    }

    return Result<uint32>::Success(number);
}

} // namespace

} // namespace extract_mesh_use

Result<void> AddMeshComponent(ExtractState& state, const AssetId& mesh,
                              MeshComponent&& component) noexcept {
    auto number = extract_mesh_use::MeshNumber(state, mesh, component.skyOnly);
    if (!number) {
        return Result<void>::Failure(number.Error());
    }

    MeshAsset& asset = state.meshes[number.Value()];
    if (component.skyOnly == asset.skyOnly &&
        (!asset.hasUser || LightBakeKeyLess(component.key, asset.firstUserKey))) {
        asset.hasUser = true;
        asset.firstUser = component.component;
        asset.firstUserKey = component.key;
    }

    // 메시 단위 라이트맵 진단의 object는 ISM이 아닌 사용자 가운데 고른다(IG3e1).
    if (!component.instanced && !component.skyOnly &&
        (!asset.hasLightmapUser || LightBakeKeyLess(component.key, asset.firstLightmapUserKey))) {
        asset.hasLightmapUser = true;
        asset.firstLightmapUser = component.component;
        asset.firstLightmapUserKey = component.key;
    }

    component.mesh = number.Value();
    return state.meshComponents.TryPushBack(Move(component));
}

} // namespace rocks::bake_extract

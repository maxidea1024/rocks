#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>
#include <Material/Material.h>
#include <RenderBase/BuiltinResources.h>
#include <RenderBase/RenderHandle.h>

#include "MaterialSceneSparseVolumeCheck.h"

namespace rocks {

class AssetManager;

namespace render {

class ShaderSet;
class SharedConstantSlotTable;

} // namespace render

} // namespace rocks

// 장면 SVT(sparse volume texture 머티리얼 — Docs/Design/MaterialSystem 6.14절 11항)의 실행이다.
// 임포트한 .vdb가 쿠킹·로드·스트리밍을 거쳐 머티리얼 셰이더로 그려지는 길 전체를 본다.
namespace sandbox {

// 장면이 빌려 쓰는 것이다(모두 실행이 끝날 때까지 산다).
struct SparseVolumeSceneContext {
    rocks::graphics::Device& device;
    rocks::Allocator& allocator;
    rocks::render::RenderHandleTable& handles;
    rocks::render::ShaderSet& engineShaders;
    rocks::render::ShaderSet& projectShaders;
    const rocks::render::SharedConstantSlotTable& sharedConstantSlots;
    const rocks::render::BuiltinResources* builtins = nullptr;
    // TestContent 쿠킹을 연 관리자다. 장면이 자기 머티리얼과 SVT를 여기서 읽는다.
    rocks::AssetManager& assets;
    const rocks::Material& engineDefaultMaterial;
    // GPU 완료 뒤 표에서 지울 handle이다(장면이 뒤에 붙인다).
    rocks::Array<rocks::render::RenderHandle>& removals;
    SparseVolumeSceneCheck check = nullptr;
};

// 에셋을 읽고 run 여덟을 그려 대조한다. 이종 볼륨 머티리얼 셰이더가 있는 장치(D3D12)에서만 부른다.
// 실패는 context.check로 알린다. 예:
//   RunSparseVolumeScene(SparseVolumeSceneContext{device, allocator, handles, ...});
void RunSparseVolumeScene(const SparseVolumeSceneContext& context) noexcept;

} // namespace sandbox

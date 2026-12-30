#pragma once

#include <MeshTools/Import/InterchangeMesh.h>
#include <cgltf.h>

namespace rocks::mesh_import::gltf_reader {

// 본을 부모 우선으로 만들고 첫 루트 관절의 부모 노드를 돌려준다(없으면 null). 그 노드의 전역
// 변환은 루트 본의 바인드에 이미 들어 있으며, 호출자가 정점에도 같은 변환을 적용해야 한다.
Result<const cgltf_node*> ReadRig(const cgltf_data& data, const cgltf_skin& skin,
                                  InterchangeMesh& mesh, Array<uint32>& remap) noexcept;
Result<void> ReadAnimations(const cgltf_data& data, const cgltf_node& meshNode,
                            InterchangeMesh& mesh, Span<const uint32> remap) noexcept;
Result<void> RemapSkin(const cgltf_skin& skin, const cgltf_skin& main,
                       Span<const uint32> mainIndices, Array<uint32>& indices) noexcept;
Result<void> ReadWeights(const cgltf_primitive& prim, InterchangeMesh& mesh, uint32 base,
                         Span<const uint32> remap) noexcept;

} // namespace rocks::mesh_import::gltf_reader

#pragma once

#include <MeshTools/Import/InterchangeMesh.h>
#include <cgltf.h>

namespace rocks::mesh_import::gltf_reader {

Result<void> ReadRig(const cgltf_data& data, const cgltf_skin& skin, InterchangeMesh& mesh,
                     Array<uint32>& remap) noexcept;
Result<void> ReadAnimations(const cgltf_data& data, const cgltf_node& meshNode,
                            InterchangeMesh& mesh, Span<const uint32> remap) noexcept;
Result<void> RemapSkin(const cgltf_skin& skin, const cgltf_skin& main,
                       Span<const uint32> mainIndices, Array<uint32>& indices) noexcept;
Result<void> ReadMorphTargets(const cgltf_mesh& source, const cgltf_primitive& primitive,
                              InterchangeMesh& mesh, uint32 base) noexcept;
Result<void> ReadWeights(const cgltf_primitive& prim, InterchangeMesh& mesh, uint32 base,
                         Span<const uint32> remap) noexcept;

} // namespace rocks::mesh_import::gltf_reader

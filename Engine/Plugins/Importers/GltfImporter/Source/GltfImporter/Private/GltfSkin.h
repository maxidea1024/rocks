#pragma once

#include <MeshTools/Import/InterchangeMesh.h>
#include <cgltf.h>

namespace rocks::mesh_import::gltf_reader {

Result<void> ReadRig(const cgltf_data& doc, InterchangeMesh& mesh, Array<uint32>& remap) noexcept;
Result<void> ReadWeights(const cgltf_primitive& prim, InterchangeMesh& mesh, uint32 base,
                         Span<const uint32> remap) noexcept;

} // namespace rocks::mesh_import::gltf_reader

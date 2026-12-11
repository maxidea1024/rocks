#pragma once

#include <MeshTools/Import/InterchangeMesh.h>
#include <cgltf.h>

namespace rocks::mesh_import::gltf_reader {

// 문서가 살아 있는 동안 원본 재질을 보조 에셋으로 만들고 primitive 순서의 그룹 번호를 반환한다.
Result<void> ReadAppearance(const cgltf_data& document, Span<const cgltf_primitive> primitives,
                            Span<const AssetImportSource> sources, InterchangeMesh& mesh,
                            Array<uint32>& groups, usize& external) noexcept;

} // namespace rocks::mesh_import::gltf_reader

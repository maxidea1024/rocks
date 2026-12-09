#include "GltfMeshReader.h"
#include "GltfDocument.h"
#include "GltfSkin.h"
#include "SourceRange.h"
#include <Core/Encoding/Base64.h>
#include <Core/Text/StringBuilder.h>
#include <cgltf.h>

namespace rocks::mesh_import {

namespace gltf_reader {

Result<void> Invalid() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
}

Result<void> Unsupported() noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> LoadBuffer(cgltf_buffer& buffer, usize index, const cgltf_data& documentData,
                        Span<const AssetImportSource> sources, Array<uint8>& storage,
                        usize& external) noexcept {
    if (!buffer.size) {
        return Invalid();
    }

    StringView uri(buffer.uri);
    if (!buffer.uri) {
        if (index || !documentData.bin || documentData.bin_size < buffer.size ||
            documentData.bin_size - buffer.size > 3) {
            return Invalid();
        }

        buffer.data = const_cast<void*>(documentData.bin);
        return Result<void>::Success();
    }

    constexpr StringView prefixes[] = {"data:application/octet-stream;base64,",
                                       "data:application/gltf-buffer;base64,"};
    for (StringView prefix : prefixes) {
        if (!uri.StartsWith(prefix)) {
            continue;
        }

        auto payload = uri.SliceBytes(prefix.ByteCount(), uri.ByteCount() - prefix.ByteCount());
        auto expected = Base64EncodedSize(buffer.size);
        if (!expected || expected.Value() != payload.ByteCount()) {
            return Invalid();
        }

        if (auto resized = storage.TryResize(buffer.size); !resized) {
            return resized;
        }

        auto decoded = TryBase64Decode(payload, storage.View());
        if (!decoded || decoded.Value() != buffer.size) {
            return Invalid();
        }

        buffer.data = storage.Data();
        return Result<void>::Success();
    }

    if (uri.StartsWith("data:")) {
        return Unsupported();
    }

    auto role = TryFormat(storage.GetAllocator(), "buffer:{}", index);
    if (!role) {
        return Result<void>::Failure(role.Error());
    }

    for (const auto& src : sources) {
        if (src.role != role.Value().View()) {
            continue;
        }

        if (src.bytes.Size() != buffer.size) {
            return Invalid();
        }

        if (auto copied = storage.TryAppend(src.bytes); !copied) {
            return copied;
        }

        buffer.data = storage.Data();
        ++external;
        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> CheckLayout(const cgltf_data& documentData) noexcept {
    for (usize i = 0; i < documentData.buffer_views_count; ++i) {
        const auto& v = documentData.buffer_views[i];
        if (v.has_meshopt_compression) {
            return Unsupported();
        }

        if (!v.buffer || !SourceRangeFits(v.offset, 1, 0, v.size, v.buffer->size)) {
            return Invalid();
        }
    }

    for (usize i = 0; i < documentData.accessors_count; ++i) {
        const auto& a = documentData.accessors[i];
        if (a.is_sparse || !a.buffer_view) {
            return Unsupported();
        }

        auto bytes = cgltf_calc_size(a.type, a.component_type);
        auto align = cgltf_component_size(a.component_type);
        if (!a.count || !align || !bytes || a.stride < bytes || a.stride % align ||
            !SourceRangeFits(a.offset, a.count, a.stride, bytes, a.buffer_view->size) ||
            (a.buffer_view->offset + a.offset) % align) {
            return Invalid();
        }
    }

    return Result<void>::Success();
}

Result<void> AppendPrimitive(const cgltf_primitive& primitive, InterchangeMesh& mesh) noexcept {
    if (primitive.type != cgltf_primitive_type_triangles || primitive.targets_count ||
        primitive.has_draco_mesh_compression) {
        return Unsupported();
    }

    const auto* positions = cgltf_find_accessor(&primitive, cgltf_attribute_type_position, 0);
    const auto* uv = cgltf_find_accessor(&primitive, cgltf_attribute_type_texcoord, 0);
    const auto* normal = cgltf_find_accessor(&primitive, cgltf_attribute_type_normal, 0);
    if (!positions || positions->type != cgltf_type_vec3 ||
        positions->component_type != cgltf_component_type_r_32f ||
        (uv && uv->type != cgltf_type_vec2) || (normal && normal->type != cgltf_type_vec3)) {
        return Invalid();
    }

    // 일부 primitive에만 법선이 있으면 빈 코너 법선을 그대로 저장하지 않고 LOD 전체를 계산한다.
    mesh.missingNormals |= normal == nullptr;

    // 파일 속성 중 실제로 저장하는 것만 소비한 것으로 센다.
    usize copiedAttributes =
        1 + static_cast<usize>(uv != nullptr) + static_cast<usize>(normal != nullptr);
    if (mesh.skinned) {
        for (usize index = 0; index < primitive.attributes_count; ++index) {
            const auto type = primitive.attributes[index].type;
            if (type == cgltf_attribute_type_weights || type == cgltf_attribute_type_joints) {
                ++copiedAttributes;
            }
        }
    }

    mesh.discardedAttributes |=
        primitive.material != nullptr || primitive.attributes_count != copiedAttributes;

    auto& source = mesh.source;
    auto channel = [&](StringView name, MeshValueType type) -> Result<uint32> {
        auto id = source.FindAttribute(MeshElement::Corner, name);
        return id == MeshNoAttribute ? source.AddAttribute(MeshElement::Corner, name, type, 1)
                                     : Result<uint32>::Success(id);
    };
    auto tex = uv ? channel(MeshAttributeName::TexCoord, MeshValueType::Vec2)
                  : Result<uint32>::Success(MeshNoAttribute);
    auto normals = normal ? channel(MeshAttributeName::Normal, MeshValueType::Vec3)
                          : Result<uint32>::Success(MeshNoAttribute);
    if (!tex || !normals) {
        return Result<void>::Failure(!tex ? tex.Error() : normals.Error());
    }

    const uint32 base = source.Count(MeshElement::Vertex);
    constexpr float centimetersPerMeter = 100;
    for (usize i = 0; i < positions->count; ++i) {
        float p[3]{};
        if (!cgltf_accessor_read_float(positions, i, p, 3)) {
            return Invalid();
        }

        auto vertex = source.AddVertex(Vec3(-p[2], p[0], p[1]) * centimetersPerMeter);
        if (!vertex) {
            return Result<void>::Failure(vertex.Error());
        }

        auto corner = source.AddCorner(vertex.Value());
        if (!corner) {
            return Result<void>::Failure(corner.Error());
        }

        if (uv) {
            if (!cgltf_accessor_read_float(uv, i, p, 2)) {
                return Invalid();
            }

            source.SetVec2(tex.Value(), 0, corner.Value(), {p[0], p[1]});
        }

        if (normal) {
            if (!cgltf_accessor_read_float(normal, i, p, 3)) {
                return Invalid();
            }

            source.SetVec3(normals.Value(), 0, corner.Value(), {-p[2], p[0], p[1]});
        }
    }

    constexpr usize sides = 3;
    const usize count = primitive.indices ? primitive.indices->count : positions->count;
    if (count % sides) {
        return Invalid();
    }

    for (usize start = 0; start < count; start += sides) {
        uint32 corners[sides]{};
        for (usize i = 0; i < sides; ++i) {
            auto index = primitive.indices ? cgltf_accessor_read_index(primitive.indices, start + i)
                                           : start + i;
            if (index >= positions->count) {
                return Invalid();
            }

            corners[i] = base + static_cast<uint32>(index);
        }

        if (auto tri = mesh.Triangle(corners[0], corners[1], corners[2]); !tri) {
            return tri;
        }
    }

    return Result<void>::Success();
}

} // namespace gltf_reader

Result<void> ReadGltf(Span<const AssetImportSource> sources, InterchangeMesh& mesh) noexcept {
    using namespace gltf_reader;
    if (sources.IsEmpty()) {
        return Invalid();
    }

    auto& allocator = mesh.source.GetAllocator();
    Array<Array<uint8>> storage(allocator);
    GltfDocument document(allocator);
    if (auto read = document.Parse(sources[0].bytes); !read) {
        return read;
    }

    auto& documentData = *document.Data();
    if (StringView(documentData.asset.version) != "2.0" || documentData.extensions_required_count ||
        documentData.meshes_count != 1 || (!mesh.skinned && documentData.skins_count)) {
        return Unsupported();
    }

    if (auto checked = CheckLayout(documentData); !checked) {
        return checked;
    }

    usize external = 0;
    for (usize i = 0; i < documentData.buffers_count; ++i) {
        auto slot = storage.TryEmplaceBack(allocator);
        if (!slot) {
            return Result<void>::Failure(slot.Error());
        }

        if (auto loaded = LoadBuffer(documentData.buffers[i], i, documentData, sources,
                                     *slot.Value(), external);
            !loaded) {
            return loaded;
        }
    }

    if (sources.Size() != external + 1 || cgltf_validate(&documentData) != cgltf_result_success ||
        !documentData.meshes[0].primitives_count) {
        return Invalid();
    }

    Array<uint32> remap(allocator);
    if (mesh.skinned) {
        if (auto rig = ReadRig(documentData, mesh, remap); !rig) {
            return rig;
        }
    }

    mesh.discardedAttributes |= documentData.animations_count != 0;

    for (usize i = 0; i < documentData.meshes[0].primitives_count; ++i) {
        const uint32 base = mesh.source.Count(MeshElement::Vertex);
        if (auto read = AppendPrimitive(documentData.meshes[0].primitives[i], mesh); !read) {
            return read;
        }

        if (mesh.skinned) {
            if (auto weights =
                    ReadWeights(documentData.meshes[0].primitives[i], mesh, base, remap.View());
                !weights) {
                return weights;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::mesh_import

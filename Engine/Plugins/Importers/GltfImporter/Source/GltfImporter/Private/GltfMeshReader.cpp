#include "GltfMeshReader.h"
#include "GltfDocument.h"
#include "GltfAppearance.h"
#include "GltfSkin.h"
#include "SourceRange.h"
#include <Core/Encoding/Base64.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/Name.h>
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

Result<void> AppendPrimitive(const cgltf_primitive& primitive, InterchangeMesh& mesh, uint32 group,
                             uint32 uvChannels) noexcept {
    if (primitive.type != cgltf_primitive_type_triangles ||
        (!mesh.skinned && primitive.targets_count != 0) || primitive.has_draco_mesh_compression) {
        return Unsupported();
    }

    const auto* positions = cgltf_find_accessor(&primitive, cgltf_attribute_type_position, 0);
    const cgltf_accessor* uv[MeshMaxTexCoords]{};
    usize presentUvs = 0;
    for (uint32 channel = 0; channel < uvChannels; ++channel) {
        uv[channel] = cgltf_find_accessor(&primitive, cgltf_attribute_type_texcoord,
                                          static_cast<int>(channel));
        if (uv[channel]) {
            if (uv[channel]->type != cgltf_type_vec2) {
                return Invalid();
            }
            ++presentUvs;
        }
    }

    const auto* normal = cgltf_find_accessor(&primitive, cgltf_attribute_type_normal, 0);
    const auto* tangent = cgltf_find_accessor(&primitive, cgltf_attribute_type_tangent, 0);
    const auto* color = cgltf_find_accessor(&primitive, cgltf_attribute_type_color, 0);
    if ((tangent && tangent->type != cgltf_type_vec4) ||
        (color && color->type != cgltf_type_vec3 && color->type != cgltf_type_vec4)) {
        return Invalid();
    }

    if (!positions || positions->type != cgltf_type_vec3 ||
        positions->component_type != cgltf_component_type_r_32f ||
        (normal && normal->type != cgltf_type_vec3)) {
        return Invalid();
    }

    // 일부 primitive에만 법선이 있으면 빈 코너 법선을 그대로 저장하지 않고 LOD 전체를 계산한다.
    mesh.missingNormals |= normal == nullptr;
    mesh.missingTangents |= tangent == nullptr;

    // 파일 속성 중 실제로 저장하는 것만 소비한 것으로 센다.
    usize copiedAttributes = 1 + presentUvs + static_cast<usize>(normal != nullptr) +
                             static_cast<usize>(tangent != nullptr) +
                             static_cast<usize>(color != nullptr);
    if (mesh.skinned) {
        for (usize index = 0; index < primitive.attributes_count; ++index) {
            const auto type = primitive.attributes[index].type;
            if (type == cgltf_attribute_type_weights || type == cgltf_attribute_type_joints) {
                ++copiedAttributes;
            }
        }
    }

    mesh.discardedAttributes |= primitive.attributes_count != copiedAttributes;

    auto& source = mesh.source;
    auto channel = [&](StringView name, MeshValueType type) -> Result<uint32> {
        auto id = source.FindAttribute(MeshElement::Corner, name);
        return id == MeshNoAttribute ? source.AddAttribute(MeshElement::Corner, name, type, 1)
                                     : Result<uint32>::Success(id);
    };
    const uint32 tex = source.FindAttribute(MeshElement::Corner, MeshAttributeName::TexCoord);
    auto normals = normal ? channel(MeshAttributeName::Normal, MeshValueType::Vec3)
                          : Result<uint32>::Success(MeshNoAttribute);
    if (!normals) {
        return Result<void>::Failure(normals.Error());
    }

    const auto tangentId = tangent ? channel(MeshAttributeName::Tangent, MeshValueType::Vec3)
                                   : Result<uint32>::Success(MeshNoAttribute);
    const auto signId = tangent ? channel(MeshAttributeName::BinormalSign, MeshValueType::Float)
                                : Result<uint32>::Success(MeshNoAttribute);
    if (!tangentId || !signId) {
        return Result<void>::Failure(!tangentId ? tangentId.Error() : signId.Error());
    }

    const auto colorId = source.FindAttribute(MeshElement::Corner, MeshAttributeName::Color);
    const uint32 base = source.Count(MeshElement::Vertex);
    constexpr float centimetersPerMeter = 100;
    for (usize i = 0; i < positions->count; ++i) {
        float p[4]{};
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

        for (uint32 channelIndex = 0; channelIndex < uvChannels; ++channelIndex) {
            if (!uv[channelIndex]) {
                continue;
            }

            if (!cgltf_accessor_read_float(uv[channelIndex], i, p, 2)) {
                return Invalid();
            }

            source.SetVec2(tex, channelIndex, corner.Value(), {p[0], p[1]});
        }

        if (normal) {
            if (!cgltf_accessor_read_float(normal, i, p, 3)) {
                return Invalid();
            }

            source.SetVec3(normals.Value(), 0, corner.Value(), {-p[2], p[0], p[1]});
        }

        if (tangent) {
            if (!cgltf_accessor_read_float(tangent, i, p, 4) || (p[3] != 1 && p[3] != -1)) {
                return Invalid();
            }
            source.SetVec3(tangentId.Value(), 0, corner.Value(), {-p[2], p[0], p[1]});
            source.SetFloat(signId.Value(), 0, corner.Value(), -p[3]);
        }

        if (colorId != MeshNoAttribute) {
            Vec4 value{1, 1, 1, 1};
            if (color) {
                if (!cgltf_accessor_read_float(color, i, p, 4)) {
                    return Invalid();
                }

                value = {p[0], p[1], p[2], color->type == cgltf_type_vec4 ? p[3] : 1.0f};
            }
            source.SetVec4(colorId, 0, corner.Value(), value);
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

        if (auto tri = mesh.Triangle(corners[0], corners[1], corners[2], group); !tri) {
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
        !documentData.meshes_count ||
        (!mesh.skinned && (documentData.meshes_count != 1 || documentData.skins_count))) {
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

    if (cgltf_validate(&documentData) != cgltf_result_success ||
        !documentData.meshes[0].primitives_count) {
        return Invalid();
    }

    Array<cgltf_primitive> primitives(allocator);
    Array<const cgltf_node*> parts(allocator);
    const cgltf_node* mainNode = nullptr;
    if (mesh.skinned) {
        for (const auto& node :
             Span<const cgltf_node>(documentData.nodes, documentData.nodes_count)) {
            if (!node.mesh) {
                continue;
            }

            if (!node.skin || node.mesh->primitives_count == 0) {
                return Unsupported();
            }

            if (mainNode) {
                float a[16], b[16];
                cgltf_node_transform_local(mainNode, a);
                cgltf_node_transform_local(&node, b);
                if (mainNode->parent != node.parent) {
                    return Unsupported();
                }

                for (usize k = 0; k < 16; ++k) {
                    if (a[k] != b[k]) {
                        return Unsupported();
                    }
                }
            }

            if (!mainNode || node.skin->joints_count > mainNode->skin->joints_count) {
                mainNode = &node;
            }

            for (const auto& part :
                 Span<const cgltf_primitive>(node.mesh->primitives, node.mesh->primitives_count)) {
                if (auto push = primitives.TryPushBack(part); !push) {
                    return push;
                }

                if (auto push = parts.TryPushBack(&node); !push) {
                    return push;
                }
            }
        }

        if (!mainNode) {
            return Invalid();
        }
    } else if (auto add = primitives.TryAppend(
                   {documentData.meshes[0].primitives, documentData.meshes[0].primitives_count});
               !add) {
        return add;
    }

    Array<uint32> groups(allocator);
    if (auto read =
            ReadAppearance(documentData, primitives.View(), sources, mesh, groups, external);
        !read) {
        return read;
    }

    if (sources.Size() != external + 1) {
        return Invalid();
    }
    bool hasColor = false;
    uint32 uvChannels = 0;
    for (const auto& primitive : primitives) {
        for (const auto& attribute :
             Span<const cgltf_attribute>(primitive.attributes, primitive.attributes_count)) {
            hasColor |= attribute.type == cgltf_attribute_type_color && attribute.index == 0;
            if (attribute.type == cgltf_attribute_type_texcoord) {
                if (attribute.index < 0 ||
                    static_cast<uint32>(attribute.index) >= MeshMaxTexCoords) {
                    return Unsupported();
                }

                const uint32 width = static_cast<uint32>(attribute.index) + 1;
                if (width > uvChannels) {
                    uvChannels = width;
                }
            }
        }
    }

    if (hasColor) {
        if (auto color = mesh.source.AddAttribute(MeshElement::Corner, MeshAttributeName::Color,
                                                  MeshValueType::Vec4, 1);
            !color) {
            return Result<void>::Failure(color.Error());
        }
    }

    if (uvChannels) {
        auto uv = mesh.source.AddAttribute(MeshElement::Corner, MeshAttributeName::TexCoord,
                                           MeshValueType::Vec2, uvChannels);
        if (!uv) {
            return Result<void>::Failure(uv.Error());
        }
    }

    if (mesh.skinned && mainNode->mesh->primitives[0].targets_count != 0) {
        const auto& sourceMesh = *mainNode->mesh;
        if (sourceMesh.target_names_count != sourceMesh.primitives[0].targets_count) {
            return Unsupported();
        }

        for (usize index = 0; index < sourceMesh.target_names_count; ++index) {
            const StringView name(sourceMesh.target_names[index]);
            if (NameTextEquals(name, {})) {
                return Invalid();
            }

            for (usize previous = 0; previous < index; ++previous) {
                if (NameTextEquals(name, sourceMesh.target_names[previous])) {
                    return Invalid();
                }
            }
        }

        const Span<const float> initialWeights =
            mainNode->weights ? Span<const float>(mainNode->weights, mainNode->weights_count)
                              : Span<const float>(sourceMesh.weights, sourceMesh.weights_count);
        for (const float weight : initialWeights) {
            if (weight != 0.0f) {
                return Unsupported();
            }
        }
    }

    Array<uint32> remap(allocator);
    if (mesh.skinned) {
        if (auto rig = ReadRig(documentData, *mainNode->skin, mesh, remap); !rig) {
            return rig;
        }
    }

    if (mesh.skinned && documentData.animations_count != 0) {
        if (auto animations = ReadAnimations(documentData, *mainNode, mesh, remap.View());
            !animations) {
            return animations;
        }
    } else {
        mesh.discardedAttributes |= documentData.animations_count != 0;
    }

    for (usize i = 0; i < primitives.Size(); ++i) {
        const uint32 base = mesh.source.Count(MeshElement::Vertex);
        if (auto read = AppendPrimitive(primitives[i], mesh, groups[i], uvChannels); !read) {
            return read;
        }

        if (mesh.skinned) {
            if (primitives[i].targets_count != 0) {
                if (parts[i] != mainNode || parts.Size() != mainNode->mesh->primitives_count) {
                    return Unsupported();
                }

                if (auto morphs = ReadMorphTargets(*mainNode->mesh, primitives[i], mesh, base);
                    !morphs) {
                    return morphs;
                }
            }

            Array<uint32> indices(allocator);
            if (auto mapped = RemapSkin(*parts[i]->skin, *mainNode->skin, remap.View(), indices);
                !mapped) {
                return mapped;
            }

            if (auto weights = ReadWeights(primitives[i], mesh, base, indices.View()); !weights) {
                return weights;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::mesh_import

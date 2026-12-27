#include "GltfMeshReader.h"
#include "GltfDocument.h"
#include "GltfAppearance.h"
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

// glTF(오른손, Y 위) 축을 엔진 축으로 옮긴다. InterchangeBasis(false, 1)과 같다.
Vec3 ToEngineAxes(const Vec3d& value) noexcept {
    return Vec3(Vec3d(value.x, value.z, value.y));
}

// 정점에 굽는 노드 변환이다. 항등이면 원본 값을 바꾸지 않는다.
struct BakedTransform {
    Mat4d position = Mat4d::Identity();
    Mat4d direction = Mat4d::Identity();
    bool identity = true;
    bool mirrored = false;

    Result<void> Set(const cgltf_node& node) noexcept {
        float values[16];
        cgltf_node_transform_world(&node, values);
        for (usize i = 0; i < 16; ++i) {
            position.m[i] = values[i];
        }

        identity = position == Mat4d::Identity();
        if (identity) {
            return Result<void>::Success();
        }

        const double determinant = position.Determinant();
        if (determinant == 0) {
            // 배율 0은 올바른 glTF다. UE FMatrix::Inverse처럼 방향은 항등으로 둔다.
            return Result<void>::Success();
        }

        auto inverse = TryInverseBindTransform(position);
        if (!inverse) {
            return Invalid();
        }

        direction = inverse.Value().Transposed();
        mirrored = determinant < 0;
        return Result<void>::Success();
    }

    Vec3d Point(const float (&value)[4]) const noexcept {
        const Vec3d point(value[0], value[1], value[2]);
        return identity ? point : position.TransformPoint(point);
    }

    Vec3d Direction(const float (&value)[4]) const noexcept {
        const Vec3d vector(value[0], value[1], value[2]);
        if (identity) {
            return vector;
        }

        auto unit = direction.TransformVector(vector).TryNormalize();
        return unit ? unit.Value() : vector;
    }
};

// 주 출력은 메시 하나다. 변환이 다른 노드가 더 있으면 첫 노드만 굽고 버린 사실을 남긴다. 장면이
// 참조하지 않는 노드는 UE처럼 인스턴스로 보지 않는다.
Result<void> FindMeshTransform(const cgltf_data& document, InterchangeMesh& mesh,
                               BakedTransform& baked) noexcept {
    Array<bool> sceneNodes(mesh.source.GetAllocator());
    if (auto resized = sceneNodes.TryResize(document.nodes_count); !resized) {
        return resized;
    }

    for (const auto& scene : Span<const cgltf_scene>(document.scenes, document.scenes_count)) {
        for (usize i = 0; i < scene.nodes_count; ++i) {
            sceneNodes[static_cast<usize>(scene.nodes[i] - document.nodes)] = true;
        }
    }

    auto isInScene = [&](const cgltf_node& node) {
        for (auto* current = &node; current; current = current->parent) {
            if (sceneNodes[static_cast<usize>(current - document.nodes)]) {
                return true;
            }
        }

        return false;
    };

    bool found = false;
    for (const auto& node : Span<const cgltf_node>(document.nodes, document.nodes_count)) {
        if (node.mesh != document.meshes || !isInScene(node)) {
            continue;
        }

        BakedTransform candidate;
        if (auto read = candidate.Set(node); !read) {
            return read;
        }

        if (!found) {
            baked = candidate;
            found = true;
        } else if (!(candidate.position == baked.position)) {
            mesh.discardedAttributes = true;
        }
    }

    return Result<void>::Success();
}

// 메시 빌드는 색 스트림을 sRGB로 인코딩한다. 파일의 선형 값이 셰이더에 그대로 도착하도록 미리
// 되돌린다. 스트림이 8비트이므로 같은 정밀도에서 되돌리면 byte가 정확히 보존된다.
Vec4 ToStoredColor(const Vec4& linear) noexcept {
    const auto stored =
        LinearColor::FromSRGB(LinearColor(linear.x, linear.y, linear.z, 1).QuantizeRound());
    return {stored.r, stored.g, stored.b, linear.w};
}

Result<void> AppendPrimitive(const cgltf_primitive& primitive, InterchangeMesh& mesh, uint32 group,
                             uint32 uvChannels, const BakedTransform& baked) noexcept {
    if (primitive.type != cgltf_primitive_type_triangles || primitive.targets_count ||
        primitive.has_draco_mesh_compression) {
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

    // 법선이 없으면 이 primitive만 평면 법선을 만들고 탄젠트는 무시한다(glTF 2.0 규격, UE와 같음).
    const bool flat = normal == nullptr;
    if (flat) {
        tangent = nullptr;
        mesh.generatedNormals = true;
    }

    mesh.missingTangents |= tangent == nullptr;

    // 파일 속성 중 실제로 저장하는 것만 소비한 것으로 센다.
    usize copiedAttributes = 1 + presentUvs + static_cast<usize>(!flat) +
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
    const auto normals = channel(MeshAttributeName::Normal, MeshValueType::Vec3);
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
    const uint32 firstVertex = source.Count(MeshElement::Vertex);
    constexpr double centimetersPerMeter = 100;
    for (usize i = 0; i < positions->count; ++i) {
        float p[4]{};
        if (!cgltf_accessor_read_float(positions, i, p, 3)) {
            return Invalid();
        }

        auto vertex = source.AddVertex(ToEngineAxes(baked.Point(p) * centimetersPerMeter));
        if (!vertex) {
            return Result<void>::Failure(vertex.Error());
        }
    }

    // 원본 정점 i의 속성을 가진 코너를 만든다.
    auto addCorner = [&](usize i) -> Result<uint32> {
        using Out = Result<uint32>;
        auto corner = source.AddCorner(firstVertex + static_cast<uint32>(i));
        if (!corner) {
            return corner;
        }

        float p[4]{};
        for (uint32 channelIndex = 0; channelIndex < uvChannels; ++channelIndex) {
            if (!uv[channelIndex]) {
                continue;
            }

            if (!cgltf_accessor_read_float(uv[channelIndex], i, p, 2)) {
                return Out::Failure(ErrorCode::CorruptData);
            }

            source.SetVec2(tex, channelIndex, corner.Value(), {p[0], p[1]});
        }

        if (!flat) {
            if (!cgltf_accessor_read_float(normal, i, p, 3)) {
                return Out::Failure(ErrorCode::CorruptData);
            }

            source.SetVec3(normals.Value(), 0, corner.Value(), ToEngineAxes(baked.Direction(p)));
        }

        if (tangent) {
            if (!cgltf_accessor_read_float(tangent, i, p, 4) || (p[3] != 1 && p[3] != -1)) {
                return Out::Failure(ErrorCode::CorruptData);
            }

            source.SetVec3(tangentId.Value(), 0, corner.Value(), ToEngineAxes(baked.Direction(p)));
            source.SetFloat(signId.Value(), 0, corner.Value(), baked.mirrored ? -p[3] : p[3]);
        }

        if (colorId != MeshNoAttribute) {
            Vec4 value{1, 1, 1, 1};
            if (color) {
                if (!cgltf_accessor_read_float(color, i, p, 4)) {
                    return Out::Failure(ErrorCode::CorruptData);
                }

                value =
                    ToStoredColor({p[0], p[1], p[2], color->type == cgltf_type_vec4 ? p[3] : 1.0f});
            }

            source.SetVec4(colorId, 0, corner.Value(), value);
        }

        return corner;
    };

    // 법선이 있으면 원본 정점마다 코너 하나를 공유하고, 평면 법선이면 삼각형마다 따로 만든다.
    const uint32 firstCorner = source.Count(MeshElement::Corner);
    if (!flat) {
        for (usize i = 0; i < positions->count; ++i) {
            if (auto corner = addCorner(i); !corner) {
                return Result<void>::Failure(corner.Error());
            }
        }
    }

    constexpr usize sides = 3;
    const usize count = primitive.indices ? primitive.indices->count : positions->count;
    if (count % sides) {
        return Invalid();
    }

    for (usize start = 0; start < count; start += sides) {
        usize indices[sides]{};
        for (usize i = 0; i < sides; ++i) {
            const usize index = primitive.indices
                                    ? cgltf_accessor_read_index(primitive.indices, start + i)
                                    : start + i;
            if (index >= positions->count) {
                return Invalid();
            }

            // 거울 변환은 면을 뒤집으므로 순서를 거꾸로 넣어 앞면을 유지한다.
            indices[baked.mirrored ? sides - 1 - i : i] = index;
        }

        uint32 corners[sides]{};
        for (usize i = 0; i < sides; ++i) {
            if (!flat) {
                corners[i] = firstCorner + static_cast<uint32>(indices[i]);
                continue;
            }

            auto corner = addCorner(indices[i]);
            if (!corner) {
                return Result<void>::Failure(corner.Error());
            }

            corners[i] = corner.Value();
        }

        if (flat) {
            const auto points = source.Positions();
            const Vec3d origin(points[firstVertex + static_cast<uint32>(indices[0])]);
            const Vec3d toSecond =
                Vec3d(points[firstVertex + static_cast<uint32>(indices[1])]) - origin;
            const Vec3d toThird =
                Vec3d(points[firstVertex + static_cast<uint32>(indices[2])]) - origin;
            // 왼손 좌표에서 앞면이 반시계이므로 외적 순서가 반대다. 넓이가 없으면 0으로 둔다.
            const auto unit = Cross(toThird, toSecond).TryNormalize();
            const Vec3 facing = unit ? Vec3(unit.Value()) : Vec3{};
            for (const uint32 corner : corners) {
                source.SetVec3(normals.Value(), 0, corner, facing);
            }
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
    Array<const cgltf_skin*> skins(allocator);
    const cgltf_node* mainNode = nullptr;
    if (mesh.skinned) {
        for (const auto& node :
             Span<const cgltf_node>(documentData.nodes, documentData.nodes_count)) {
            if (!node.mesh) {
                continue;
            }

            if (!node.skin) {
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

                if (auto push = skins.TryPushBack(node.skin); !push) {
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

    // 스킨 메시는 루트 관절의 부모 변환을, 정적 메시는 메시를 참조하는 노드의 변환을 굽는다.
    BakedTransform baked;
    Array<uint32> remap(allocator);
    if (mesh.skinned) {
        auto rig = ReadRig(documentData, *mainNode->skin, mesh, remap);
        if (!rig) {
            return Result<void>::Failure(rig.Error());
        }

        if (const cgltf_node* parent = rig.Value()) {
            if (auto set = baked.Set(*parent); !set) {
                return set;
            }
        }
    } else if (auto found = FindMeshTransform(documentData, mesh, baked); !found) {
        return found;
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
        if (auto read = AppendPrimitive(primitives[i], mesh, groups[i], uvChannels, baked); !read) {
            return read;
        }

        if (mesh.skinned) {
            Array<uint32> indices(allocator);
            if (auto mapped = RemapSkin(*skins[i], *mainNode->skin, remap.View(), indices);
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

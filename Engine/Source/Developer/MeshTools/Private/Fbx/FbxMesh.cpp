#include "FbxImportInternal.h"
#include <Core/Containers/HashMap.h>
#include <Core/Text/StringBuilder.h>
#include "FbxSmoothing.h"

namespace rocks::fbx {

bool IsRenderNode(const ufbx_node& node) noexcept {
    const StringView name = NameOf(node.name);
    return node.mesh && !name.StartsWith("UCX_") && !name.StartsWith("UBX_") &&
           !name.StartsWith("UCP_") && !name.StartsWith("USP_") && !name.StartsWith("SOCKET_") &&
           !name.StartsWith("MCDCX_");
}

namespace mesh_reader {

struct Channels {
    uint32 normal = MeshNoAttribute;
    uint32 color = MeshNoAttribute;
    uint32 uv = MeshNoAttribute;
    uint32 hardness = MeshNoAttribute;
};

Result<void> AddPerimeterEdge(MeshSource& source, HashMap<uint64, uint32>& edges, uint32 a,
                              uint32 b, uint32 hardness, bool hard) noexcept {
    if (a == b) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 key = (static_cast<uint64>(a < b ? a : b) << 32) | (a < b ? b : a);
    if (const auto* edge = edges.Find(key)) {
        if (hard) {
            source.BoolValues(hardness, 0)[*edge] = 1;
        }

        return Result<void>::Success();
    }

    auto added = source.AddEdge(a, b);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    source.BoolValues(hardness, 0)[added.Value()] = hard ? 1 : 0;
    auto inserted = edges.Insert(key, added.Value());
    return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
}

// 첫 색 세트는 렌더러의 Color로 간다. 나머지는 원본 메시에서 세트 번호와 DCC 이름으로
// 조회할 수 있는 코너 속성이다. 다른 인스턴스에서도 같은 채널이면 기존 속성을 공유한다.
Result<void> PrepareExtraColors(MeshSource& source, const ufbx_mesh& mesh,
                                Array<uint32>& attributes) noexcept {
    for (usize index = 1; index < mesh.color_sets.count; ++index) {
        const auto& set = mesh.color_sets[index];
        auto label =
            TryFormat(source.GetAllocator(), "Fbx.ColorSet.{}.{}", set.index, NameOf(set.name));
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        uint32 attribute = source.FindAttribute(MeshElement::Corner, label.Value().View());
        if (attribute == MeshNoAttribute) {
            auto added = source.AddAttribute(MeshElement::Corner, label.Value().View(),
                                             MeshValueType::Vec4, 1);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            attribute = added.Value();
        }

        if (auto saved = attributes.TryPushBack(attribute); !saved) {
            return saved;
        }
    }

    return Result<void>::Success();
}

void ReadCorner(MeshSource& source, const Channels& channels, Span<const uint32> extraColors,
                const ufbx_mesh& mesh, const ufbx_matrix& normalMatrix, uint32 index,
                uint32 corner) noexcept {
    auto normal = ufbx_get_vertex_vec3(&mesh.vertex_normal, index);
    normal = ufbx_vec3_normalize(ufbx_transform_direction(&normalMatrix, normal));
    source.SetVec3(channels.normal, 0, corner, Vector(normal));

    for (uint32 channel = 0; channel < mesh.uv_sets.count; ++channel) {
        const auto uv = ufbx_get_vertex_vec2(&mesh.uv_sets[channel].vertex_uv, index);
        source.SetVec2(channels.uv, channel, corner,
                       {static_cast<float>(uv.x), static_cast<float>(1.0 - uv.y)});
    }

    if (mesh.vertex_color.exists) {
        const auto color = ufbx_get_vertex_vec4(&mesh.vertex_color, index);
        source.SetVec4(channels.color, 0, corner,
                       {static_cast<float>(color.x), static_cast<float>(color.y),
                        static_cast<float>(color.z), static_cast<float>(color.w)});
    } else if (channels.color != MeshNoAttribute) {
        // 색이 있는 메시와 함께 병합될 때도 무색 정점은 흰색(곱셈 항등원)을 유지한다.
        source.SetVec4(channels.color, 0, corner, {1, 1, 1, 1});
    }

    for (usize set = 0; set < extraColors.Size(); ++set) {
        const auto value = ufbx_get_vertex_vec4(&mesh.color_sets[set + 1].vertex_color, index);
        source.SetVec4(extraColors[set], 0, corner,
                       {static_cast<float>(value.x), static_cast<float>(value.y),
                        static_cast<float>(value.z), static_cast<float>(value.w)});
    }
}

Result<void> AppendGeometry(AssetImportContext& ctx, const ufbx_node& node,
                            const ufbx_matrix& matrix, const Channels& channels,
                            Geometry& out) noexcept {
    auto& source = out.source;
    const auto& mesh = *node.mesh;
    const double determinant = ufbx_matrix_determinant(&matrix);
    if (!math::IsFinite(determinant) || determinant == 0 || !mesh.vertex_normal.exists) {
        return Invalid(ctx, node.typed_id);
    }

    const ufbx_matrix normalMatrix = ufbx_matrix_for_normals(&matrix);
    Array<uint32> extraColors(source.GetAllocator());
    if (auto prepared = PrepareExtraColors(source, mesh, extraColors); !prepared) {
        return prepared;
    }

    const uint32 base = source.Count(MeshElement::Vertex);
    for (auto position : mesh.vertices) {
        auto vertex = source.AddVertex(Vector(ufbx_transform_position(&matrix, position)));
        if (!vertex) {
            return Result<void>::Failure(vertex.Error());
        }
    }

    FbxSmoothing smoothing(source.GetAllocator());
    if (auto built = smoothing.Build(mesh); !built) {
        return built;
    }

    // 다각형 둘레와 삼각분할은 같은 코너 번호를 공유한다. 미러 인스턴스만 순서를 뒤집는다.
    HashMap<uint64, uint32> edges(source.GetAllocator());
    Array<uint32> perimeter(source.GetAllocator());
    Array<uint32> triangles(source.GetAllocator());
    for (usize faceIndex = 0; faceIndex < mesh.faces.count; ++faceIndex) {
        const auto face = mesh.faces[faceIndex];
        if (face.num_indices < MeshMinPolygonCorners ||
            (mesh.face_hole.count && mesh.face_hole[faceIndex])) {
            continue;
        }

        if (auto resized = perimeter.TryResize(face.num_indices); !resized) {
            return resized;
        }

        const uint32 cornerBase = source.Count(MeshElement::Corner);
        for (uint32 i = 0; i < face.num_indices; ++i) {
            const uint32 index = face.index_begin + i;
            const uint32 vertex = base + mesh.vertex_indices[index];
            auto corner = source.AddCorner(vertex);
            if (!corner) {
                return Result<void>::Failure(corner.Error());
            }

            perimeter[determinant < 0 ? face.num_indices - i - 1 : i] = corner.Value();
            ReadCorner(source, channels, extraColors.View(), mesh, normalMatrix, index,
                       corner.Value());
            const uint32 next = face.index_begin + ((i + 1) % face.num_indices);
            if (auto edge =
                    AddPerimeterEdge(source, edges, vertex, base + mesh.vertex_indices[next],
                                     channels.hardness, smoothing.IsHard(index));
                !edge) {
                return edge;
            }
        }

        const uint32 material = mesh.face_material.count ? mesh.face_material[faceIndex] : 0;
        if (node.materials.count && material >= node.materials.count) {
            return Invalid(ctx, faceIndex);
        }

        const auto* faceMaterial = node.materials.count ? node.materials[material] : nullptr;
        const usize materialIndex =
            faceMaterial ? faceMaterial->typed_id : out.materialGroups.Size() - 1;
        auto polygon = source.AddPolygon(perimeter.View(), out.materialGroups[materialIndex]);
        if (!polygon) {
            return Result<void>::Failure(polygon.Error());
        }

        const usize required = static_cast<usize>(face.num_indices - 2) * 3;
        if (auto resized = triangles.TryResize(required); !resized) {
            return resized;
        }

        const uint32 count = ufbx_triangulate_face(triangles.Data(), required, &mesh, face);
        if (count != face.num_indices - 2) {
            return Invalid(ctx, faceIndex);
        }

        for (usize i = 0; i < required; i += 3) {
            const uint32 a = cornerBase + (triangles[i] - face.index_begin);
            const uint32 b = cornerBase + (triangles[i + 1] - face.index_begin);
            const uint32 c = cornerBase + (triangles[i + 2] - face.index_begin);
            auto tri = source.AddTriangle(a, determinant < 0 ? c : b, determinant < 0 ? b : c,
                                          polygon.Value());
            if (!tri) {
                return Result<void>::Failure(tri.Error());
            }
        }
    }

    return Result<void>::Success();
}
} // namespace mesh_reader

Result<void> ReadMesh(AssetImportContext& ctx, const ufbx_scene& scene, bool skinned,
                      Geometry& out) noexcept {
    using namespace mesh_reader;
    usize uvCount = 0;
    bool hasColor = false;
    usize meshes = 0;
    for (const auto* node : scene.nodes) {
        if (!IsRenderNode(*node)) {
            continue;
        }

        const auto& mesh = *node->mesh;
        ++meshes;
        for (const auto& uvSet : mesh.uv_sets) {
            if (!uvSet.vertex_uv.exists) {
                return Invalid(ctx, node->typed_id);
            }
        }

        if ((mesh.skin_deformers.count != 0) != skinned || mesh.skin_deformers.count > 1 ||
            mesh.blend_deformers.count || mesh.cache_deformers.count ||
            mesh.uv_sets.count > MeshMaxTexCoords || scene.lod_groups.count ||
            (skinned && mesh.instances.count > 1)) {
            return ctx.Fail(AssetDiagnosticCode::UnsupportedSourceLayout, ErrorCode::Unsupported,
                            node->typed_id);
        }

        if (mesh.uv_sets.count > uvCount) {
            uvCount = mesh.uv_sets.count;
        }

        hasColor |= mesh.vertex_color.exists;
    }

    if (!meshes) {
        return Invalid(ctx);
    }

    Array<int32> nodeToBone(out.source.GetAllocator());
    uint32 weights = MeshNoAttribute;
    if (skinned) {
        if (auto rig = ReadSkeleton(ctx, scene, out, nodeToBone); !rig) {
            return rig;
        }

        auto attribute = out.source.AddAttribute(
            MeshElement::Vertex, MeshAttributeName::SkinWeights, MeshValueType::BoneInfluences, 1);
        if (!attribute) {
            return Result<void>::Failure(attribute.Error());
        }

        weights = attribute.Value();
    }

    Channels channels;
    auto& source = out.source;
    auto normal =
        source.AddAttribute(MeshElement::Corner, MeshAttributeName::Normal, MeshValueType::Vec3, 1);
    if (!normal) {
        return Result<void>::Failure(normal.Error());
    }

    channels.normal = normal.Value();
    auto slot = source.AddAttribute(MeshElement::PolygonGroup, MeshAttributeName::MaterialSlotName,
                                    MeshValueType::Name, 1);
    if (!slot) {
        return Result<void>::Failure(slot.Error());
    }

    if (auto materials = PrepareMaterials(ctx, scene, out, slot.Value()); !materials) {
        return materials;
    }

    auto hardness =
        source.AddAttribute(MeshElement::Edge, MeshAttributeName::IsHard, MeshValueType::Bool, 1);
    if (!hardness) {
        return Result<void>::Failure(hardness.Error());
    }

    channels.hardness = hardness.Value();

    if (uvCount) {
        auto uv = source.AddAttribute(MeshElement::Corner, MeshAttributeName::TexCoord,
                                      MeshValueType::Vec2, static_cast<uint8>(uvCount));
        if (!uv) {
            return Result<void>::Failure(uv.Error());
        }

        channels.uv = uv.Value();
    }

    if (hasColor) {
        auto color = source.AddAttribute(MeshElement::Corner, MeshAttributeName::Color,
                                         MeshValueType::Vec4, 1);
        if (!color) {
            return Result<void>::Failure(color.Error());
        }

        channels.color = color.Value();
    }

    for (const auto* node : scene.nodes) {
        if (!IsRenderNode(*node)) {
            continue;
        }

        const uint32 firstVertex = source.Count(MeshElement::Vertex);
        ufbx_matrix matrix = node->geometry_to_world;
        if (skinned) {
            const auto& clusters = node->mesh->skin_deformers[0]->clusters;
            if (!clusters.count) {
                return Invalid(ctx, node->typed_id);
            }

            matrix = ufbx_matrix_mul(&clusters[0]->bind_to_world, &clusters[0]->geometry_to_bone);
        }

        if (auto added = AppendGeometry(ctx, *node, matrix, channels, out); !added) {
            return added;
        }

        if (skinned) {
            if (auto skin = AddWeights(ctx, *node->mesh->skin_deformers[0], nodeToBone, source,
                                       firstVertex, weights);
                !skin) {
                return skin;
            }
        }
    }

    return source.Count(MeshElement::Triangle) ? Result<void>::Success() : Invalid(ctx);
}

} // namespace rocks::fbx

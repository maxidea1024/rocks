#include "FbxImportInternal.h"

namespace rocks::fbx {

Result<Transform> ToTransform(const ufbx_matrix& matrix) noexcept {
    // ufbx 열벡터 행렬을 rocks의 행벡터 행렬로 전치한다. 전단은 TRS에 저장할 수 없다.
    const auto row = [](ufbx_vec3 v, double w) { return Vec4d(v.x, v.y, v.z, w); };
    const auto converted = Mat4d::FromRows(row(matrix.cols[0], 0), row(matrix.cols[1], 0),
                                           row(matrix.cols[2], 0), row(matrix.cols[3], 1));
    return Transform::TryFromMatrix(converted);
}

namespace skin_reader {

struct BindNode {
    bool included = false;
    const ufbx_skin_cluster* cluster = nullptr;
    int32 index = NoParentBone;
};

bool SameBind(const ufbx_matrix& a, const ufbx_matrix& b) noexcept {
    constexpr double BindTolerance = 1.e-5;
    for (usize i = 0; i < 12; ++i) {
        if (!math::IsFinite(a.v[i]) || !math::IsFinite(b.v[i]) ||
            math::Abs(a.v[i] - b.v[i]) > BindTolerance * (1.0 + math::Abs(b.v[i]))) {
            return false;
        }
    }

    return true;
}

Result<void> CollectBones(AssetImportContext& ctx, const ufbx_node& node, Array<BindNode>& nodes,
                          Geometry& out, int32 parentIndex,
                          const ufbx_matrix& parentBind) noexcept {
    auto& entry = nodes[node.typed_id];
    if (!entry.included) {
        return Result<void>::Success();
    }

    if (out.bones.Size() >= MeshMaxBones || (parentIndex == NoParentBone && !out.bones.IsEmpty())) {
        return Invalid(ctx, node.typed_id);
    }

    // cluster가 없는 조상도 기준 계층에 남겨 회전 피벗과 부모의 축 변환을 보존한다.
    const auto* poseEntry = node.bind_pose ? ufbx_get_bone_pose(node.bind_pose, &node) : nullptr;
    const auto& reference = poseEntry ? poseEntry->bone_to_world : node.node_to_world;
    const auto& bind = entry.cluster ? entry.cluster->bind_to_world : reference;
    auto inverse = ufbx_matrix_invert(&parentBind);
    auto local = ufbx_matrix_mul(&inverse, &bind);
    auto pose = ToTransform(local);
    if (!pose) {
        return Invalid(ctx, node.typed_id);
    }

    entry.index = static_cast<int32>(out.bones.Size());
    SkeletonImportBone bone{NameOf(node.name), parentIndex, pose.Value()};
    if (auto added = out.bones.TryPushBack(bone); !added) {
        return added;
    }

    for (const auto* child : node.children) {
        if (auto result = CollectBones(ctx, *child, nodes, out, entry.index, bind); !result) {
            return result;
        }
    }

    return Result<void>::Success();
}

} // namespace skin_reader

Result<void> AddWeights(AssetImportContext& ctx, const ufbx_skin_deformer& skin,
                        const Array<int32>& nodeToBone, MeshSource& source, uint32 firstVertex,
                        uint32 attribute) noexcept {
    if (skin.vertices.count != source.Count(MeshElement::Vertex) - firstVertex) {
        return Invalid(ctx);
    }

    for (uint32 i = 0; i < skin.vertices.count; ++i) {
        const auto vertex = skin.vertices[i];
        if (!vertex.num_weights || vertex.num_weights > MeshMaxSourceInfluences) {
            return Invalid(ctx, i);
        }

        double total = 0;
        for (uint32 j = 0; j < vertex.num_weights; ++j) {
            total += skin.weights[vertex.weight_begin + j].weight;
        }

        if (!math::IsFinite(total) || total <= 0) {
            return Invalid(ctx, i);
        }

        // 누적합을 양자화한 뒤 차를 쓰면 16비트 정수 가중치 합이 정확히 65535다.
        BoneInfluence influences[MeshMaxSourceInfluences];
        uint32 count = 0;
        uint32 previous = 0;
        double cumulative = 0;
        for (uint32 j = 0; j < vertex.num_weights; ++j) {
            const auto weight = skin.weights[vertex.weight_begin + j];
            cumulative += weight.weight;
            const auto quantized =
                static_cast<uint32>((cumulative / total) * BoneWeightTotal + 0.5);
            if (quantized > previous) {
                const auto* bone = skin.clusters[weight.cluster_index]->bone_node;
                influences[count++] = {static_cast<uint16>(nodeToBone[bone->typed_id]),
                                       static_cast<uint16>(quantized - previous)};
            }

            previous = quantized;
        }

        if (auto set = source.SetInfluences(attribute, firstVertex + i, {influences, count});
            !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

namespace skin_reader {

Result<void> GatherClusters(AssetImportContext& ctx, const ufbx_skin_deformer& skin,
                            Array<BindNode>& nodes) noexcept {
    if (!skin.clusters.count) {
        return Invalid(ctx);
    }

    const auto* first = skin.clusters[0];
    const auto bindGeometry = ufbx_matrix_mul(&first->bind_to_world, &first->geometry_to_bone);
    if (skin.skinning_method != UFBX_SKINNING_METHOD_LINEAR &&
        skin.skinning_method != UFBX_SKINNING_METHOD_RIGID) {
        return ctx.Fail(AssetDiagnosticCode::UnsupportedSourceLayout, ErrorCode::Unsupported);
    }

    for (const auto* cluster : skin.clusters) {
        const auto geometry = ufbx_matrix_mul(&cluster->bind_to_world, &cluster->geometry_to_bone);
        const auto* bone = cluster->bone_node;
        if (!bone || bone->is_root || !SameBind(geometry, bindGeometry)) {
            return Invalid(ctx, cluster->typed_id);
        }

        const auto* other = nodes[bone->typed_id].cluster;
        if (other && !SameBind(other->bind_to_world, cluster->bind_to_world)) {
            return Invalid(ctx, cluster->typed_id);
        }

        nodes[bone->typed_id].cluster = cluster;
        for (auto* ancestor = bone; ancestor && !ancestor->is_root; ancestor = ancestor->parent) {
            nodes[ancestor->typed_id].included = true;
        }
    }

    return Result<void>::Success();
}
} // namespace skin_reader

Result<void> ReadSkeleton(AssetImportContext& ctx, const ufbx_scene& scene, Geometry& out,
                          Array<int32>& nodeToBone) noexcept {
    using namespace skin_reader;
    Array<BindNode> nodes(out.source.GetAllocator());
    if (auto sized = nodes.TryResize(scene.nodes.count); !sized) {
        return sized;
    }

    // 의상과 본체처럼 다른 메시가 같은 본을 참조할 수 있으므로 모든 바인드를 먼저 합친다.
    for (const auto* node : scene.nodes) {
        if (IsRenderNode(*node)) {
            if (auto gathered = GatherClusters(ctx, *node->mesh->skin_deformers[0], nodes);
                !gathered) {
                return gathered;
            }
        }
    }

    // 같은 리그의 비가중 본(예: 손가락 끝)도 후속 애니메이션 트랙의 대상이 된다.
    for (const auto* node : scene.nodes) {
        if (!node->bone || nodes[node->typed_id].included) {
            continue;
        }

        const auto* root = node;
        while (root->parent && !root->parent->is_root) {
            root = root->parent;
        }

        if (!nodes[root->typed_id].included) {
            continue;
        }

        for (auto* ancestor = node; ancestor && !ancestor->is_root; ancestor = ancestor->parent) {
            nodes[ancestor->typed_id].included = true;
        }
    }

    for (const auto* child : scene.root_node->children) {
        if (auto built = CollectBones(ctx, *child, nodes, out, NoParentBone, ufbx_identity_matrix);
            !built) {
            return built;
        }
    }

    if (auto reserve = nodeToBone.TryReserve(nodes.Size()); !reserve) {
        return reserve;
    }

    for (const auto& entry : nodes) {
        if (auto added = nodeToBone.TryPushBack(entry.index); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::fbx

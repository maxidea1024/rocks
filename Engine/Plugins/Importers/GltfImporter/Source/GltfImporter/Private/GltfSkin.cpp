#include "GltfSkin.h"
#include <Core/Text/StringBuilder.h>

namespace rocks::mesh_import::gltf_reader {

Result<const cgltf_node*> ReadRig(const cgltf_data& data, const cgltf_skin& skin,
                                  InterchangeMesh& mesh, Array<uint32>& remap) noexcept {
    using Output = Result<const cgltf_node*>;
    if (!skin.joints_count || skin.joints_count > MeshMaxBones) {
        return Output::Failure(ErrorCode::CorruptData);
    }

    auto* inverseBindMatrices = skin.inverse_bind_matrices;
    if (inverseBindMatrices &&
        (inverseBindMatrices->count != skin.joints_count ||
         inverseBindMatrices->type != cgltf_type_mat4 ||
         inverseBindMatrices->component_type != cgltf_component_type_r_32f)) {
        return Output::Failure(ErrorCode::CorruptData);
    }

    auto& allocator = mesh.source.GetAllocator();
    Array<Mat4d> bind(allocator);
    Array<int32> parents(allocator);
    HashMap<usize, uint32> jointIndices(allocator);
    constexpr uint32 pending = MeshNoIndex;
    constexpr double centimetersPerMeter = 100;
    const auto basis = InterchangeBasis(false, centimetersPerMeter);
    auto inverseBasis = TryInverseBindTransform(basis);
    if (!inverseBasis) {
        return Output::Failure(inverseBasis.Error());
    }

    for (usize i = 0; i < skin.joints_count; ++i) {
        const usize node = static_cast<usize>(skin.joints[i] - data.nodes);
        auto inserted = jointIndices.Insert(node, static_cast<uint32>(i));
        if (!inserted) {
            return Output::Failure(inserted.Error());
        }

        if (inserted.Value() == InsertOutcome::AlreadyPresent) {
            return Output::Failure(ErrorCode::CorruptData);
        }

        Mat4d world = Mat4d::Identity();
        if (inverseBindMatrices) {
            float values[16]{};
            if (!cgltf_accessor_read_float(inverseBindMatrices, i, values, 16)) {
                return Output::Failure(ErrorCode::CorruptData);
            }

            Mat4d inverseBind;
            for (usize k = 0; k < 16; ++k) {
                inverseBind.m[k] = values[k];
            }

            auto matrix = TryInverseBindTransform(inverseBind);
            if (!matrix) {
                return Output::Failure(matrix.Error());
            }

            world = inverseBasis.Value() * matrix.Value() * basis;
        }

        if (auto added = bind.TryPushBack(world); !added) {
            return Output::Failure(added.Error());
        }

        if (auto added = remap.TryPushBack(pending); !added) {
            return Output::Failure(added.Error());
        }
    }

    for (usize i = 0; i < skin.joints_count; ++i) {
        int32 parent = NoParentBone;
        for (auto* node = skin.joints[i]->parent; node; node = node->parent) {
            if (auto* id = jointIndices.Find(static_cast<usize>(node - data.nodes))) {
                parent = static_cast<int32>(*id);
                break;
            }
        }

        if (auto added = parents.TryPushBack(parent); !added) {
            return Output::Failure(added.Error());
        }
    }

    // 루트가 여럿이어도 정점과 모든 루트 본에 같은 변환을 써야 스킨이 어긋나지 않는다.
    const cgltf_node* rootParent = nullptr;
    for (usize i = 0; i < skin.joints_count; ++i) {
        if (parents[i] == NoParentBone) {
            rootParent = skin.joints[i]->parent;
            break;
        }
    }

    Mat4d rootTransform = Mat4d::Identity();
    if (rootParent) {
        float values[16];
        cgltf_node_transform_world(rootParent, values);
        for (usize i = 0; i < 16; ++i) {
            rootTransform.m[i] = values[i];
        }

        if (!(rootTransform == Mat4d::Identity())) {
            rootTransform = inverseBasis.Value() * rootTransform * basis;
        }
    }

    // glTF의 joint 배열은 부모 우선이 아니다. 먼저 배치한 부모에 맞춰 가중치 번호도 다시 매긴다.
    while (mesh.bones.Size() < skin.joints_count) {
        const usize before = mesh.bones.Size();
        for (usize i = 0; i < skin.joints_count; ++i) {
            int32 parent = parents[i];
            if (remap[i] != pending || (parent >= 0 && remap[parent] == pending)) {
                continue;
            }

            Mat4d local = bind[i];
            if (parent >= 0) {
                auto inverse = TryInverseBindTransform(bind[parent]);
                if (!inverse) {
                    return Output::Failure(inverse.Error());
                }

                local = local * inverse.Value();
            } else {
                local = local * rootTransform;
            }

            auto fallback = TryFormat(allocator, "Joint_{}", i);
            if (!fallback) {
                return Output::Failure(fallback.Error());
            }

            StringView name(skin.joints[i]->name);
            remap[i] = static_cast<uint32>(mesh.bones.Size());
            if (auto added = mesh.AddBone(
                    name.IsEmpty() ? fallback.Value().View() : name,
                    parent < 0 ? NoParentBone : static_cast<int32>(remap[parent]), local);
                !added) {
                return Output::Failure(added.Error());
            }
        }

        if (mesh.bones.Size() == before) {
            return Output::Failure(ErrorCode::CorruptData);
        }
    }

    return Output::Success(rootParent);
}

// 작은 스킨이 같은 바인드 공간의 본 부분집합이면 하나의 SkeletalMesh에 합칠 수 있다.
Result<void> RemapSkin(const cgltf_skin& skin, const cgltf_skin& main,
                       Span<const uint32> mainIndices, Array<uint32>& indices) noexcept {
    if (&skin == &main) {
        return indices.TryAppend(mainIndices);
    }

    auto bind = [](const cgltf_skin& source, usize index, float (&matrix)[16]) {
        if (source.inverse_bind_matrices) {
            return source.inverse_bind_matrices->type == cgltf_type_mat4 &&
                   source.inverse_bind_matrices->count == source.joints_count &&
                   cgltf_accessor_read_float(source.inverse_bind_matrices, index, matrix, 16);
        }
        matrix[0] = matrix[5] = matrix[10] = matrix[15] = 1;
        return true;
    };
    for (usize i = 0; i < skin.joints_count; ++i) {
        usize found = 0;
        while (found < main.joints_count && main.joints[found] != skin.joints[i]) {
            ++found;
        }

        if (found == main.joints_count) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        float a[16]{}, b[16]{};
        if (!bind(skin, i, a) || !bind(main, found, b)) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        for (usize k = 0; k < 16; ++k) {
            if (a[k] != b[k]) {
                return Result<void>::Failure(ErrorCode::Unsupported);
            }
        }

        if (auto added = indices.TryPushBack(mainIndices[found]); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ReadWeights(const cgltf_primitive& primitive, InterchangeMesh& mesh, uint32 base,
                         Span<const uint32> remap) noexcept {
    constexpr usize lanes = 4;
    constexpr usize maxSets = MeshMaxSourceInfluences / lanes;
    const cgltf_accessor* joints[maxSets]{};
    const cgltf_accessor* weights[maxSets]{};
    usize sets = 0;
    for (usize i = 0; i < primitive.attributes_count; ++i) {
        const auto& a = primitive.attributes[i];
        if (a.type != cgltf_attribute_type_joints && a.type != cgltf_attribute_type_weights) {
            continue;
        }

        if (a.index < 0 || static_cast<usize>(a.index) >= maxSets ||
            a.data->type != cgltf_type_vec4) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        auto& slot = a.type == cgltf_attribute_type_joints ? joints[a.index] : weights[a.index];
        if (slot) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        slot = a.data;
        const bool unsignedInteger = slot->component_type == cgltf_component_type_r_8u ||
                                     slot->component_type == cgltf_component_type_r_16u;
        if (a.type == cgltf_attribute_type_joints) {
            if (!unsignedInteger || slot->normalized) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }
        } else {
            const bool floatWeights =
                slot->component_type == cgltf_component_type_r_32f && !slot->normalized;
            const bool normalizedWeights = unsignedInteger && slot->normalized;
            if (!floatWeights && !normalizedWeights) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }
        }

        if (static_cast<usize>(a.index) >= sets) {
            sets = static_cast<usize>(a.index) + 1;
        }
    }

    if (!sets) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    for (usize set = 0; set < sets; ++set) {
        if (!weights[set] || !joints[set]) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    for (usize v = 0; v < joints[0]->count; ++v) {
        uint32 ids[MeshMaxSourceInfluences]{};
        float values[MeshMaxSourceInfluences]{};
        for (usize set = 0; set < sets; ++set) {
            cgltf_uint input[lanes]{};
            if (!cgltf_accessor_read_uint(joints[set], v, input, lanes) ||
                !cgltf_accessor_read_float(weights[set], v, values + set * lanes, lanes)) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            for (usize k = 0; k < lanes; ++k) {
                if (input[k] >= remap.Size()) {
                    return Result<void>::Failure(ErrorCode::CorruptData);
                }

                ids[set * lanes + k] = remap[input[k]];
            }
        }

        if (auto weighted = mesh.SetWeights(base + static_cast<uint32>(v), {ids, sets * lanes},
                                            {values, sets * lanes});
            !weighted) {
            return weighted;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::mesh_import::gltf_reader

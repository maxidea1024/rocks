#include "GltfSkin.h"
#include <Core/Text/StringBuilder.h>

namespace rocks::mesh_import::gltf_reader {

Result<void> ReadRig(const cgltf_data& documentData, InterchangeMesh& mesh,
                     Array<uint32>& remap) noexcept {
    if (documentData.skins_count != 1) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const auto& skin = documentData.skins[0];
    bool bound = false;
    for (usize i = 0; i < documentData.nodes_count; ++i) {
        if (!documentData.nodes[i].mesh) {
            continue;
        }

        if (documentData.nodes[i].skin != &skin) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        bound = true;
    }

    if (!bound || !skin.joints_count || skin.joints_count > MeshMaxBones) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    auto* inverseBindMatrices = skin.inverse_bind_matrices;
    if (inverseBindMatrices &&
        (inverseBindMatrices->count != skin.joints_count ||
         inverseBindMatrices->type != cgltf_type_mat4 ||
         inverseBindMatrices->component_type != cgltf_component_type_r_32f)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    auto& allocator = mesh.source.GetAllocator();
    Array<Mat4d> bind(allocator);
    Array<int32> parents(allocator);
    HashMap<uint64, uint32> jointIndices(allocator);
    constexpr uint32 pending = MeshNoIndex;
    constexpr double centimetersPerMeter = 100;
    const auto basis = InterchangeBasis(false, centimetersPerMeter);
    auto inverseBasis = basis.TryInverse();
    if (!inverseBasis) {
        return Result<void>::Failure(inverseBasis.Error());
    }

    for (usize i = 0; i < skin.joints_count; ++i) {
        uint64 node = static_cast<uint64>(skin.joints[i] - documentData.nodes);
        auto inserted = jointIndices.Insert(node, static_cast<uint32>(i));
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        if (inserted.Value() == InsertOutcome::AlreadyPresent) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        Mat4d world = Mat4d::Identity();
        if (inverseBindMatrices) {
            float values[16]{};
            if (!cgltf_accessor_read_float(inverseBindMatrices, i, values, 16)) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            Mat4d inverseBind;
            for (usize k = 0; k < 16; ++k) {
                inverseBind.m[k] = values[k];
            }

            auto matrix = inverseBind.TryInverse();
            if (!matrix) {
                return Result<void>::Failure(matrix.Error());
            }

            world = inverseBasis.Value() * matrix.Value() * basis;
        }

        if (auto added = bind.TryPushBack(world); !added) {
            return added;
        }

        if (auto added = remap.TryPushBack(pending); !added) {
            return added;
        }
    }

    for (usize i = 0; i < skin.joints_count; ++i) {
        int32 parent = NoParentBone;
        for (auto* node = skin.joints[i]->parent; node; node = node->parent) {
            if (auto* id = jointIndices.Find(static_cast<uint64>(node - documentData.nodes))) {
                parent = static_cast<int32>(*id);
                break;
            }
        }

        if (auto added = parents.TryPushBack(parent); !added) {
            return added;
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
                auto inverse = bind[parent].TryInverse();
                if (!inverse) {
                    return Result<void>::Failure(inverse.Error());
                }

                local = local * inverse.Value();
            }

            auto fallback = TryFormat(allocator, "Joint_{}", i);
            if (!fallback) {
                return Result<void>::Failure(fallback.Error());
            }

            StringView name(skin.joints[i]->name);
            remap[i] = static_cast<uint32>(mesh.bones.Size());
            if (auto added = mesh.AddBone(
                    name.IsEmpty() ? fallback.Value().View() : name,
                    parent < 0 ? NoParentBone : static_cast<int32>(remap[parent]), local);
                !added) {
                return added;
            }
        }

        if (mesh.bones.Size() == before) {
            return Result<void>::Failure(ErrorCode::CorruptData);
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

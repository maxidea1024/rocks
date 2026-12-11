#include "UsdLayer.h"

#include <Core/Text/NumberText.h>
#include <Core/Math/MathUtility.h>

namespace rocks::mesh_import::usd_reader {

namespace {

bool Matrix(Tokens& tokens, Mat4d& matrix) noexcept {
    if (!tokens.Take("(")) {
        return false;
    }

    constexpr usize order = 4;
    for (usize row = 0; row < order; ++row) {
        if (!tokens.Take("(")) {
            return false;
        }

        for (usize col = 0; col < order; ++col) {
            auto number = TryParseDouble(tokens.token);
            if (!number || !math::IsFinite(number.Value())) {
                return false;
            }

            matrix.m[row * order + col] = number.Value();
            tokens.Next();
            if (col + 1 < order && !tokens.Take(",")) {
                return false;
            }
        }

        if (!tokens.Take(")") || (row + 1 < order && !tokens.Take(","))) {
            return false;
        }
    }

    return tokens.Take(")") && matrix.m[3] == 0 && matrix.m[7] == 0 && matrix.m[11] == 0 &&
           matrix.m[15] == 1;
}

Result<void> Names(Tokens& tokens, Array<StringView>& names) noexcept {
    return List(tokens, names, [&](StringView& name) {
        if (!Quoted(tokens.token) || tokens.token.ByteCount() <= 2) {
            return false;
        }

        name = tokens.token.SliceBytes(1, tokens.token.ByteCount() - 2);
        tokens.Next();
        return true;
    });
}

Result<void> PrimvarMetadata(Tokens& tokens, uint32& width, bool& rigid) noexcept {
    if (!tokens.Take("(")) {
        return Result<void>::Success();
    }

    while (!tokens.Take(")")) {
        if (tokens.Take("elementSize") && tokens.Take("=")) {
            auto value = TryParseUInt32(tokens.token);
            if (!value || !value.Value() || value.Value() > MeshMaxSourceInfluences) {
                return UnsupportedUsd();
            }

            width = value.Value();
            tokens.Next();
        } else if (tokens.Take("interpolation") && tokens.Take("=")) {
            if (tokens.Take("\"constant\"")) {
                rigid = true;
            } else if (tokens.Take("\"vertex\"")) {
                rigid = false;
            } else {
                return UnsupportedUsd();
            }
        } else {
            return UnsupportedUsd();
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> SkeletonBody(Tokens& tokens, Layer& layer) noexcept {
    while (!tokens.Take("}")) {
        tokens.Take("uniform");
        const auto type = tokens.token;
        tokens.Next();
        if (!tokens.Take("[") || !tokens.Take("]")) {
            return UnsupportedUsd();
        }

        const auto name = tokens.token;
        tokens.Next();
        if (!tokens.Take("=")) {
            return InvalidUsd();
        }

        if (type == "token" && name == "joints" && layer.joints.IsEmpty()) {
            if (auto result = Names(tokens, layer.joints); !result) {
                return result;
            }
        } else if (type == "matrix4d" && (name == "bindTransforms" || name == "restTransforms")) {
            auto& output = name == "bindTransforms" ? layer.binds : layer.rests;
            if (!output.IsEmpty()) {
                return InvalidUsd();
            }

            if (auto result = List(tokens, output, [&](Mat4d& m) { return Matrix(tokens, m); });
                !result) {
                return result;
            }
        } else {
            return UnsupportedUsd();
        }
    }

    return Result<void>::Success();
}

Result<void> SkeletonBinding(Tokens& tokens, StringView& binding) noexcept {
    if (!binding.IsEmpty() || !tokens.token.StartsWith("</") || !tokens.token.EndsWith(">")) {
        return UnsupportedUsd();
    }

    binding = tokens.token.SliceBytes(1, tokens.token.ByteCount() - 2);
    tokens.Next();
    return Result<void>::Success();
}

Result<void> SkinProperty(Tokens& tokens, Layer& layer, StringView type, StringView name,
                          bool array) noexcept {
    if (!array && type == "rel" && name == "skel:skeleton") {
        return SkeletonBinding(tokens, layer.binding);
    }

    if (!array && type == "matrix4d" && name == "primvars:skel:geomBindTransform") {
        return Matrix(tokens, layer.geomBind) ? Result<void>::Success() : InvalidUsd();
    }

    if (array && type == "token" && name == "skel:joints") {
        return Names(tokens, layer.localJoints);
    }

    if (array && type == "int" && name == "primvars:skel:jointIndices") {
        auto result = List(tokens, layer.jointIndices, [&](uint32& id) {
            auto parsed = TryParseUInt32(tokens.token);
            if (!parsed) {
                return false;
            }

            id = parsed.Value();
            tokens.Next();
            return true;
        });
        if (!result) {
            return result;
        }

        return PrimvarMetadata(tokens, layer.indexWidth, layer.rigidIndices);
    }

    if (array && type == "float" && name == "primvars:skel:jointWeights") {
        auto result = List(tokens, layer.weights, [&](float& w) {
            auto parsed = TryParseFloat(tokens.token);
            if (!parsed) {
                return false;
            }

            w = parsed.Value();
            tokens.Next();
            return true;
        });
        if (!result) {
            return result;
        }

        return PrimvarMetadata(tokens, layer.weightWidth, layer.rigidWeights);
    }

    return UnsupportedUsd();
}

Result<void> BindMesh(Layer& layer, InterchangeMesh& mesh) noexcept {
    const usize count = layer.joints.Size();
    if (!count || count > MeshMaxBones || count != layer.binds.Size() ||
        (!layer.rests.IsEmpty() && layer.rests.Size() != count) || layer.binding.IsEmpty() ||
        layer.binding != layer.skeletonPath.View()) {
        return InvalidUsd();
    }

    const auto basis = InterchangeBasis(layer.zUp, layer.centimeters);
    auto inverseBasis = TryInverseBindTransform(basis);
    if (!inverseBasis) {
        return InvalidUsd();
    }

    HashMap<StringView, uint32> indices(mesh.source.GetAllocator());
    for (uint32 i = 0; i < count; ++i) {
        auto path = layer.joints[i];
        auto split =
            path.Find("/", StringComparison::CaseSensitive, StringSearchDirection::FromEnd);
        int32 parent = NoParentBone;
        Mat4d local = layer.binds[i];
        if (split != StringView::NotFound) {
            auto* id = indices.Find(path.SliceBytes(0, split));
            if (!id) {
                return UnsupportedUsd();
            }

            parent = static_cast<int32>(*id);
            auto inverse = TryInverseBindTransform(layer.binds[*id]);
            if (!inverse) {
                return InvalidUsd();
            }

            local = local * inverse.Value();
        }

        auto inserted = indices.Insert(path, i);
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        if (inserted.Value() == InsertOutcome::AlreadyPresent) {
            return InvalidUsd();
        }

        usize start = split == StringView::NotFound ? 0 : split + 1;
        if (auto bone = mesh.AddBone(path.SliceBytes(start, path.ByteCount() - start), parent,
                                     inverseBasis.Value() * local * basis);
            !bone) {
            return bone;
        }
    }

    auto width = layer.indexWidth;
    if (width != layer.weightWidth || layer.rigidWeights != layer.rigidIndices ||
        layer.jointIndices.Size() != layer.weights.Size() ||
        layer.weights.Size() != width * (layer.rigidWeights ? usize{1} : layer.points.Size())) {
        return InvalidUsd();
    }

    for (uint32 v = 0; v < layer.points.Size(); ++v) {
        usize offset = layer.rigidWeights ? 0 : static_cast<usize>(v) * width;
        uint32 ids[MeshMaxSourceInfluences]{};
        for (uint32 k = 0; k < width; ++k) {
            uint32 id = layer.jointIndices[offset + k];
            if (!layer.localJoints.IsEmpty()) {
                if (id >= layer.localJoints.Size()) {
                    return InvalidUsd();
                }

                auto* mapped = indices.Find(layer.localJoints[id]);
                if (!mapped) {
                    return InvalidUsd();
                }

                id = *mapped;
            }

            ids[k] = id;
        }

        if (auto result = mesh.SetWeights(v, {ids, width}, {layer.weights.Data() + offset, width});
            !result) {
            return result;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::mesh_import::usd_reader

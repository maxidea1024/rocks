#include "UsdLayer.h"
#include <Core/Math/MathUtility.h>
#include <Core/Text/NumberText.h>

namespace rocks::mesh_import::usd_reader {

namespace {

bool Number(Tokens& tokens, float& number) noexcept {
    const auto parsed = TryParseFloat(tokens.token);
    if (!parsed || !math::IsFinite(parsed.Value())) {
        return false;
    }

    number = parsed.Value();
    tokens.Next();
    return true;
}

bool Index(Tokens& tokens, uint32& index) noexcept {
    const auto parsed = TryParseUInt32(tokens.token);
    if (!parsed) {
        return false;
    }

    index = parsed.Value();
    tokens.Next();
    return true;
}

Result<void> Attribute(Tokens& tokens, Array<ShaderValue>& attributes) noexcept {
    tokens.Take("uniform");
    tokens.Take("custom");
    if (tokens.token.IsEmpty()) {
        return InvalidUsd();
    }

    tokens.Next();
    ShaderValue value;
    value.name = tokens.token;
    tokens.Next();
    if (!tokens.Take("=")) {
        return value.name.StartsWith("outputs:") ? Result<void>::Success() : UnsupportedUsd();
    }

    for (const auto& existing : attributes) {
        if (existing.name == value.name) {
            return InvalidUsd();
        }
    }

    auto text = tokens.token;
    if (Quoted(text) || (text.StartsWith("@") && text.EndsWith("@")) ||
        (text.StartsWith("<") && text.EndsWith(">"))) {
        if (text.ByteCount() < 2) {
            return InvalidUsd();
        }

        value.text = text.SliceBytes(1, text.ByteCount() - 2);
        tokens.Next();
    } else if (tokens.Take("(")) {
        do {
            if (value.components == 4 || !Number(tokens, value.numbers[value.components])) {
                return InvalidUsd();
            }
            ++value.components;
        } while (tokens.Take(","));
        if (!tokens.Take(")")) {
            return InvalidUsd();
        }
    } else if (Number(tokens, value.numbers[0])) {
        value.components = 1;
    } else {
        return UnsupportedUsd();
    }

    return attributes.TryPushBack(value);
}

} // namespace

Result<void> ReadSurfaceSchemas(Tokens& tokens) noexcept {
    tokens.Take("prepend");
    if (!tokens.Take("apiSchemas") || !tokens.Take("=") || !tokens.Take("[")) {
        return UnsupportedUsd();
    }

    do {
        if (!tokens.Take("\"MaterialBindingAPI\"") && !tokens.Take("\"SkelBindingAPI\"")) {
            return UnsupportedUsd();
        }
    } while (tokens.Take(","));
    return tokens.Take("]") && tokens.Take(")") ? Result<void>::Success() : InvalidUsd();
}

Result<void> ReadMaterialBody(Tokens& tokens, BoundMaterial& material) noexcept {
    while (!tokens.Take("}")) {
        if (!tokens.Take("def")) {
            if (auto read = Attribute(tokens, material.attributes); !read) {
                return read;
            }
            continue;
        }

        if (!tokens.Take("Shader") || !Quoted(tokens.token)) {
            return UnsupportedUsd();
        }

        auto shader = material.shaders.TryEmplaceBack(material.shaders.GetAllocator());
        if (!shader) {
            return Result<void>::Failure(shader.Error());
        }
        shader.Value()->name = tokens.token.SliceBytes(1, tokens.token.ByteCount() - 2);
        tokens.Next();
        if (!tokens.Take("{")) {
            return UnsupportedUsd();
        }
        while (!tokens.Take("}")) {
            if (auto read = Attribute(tokens, shader.Value()->attributes); !read) {
                return read;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ReadFaceSubset(Tokens& tokens, SurfaceLayer& surface) noexcept {
    if (!tokens.Take("GeomSubset") || !Quoted(tokens.token)) {
        return UnsupportedUsd();
    }
    tokens.Next();
    if (tokens.Take("(")) {
        if (auto schemas = ReadSurfaceSchemas(tokens); !schemas) {
            return schemas;
        }
    }

    if (!tokens.Take("{")) {
        return InvalidUsd();
    }

    auto added = surface.subsets.TryEmplaceBack(surface.subsets.GetAllocator());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }
    auto& subset = *added.Value();
    while (!tokens.Take("}")) {
        tokens.Take("uniform");
        if (tokens.Take("int") && tokens.Take("[") && tokens.Take("]") && tokens.Take("indices") &&
            tokens.Take("=")) {
            if (auto read = List(tokens, subset.faces, [&](uint32& v) { return Index(tokens, v); });
                !read) {
                return read;
            }
        } else if (tokens.Take("token")) {
            if (tokens.Take("familyName") && tokens.Take("=") && tokens.Take("\"materialBind\"")) {
                continue;
            }

            if (!tokens.Take("elementType") || !tokens.Take("=") || !tokens.Take("\"face\"")) {
                return UnsupportedUsd();
            }
        } else if (tokens.Take("rel") && tokens.Take("material:binding") && tokens.Take("=")) {
            if (auto read = SkeletonBinding(tokens, subset.material); !read) {
                return read;
            }
        } else {
            return UnsupportedUsd();
        }
    }

    return subset.material.IsEmpty() ? UnsupportedUsd() : Result<void>::Success();
}

Result<void> ReadUv(Tokens& tokens, SurfaceLayer& surface, StringView type,
                    StringView property) noexcept {
    constexpr StringView prefix = "primvars:";
    constexpr StringView suffix = ":indices";
    bool indexed = type == "int";
    auto name = property.SliceBytes(prefix.ByteCount(), property.ByteCount() - prefix.ByteCount() -
                                                            (indexed ? suffix.ByteCount() : 0));
    UvSet* set = nullptr;
    for (auto& existing : surface.uvs) {
        if (existing.name == name) {
            set = &existing;
            break;
        }
    }

    if (!set) {
        if (surface.uvs.Size() >= MeshMaxTexCoords) {
            return UnsupportedUsd();
        }

        auto added = surface.uvs.TryEmplaceBack(surface.uvs.GetAllocator());
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        set = added.Value();
        set->name = name;
    }

    if (indexed) {
        return List(tokens, set->indices, [&](uint32& v) { return Index(tokens, v); });
    }

    auto result = List(tokens, set->values, [&](Vec2& v) {
        return tokens.Take("(") && Number(tokens, v.x) && tokens.Take(",") && Number(tokens, v.y) &&
               tokens.Take(")");
    });
    if (!result) {
        return result;
    }

    return ReadInterpolation(tokens, set->interpolation);
}

Result<void> ReadInterpolation(Tokens& tokens, StringView& mode) noexcept {
    if (tokens.Take("(")) {
        if (!tokens.Take("interpolation") || !tokens.Take("=") || !Quoted(tokens.token)) {
            return UnsupportedUsd();
        }

        mode = tokens.token.SliceBytes(1, tokens.token.ByteCount() - 2);
        tokens.Next();
        if (!tokens.Take(")")) {
            return InvalidUsd();
        }
    }

    return Result<void>::Success();
}

namespace {

template <class Visit>
Result<void> VisitCorners(const Layer& layer, StringView mode, usize entries,
                          Visit visit) noexcept {
    usize domain;
    if (mode == "constant") {
        domain = 1;
    } else if (mode == "uniform") {
        domain = layer.counts.Size();
    } else if (mode == "vertex" || mode == "varying") {
        domain = layer.points.Size();
    } else if (mode == "faceVarying") {
        domain = layer.indices.Size();
    } else {
        return UnsupportedUsd();
    }

    if (entries != domain) {
        return InvalidUsd();
    }

    uint32 corner = 0;
    for (uint32 face = 0; face < layer.counts.Size(); ++face) {
        for (uint32 side = 0; side < layer.counts[face]; ++side, ++corner) {
            uint32 index = mode == "constant"      ? 0
                           : mode == "uniform"     ? face
                           : mode == "faceVarying" ? corner
                                                   : layer.indices[corner];
            if (auto written = visit(corner, index); !written) {
                return written;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> SetCornerNormals(const Layer& layer, InterchangeMesh& mesh) noexcept {
    if (layer.normals.IsEmpty()) {
        return Result<void>::Success();
    }

    auto attribute = mesh.source.AddAttribute(MeshElement::Corner, MeshAttributeName::Normal,
                                              MeshValueType::Vec3, 1);
    if (!attribute) {
        return Result<void>::Failure(attribute.Error());
    }

    auto inverse = TryInverseBindTransform(layer.geomBind * InterchangeBasis(layer.zUp, 1));
    if (!inverse) {
        return InvalidUsd();
    }

    const Mat4d normalMatrix = inverse.Value().Transposed();
    return VisitCorners(
        layer, layer.normalInterpolation, layer.normals.Size(), [&](uint32 corner, uint32 index) {
            auto value = normalMatrix.TransformVector(Vec3d(layer.normals[index])).TryNormalize();
            if (!value) {
                return InvalidUsd();
            }
            mesh.source.SetVec3(attribute.Value(), 0, corner, Vec3(value.Value()));
            return Result<void>::Success();
        });
}

Result<void> SetCornerUvs(const Layer& layer, InterchangeMesh& mesh) noexcept {
    const auto& sets = layer.surface.uvs;
    if (sets.IsEmpty()) {
        return Result<void>::Success();
    }

    auto attribute =
        mesh.source.AddAttribute(MeshElement::Corner, MeshAttributeName::TexCoord,
                                 MeshValueType::Vec2, static_cast<uint32>(sets.Size()));
    if (!attribute) {
        return Result<void>::Failure(attribute.Error());
    }

    for (uint32 channel = 0; channel < sets.Size(); ++channel) {
        const auto& set = sets[channel];
        const usize count = set.indices.IsEmpty() ? set.values.Size() : set.indices.Size();
        auto result =
            VisitCorners(layer, set.interpolation, count, [&](uint32 corner, uint32 index) {
                if (!set.indices.IsEmpty()) {
                    index = set.indices[index];
                }

                if (index >= set.values.Size()) {
                    return InvalidUsd();
                }

                const auto uv = set.values[index];
                mesh.source.SetVec2(attribute.Value(), channel, corner, {uv.x, 1.0f - uv.y});
                return Result<void>::Success();
            });
        if (!result) {
            return result;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::mesh_import::usd_reader

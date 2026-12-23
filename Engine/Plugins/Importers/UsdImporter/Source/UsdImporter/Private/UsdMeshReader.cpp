#include "UsdLayer.h"
#include <Core/Text/NumberText.h>
#include <Core/Math/MathUtility.h>

namespace rocks::mesh_import {

namespace usd_reader {

Result<void> Metadata(Tokens& tokens, Layer& layer) noexcept {
    while (!tokens.Take(")")) {
        const auto key = tokens.token;
        tokens.Next();
        if (!tokens.Take("=")) {
            return InvalidUsd();
        }

        if (key == "metersPerUnit") {
            auto scale = TryParseDouble(tokens.token);
            if (!scale || !math::IsFinite(scale.Value()) || scale.Value() <= 0) {
                return InvalidUsd();
            }

            constexpr double centimetersPerMeter = 100;
            layer.centimeters = scale.Value() * centimetersPerMeter;
        } else if (key == "upAxis") {
            if (tokens.token != "\"Y\"" && tokens.token != "\"Z\"") {
                return InvalidUsd();
            }

            layer.zUp = tokens.token == "\"Z\"";
        } else if (key != "defaultPrim" || !Quoted(tokens.token)) {
            return UnsupportedUsd();
        }

        tokens.Next();
    }

    return Result<void>::Success();
}

Result<void> MeshBody(Tokens& tokens, Layer& layer) noexcept {
    auto integer = [&](uint32& value) {
        auto parsed = TryParseUInt32(tokens.token);
        if (!parsed) {
            return false;
        }

        value = parsed.Value();
        tokens.Next();
        return true;
    };
    auto point = [&](Vec3& v) {
        if (!tokens.Take("(")) {
            return false;
        }

        float* components[] = {&v.x, &v.y, &v.z};
        for (float* coord : components) {
            auto parsed = TryParseFloat(tokens.token);
            if (!parsed || !math::IsFinite(parsed.Value())) {
                return false;
            }

            *coord = parsed.Value();
            tokens.Next();
            if (coord != &v.z && !tokens.Take(",")) {
                return false;
            }
        }

        return tokens.Take(")");
    };
    while (!tokens.Take("}")) {
        if (tokens.Take("def")) {
            if (auto subset = ReadFaceSubset(tokens, layer.surface); !subset) {
                return subset;
            }
            continue;
        }
        tokens.Take("uniform");
        auto type = tokens.token;
        tokens.Next();
        bool array = tokens.Take("[");
        if (array && !tokens.Take("]")) {
            return InvalidUsd();
        }

        auto name = tokens.token;
        tokens.Next();
        if (!tokens.Take("=")) {
            return UnsupportedUsd();
        }

        if (array && name.StartsWith("primvars:") &&
            (type == "texCoord2f" || type == "float2" ||
             (type == "int" && name.EndsWith(":indices")))) {
            if (auto read = ReadUv(tokens, layer.surface, type, name); !read) {
                return read;
            }
        } else if (!array && type == "rel" && name == "material:binding") {
            if (auto read = SkeletonBinding(tokens, layer.surface.binding); !read) {
                return read;
            }
        } else if (!array && type == "bool" && name == "doubleSided") {
            if (tokens.Take("true")) {
                layer.surface.doubleSided = true;
            } else if (!tokens.Take("false")) {
                return InvalidUsd();
            }
        } else if (array && type == "normal3f" && name == "normals" && layer.normals.IsEmpty()) {
            if (auto read = List(tokens, layer.normals, point); !read) {
                return read;
            }

            if (auto read = ReadInterpolation(tokens, layer.normalInterpolation); !read) {
                return read;
            }
        } else if (array && type == "float3" && name == "extent") {
            Array<Vec3> extent(layer.points.GetAllocator());
            if (auto read = List(tokens, extent, point); !read) {
                return read;
            }

            if (extent.Size() != 2) {
                return InvalidUsd();
            }
        } else if (!array && type == "token" && name == "subsetFamily:materialBind:familyType") {
            layer.surface.requiresPartition = tokens.Take("\"partition\"");
            if (!layer.surface.requiresPartition && !tokens.Take("\"nonOverlapping\"")) {
                return UnsupportedUsd();
            }
        } else if (array && type == "point3f" && name == "points" && layer.points.IsEmpty()) {
            if (auto read = List(tokens, layer.points, point); !read) {
                return read;
            }
        } else if (array && type == "int" && name == "faceVertexCounts" && layer.counts.IsEmpty()) {
            if (auto read = List(tokens, layer.counts, integer); !read) {
                return read;
            }
        } else if (array && type == "int" && name == "faceVertexIndices" &&
                   layer.indices.IsEmpty()) {
            if (auto read = List(tokens, layer.indices, integer); !read) {
                return read;
            }
        } else if (!array && type == "token" && name == "orientation") {
            if (tokens.Take("\"leftHanded\"")) {
                layer.leftHanded = true;
            } else if (!tokens.Take("\"rightHanded\"")) {
                return InvalidUsd();
            }
        } else if (!array && type == "token" && name == "subdivisionScheme" &&
                   tokens.Take("\"none\"")) {
            continue;
        } else {
            if (auto read = SkinProperty(tokens, layer, type, name, array); !read) {
                return read;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ReadPrims(Tokens& tokens, Layer& layer, bool skinned) noexcept {
    struct Scope {
        StringView name;
        StringView binding;
        StringView material;
        bool containsMesh = false;
    };

    Array<Scope> parents(layer.points.GetAllocator());
    bool found = false;
    while (!tokens.token.IsEmpty()) {
        if (tokens.Take("}")) {
            if (parents.IsEmpty()) {
                return InvalidUsd();
            }

            // 자식보다 뒤에 작성한 관계도 같은 효력을 갖는다. 가장 가까운 조상부터 적용한다.
            const Scope& scope = parents[parents.Size() - 1];
            if (scope.containsMesh && layer.binding.IsEmpty()) {
                layer.binding = scope.binding;
            }

            if (scope.containsMesh && layer.surface.binding.IsEmpty()) {
                layer.surface.binding = scope.material;
            }
            (void)parents.TryPopBack();
            continue;
        }

        if (tokens.Take("rel")) {
            if (parents.IsEmpty()) {
                return InvalidUsd();
            }
            auto& parent = parents[parents.Size() - 1];
            bool material = tokens.Take("material:binding");
            if ((!material && !tokens.Take("skel:skeleton")) || !tokens.Take("=")) {
                return UnsupportedUsd();
            }

            if (auto read = SkeletonBinding(tokens, material ? parent.material : parent.binding);
                !read) {
                return read;
            }

            continue;
        }

        if (!tokens.Take("def")) {
            return UnsupportedUsd();
        }

        auto type = tokens.token;
        tokens.Next();
        if (!Quoted(tokens.token)) {
            return InvalidUsd();
        }

        auto primName = tokens.token.SliceBytes(1, tokens.token.ByteCount() - 2);
        tokens.Next();
        if (tokens.Take("(")) {
            if (auto schema = ReadSurfaceSchemas(tokens); !schema) {
                return schema;
            }
        }

        if (!tokens.Take("{")) {
            return UnsupportedUsd();
        }

        if (type == "Scope" || type == "Xform" || type == "SkelRoot") {
            if (auto added = parents.TryPushBack({primName, {}, {}, false}); !added) {
                return added;
            }
        } else if (type == "Material") {
            auto material = layer.surface.materials.TryEmplaceBack(layer.points.GetAllocator());
            if (!material) {
                return Result<void>::Failure(material.Error());
            }
            material.Value()->name = primName;
            auto& path = material.Value()->path;
            for (const auto& parent : parents) {
                if (auto slash = path.TryAppend("/"); !slash) {
                    return slash;
                }

                if (auto name = path.TryAppend(parent.name); !name) {
                    return name;
                }
            }

            if (auto slash = path.TryAppend("/"); !slash) {
                return slash;
            }

            if (auto name = path.TryAppend(primName); !name) {
                return name;
            }

            if (auto read = ReadMaterialBody(tokens, *material.Value()); !read) {
                return read;
            }
        } else if (type == "Skeleton" && skinned && layer.skeletonPath.View().IsEmpty()) {
            for (const Scope& parent : parents) {
                if (auto added = layer.skeletonPath.TryAppend("/"); !added) {
                    return added;
                }

                if (auto added = layer.skeletonPath.TryAppend(parent.name); !added) {
                    return added;
                }
            }

            if (auto added = layer.skeletonPath.TryAppend("/"); !added) {
                return added;
            }

            if (auto added = layer.skeletonPath.TryAppend(primName); !added) {
                return added;
            }

            if (auto read = SkeletonBody(tokens, layer); !read) {
                return read;
            }
        } else if (type == "Mesh" && !found) {
            if (auto read = MeshBody(tokens, layer); !read) {
                return read;
            }

            for (Scope& parent : parents) {
                parent.containsMesh = true;
            }

            found = true;
        } else {
            return UnsupportedUsd();
        }
    }

    if (!found || !parents.IsEmpty() || layer.counts.IsEmpty() || layer.points.IsEmpty()) {
        return InvalidUsd();
    }

    return Result<void>::Success();
}

Result<void> AddFaces(const Layer& layer, InterchangeMesh& mesh) noexcept {
    const bool reverseWinding = layer.leftHanded != (layer.geomBind.Determinant() < 0);
    usize offset = 0;
    constexpr uint32 triangleSize = 3;
    constexpr uint32 quadSize = 4;
    for (usize faceIndex = 0; faceIndex < layer.counts.Size(); ++faceIndex) {
        const uint32 count = layer.counts[faceIndex];
        if (count != triangleSize && count != quadSize) {
            return UnsupportedUsd();
        }

        if (count > layer.indices.Size() - offset) {
            return InvalidUsd();
        }

        const auto* face = layer.indices.Data() + offset;
        for (uint32 side = 0; side < count; ++side) {
            if (face[side] >= layer.points.Size()) {
                return InvalidUsd();
            }
        }

        uint32 corners[quadSize]{};
        for (uint32 side = 0; side < count; ++side) {
            auto corner = mesh.source.AddCorner(face[side]);
            if (!corner) {
                return Result<void>::Failure(corner.Error());
            }
            corners[side] = corner.Value();
        }
        // 두 삼각형의 방향이 같은 내부 대각선을 고른다.
        uint32 first = 0;
        if (count == quadSize) {
            auto consistent = [&](uint32 start) {
                auto point = [&](uint32 side) {
                    return layer.points[face[(start + side) % quadSize]];
                };
                const Vec3 diagonal = point(2) - point(0);
                return Dot(Cross(point(1) - point(0), diagonal),
                           Cross(diagonal, point(3) - point(0))) > 0;
            };
            if (!consistent(0)) {
                if (!consistent(1)) {
                    return UnsupportedUsd();
                }

                first = 1;
            }
        }

        for (uint32 side = 1; side + 1 < count; ++side) {
            const uint32 b = corners[(first + side) % count];
            const uint32 c = corners[(first + side + 1) % count];
            if (auto tri = mesh.Triangle(corners[first], reverseWinding ? c : b,
                                         reverseWinding ? b : c, layer.surface.groups[faceIndex]);
                !tri) {
                return tri;
            }
        }

        offset += count;
    }

    return offset == layer.indices.Size() ? Result<void>::Success() : InvalidUsd();
}

Result<void> ReadLayer(Span<const uint8> bytes, Layer& layer, bool skinned) noexcept {
    StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    constexpr StringView header = "#usda 1.0";
    if (!text.StartsWith(header)) {
        return UnsupportedUsd();
    }

    if (text.ByteCount() == header.ByteCount() ||
        (text.Data()[header.ByteCount()] != '\r' && text.Data()[header.ByteCount()] != '\n')) {
        return InvalidUsd();
    }

    Tokens tokens(text);
    if (tokens.Take("(")) {
        if (auto read = Metadata(tokens, layer); !read) {
            return read;
        }
    }

    return ReadPrims(tokens, layer, skinned);
}

} // namespace usd_reader

Result<void> ReadUsd(Span<const AssetImportSource> sources, InterchangeMesh& mesh) noexcept {
    using namespace usd_reader;
    if (sources.IsEmpty()) {
        return InvalidUsd();
    }

    Layer layer(mesh.source.GetAllocator());
    if (auto read = ReadLayer(sources[0].bytes, layer, mesh.skinned); !read) {
        return read;
    }

    if (!mesh.skinned && !layer.binding.IsEmpty()) {
        return UnsupportedUsd();
    }

    if (auto materials = CreateFaceMaterials(layer, sources, mesh); !materials) {
        return materials;
    }

    for (const Vec3& point : layer.points) {
        const auto bound = layer.geomBind.TransformPoint(Vec3d(point));
        Vec3 p(bound);
        Vec3 value = layer.zUp ? Vec3(p.y, p.x, p.z) : Vec3(-p.z, p.x, p.y);
        auto vertex = mesh.source.AddVertex(value * static_cast<float>(layer.centimeters));
        if (!vertex) {
            return Result<void>::Failure(vertex.Error());
        }
    }

    if (mesh.skinned) {
        if (auto read = BindMesh(layer, mesh); !read) {
            return read;
        }
    }

    if (auto faces = AddFaces(layer, mesh); !faces) {
        return faces;
    }

    if (auto normals = SetCornerNormals(layer, mesh); !normals) {
        return normals;
    }

    return SetCornerUvs(layer, mesh);
}

} // namespace rocks::mesh_import

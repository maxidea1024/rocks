// MeshSource를 DynamicMesh로 옮기기다(Docs/Design/DynamicMesh 5.6.2절).
#include "CornerGroups.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMeshFramework/MeshSourceConversion.h>
#include <MeshSource/MeshSource.h>
#include <MeshSource/MeshSourceValidation.h>

namespace rocks {

namespace {

int32 CompareFloat(float left, float right) noexcept {
    return left < right ? -1 : (right < left ? 1 : 0);
}

int32 CompareValue(const Vec2& left, const Vec2& right) noexcept {
    const int32 x = CompareFloat(left.x, right.x);
    return x != 0 ? x : CompareFloat(left.y, right.y);
}

int32 CompareValue(const Vec3& left, const Vec3& right) noexcept {
    const int32 xy = CompareValue(Vec2(left.x, left.y), Vec2(right.x, right.y));
    return xy != 0 ? xy : CompareFloat(left.z, right.z);
}

int32 CompareValue(const Vec4& left, const Vec4& right) noexcept {
    const int32 xyz = CompareValue(Vec3(left.x, left.y, left.z), Vec3(right.x, right.y, right.z));
    return xyz != 0 ? xyz : CompareFloat(left.w, right.w);
}

class MeshSourceReader {
public:
    MeshSourceReader(const MeshSource& source, DynamicMesh& mesh) noexcept
        : source_(source), mesh_(mesh), originals_(mesh.GetAllocator()),
          groups_(mesh.GetAllocator()) {
    }

    Result<void> Read(const MeshReadOptions& options) noexcept {
        if (auto read = ReadVertices(); !read) {
            return read;
        }

        if (auto read = ReadTriangles(); !read) {
            return read;
        }

        if (options.attributes) {
            if (auto read = ReadAttributes(); !read) {
                return read;
            }
        }

        return options.polygonLayer ? ReadPolygons() : Result<void>::Success();
    }

    const MeshReadReport& Report() const noexcept {
        return report_;
    }

private:
    uint32 SourceCorner(const detail::TriangleCorner& at) const noexcept {
        return source_.TriangleCorners()[at.triangle].corners[at.corner];
    }

    Result<void> ReadVertices() noexcept {
        if (auto reserved = mesh_.Reserve(source_.Count(MeshElement::Vertex),
                                          source_.Count(MeshElement::Triangle));
            !reserved) {
            return reserved;
        }

        for (const Vec3& position : source_.Positions()) {
            if (auto added = mesh_.AddVertex(Vec3d(position)); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReadTriangles() noexcept {
        const Span<const uint32> vertices = source_.CornerVertices();
        const uint32 count = source_.Count(MeshElement::Triangle);
        for (uint32 triangle = 0; triangle < count; ++triangle) {
            const auto& corners = source_.TriangleCorners()[triangle].corners;
            const MeshIndexTriple ids{
                {vertices[corners[0]], vertices[corners[1]], vertices[corners[2]]}};
            const MeshEditStatus status = mesh_.InsertTriangle(triangle, ids);
            if (status == MeshEditStatus::RepeatedVertex) {
                ++report_.removedTriangles;
            } else if (status == MeshEditStatus::NonmanifoldEdge) {
                if (auto split = InsertSplit(triangle, ids); !split) {
                    return split;
                }
            } else if (status != MeshEditStatus::Ok) {
                return Result<void>::Failure(ToErrorCode(status));
            }
        }

        return Result<void>::Success();
    }

    // 이미 두 삼각형이 붙은 모서리의 두 정점을 복제해 삼각형을 붙인다(UE와 같다). 그 모서리에서만
    // 떨어지고 나머지 모서리는 이어진다.
    Result<void> InsertSplit(uint32 triangle, MeshIndexTriple ids) noexcept {
        bool copied[3] = {};
        for (uint32 corner = 0; corner < 3; ++corner) {
            const uint32 next = (corner + 1) % 3;
            const uint32 edge = mesh_.FindEdge(ids[corner], ids[next]);
            if (edge != InvalidMeshId && mesh_.EdgeTriangles(edge)[1] != InvalidMeshId) {
                copied[corner] = true;
                copied[next] = true;
            }
        }

        for (uint32 corner = 0; corner < 3; ++corner) {
            if (!copied[corner]) {
                continue;
            }

            auto added = mesh_.AddVertex(mesh_.Position(ids[corner]));
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            if (auto kept = originals_.TryPushBack(ids[corner]); !kept) {
                return Result<void>::Failure(kept.Error());
            }

            ids[corner] = added.Value();
            ++report_.duplicatedVertices;
        }

        const MeshEditStatus status = mesh_.InsertTriangle(triangle, ids);
        if (status != MeshEditStatus::Ok) {
            return Result<void>::Failure(ToErrorCode(status));
        }

        ++report_.splitTriangles;
        return Result<void>::Success();
    }

    Result<void> ReadAttributes() noexcept {
        if (auto read = ReadUvs(); !read) {
            return read;
        }

        if (auto read = ReadNormals(); !read) {
            return read;
        }

        if (auto read = ReadTangents(); !read) {
            return read;
        }

        if (auto read = ReadColors(); !read) {
            return read;
        }

        if (auto read = ReadMaterials(); !read) {
            return read;
        }

        if (auto read = ReadGroupLayers(); !read) {
            return read;
        }

        return ReadWeightLayers();
    }

    uint32 FindCorner(StringView name) const noexcept {
        return source_.FindAttribute(MeshElement::Corner, name);
    }

    Result<void> ReadUvs() noexcept {
        const uint32 attribute = FindCorner(MeshAttributeName::TexCoord);
        if (attribute == MeshNoAttribute) {
            return Result<void>::Success();
        }

        // 검증이 채널을 MeshMaxTexCoords개까지만 받는다.
        static_assert(MeshMaxTexCoords <= MeshAttributes::MaxUvLayers);
        const uint32 channels = source_.AttributeInfo(attribute).channels;
        if (auto set = mesh_.Attributes().SetUvLayerCount(channels); !set) {
            return set;
        }

        for (uint32 channel = 0; channel < channels; ++channel) {
            auto read = ReadCorners(*mesh_.Attributes().UvLayer(channel), Vec2(),
                                    [&](uint32 corner) noexcept {
                                        return source_.GetVec2(attribute, channel, corner);
                                    });
            if (!read) {
                return read;
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReadNormals() noexcept {
        const uint32 attribute = FindCorner(MeshAttributeName::Normal);
        if (attribute == MeshNoAttribute) {
            return Result<void>::Success();
        }

        if (auto enabled = mesh_.Attributes().EnableNormals(); !enabled) {
            return enabled;
        }

        return ReadCorners(*mesh_.Attributes().Normals(), Vec3(), [&](uint32 corner) noexcept {
            return source_.GetVec3(attribute, 0, corner);
        });
    }

    Result<void> ReadTangents() noexcept {
        const uint32 tangents = FindCorner(MeshAttributeName::Tangent);
        const uint32 signs = FindCorner(MeshAttributeName::BinormalSign);
        if (tangents == MeshNoAttribute || signs == MeshNoAttribute) {
            return Result<void>::Success();
        }

        if (auto enabled = mesh_.Attributes().EnableTangents(); !enabled) {
            return enabled;
        }

        const Vec4 fallback(0, 0, 0, 1);
        return ReadCorners(*mesh_.Attributes().Tangents(), fallback, [&](uint32 corner) noexcept {
            const float sign = source_.GetFloat(signs, 0, corner) < 0.0f ? -1.0f : 1.0f;
            return Vec4(source_.GetVec3(tangents, 0, corner), sign);
        });
    }

    Result<void> ReadColors() noexcept {
        const uint32 attribute = FindCorner(MeshAttributeName::Color);
        if (attribute == MeshNoAttribute) {
            return Result<void>::Success();
        }

        if (auto enabled = mesh_.Attributes().EnableColors(); !enabled) {
            return enabled;
        }

        const Vec4 white(1, 1, 1, 1);
        return ReadCorners(*mesh_.Attributes().Colors(), white, [&](uint32 corner) noexcept {
            return source_.GetVec4(attribute, 0, corner);
        });
    }

    // 층 하나를 채운다. read(원본 코너)의 값이 같은 코너끼리 원소 하나를 쓴다. 유한하지 않은 값은
    // fallback이다.
    template <typename Value, typename ReadValue>
    Result<void> ReadCorners(MeshOverlay<Value>& layer, const Value& fallback,
                             const ReadValue& read) noexcept {
        Array<Value> values(mesh_.GetAllocator());
        if (auto resized = values.TryResize(source_.Count(MeshElement::Corner)); !resized) {
            return resized;
        }

        for (uint32 corner = 0; corner < values.Size(); ++corner) {
            const Value value = read(corner);
            values[corner] = value.IsFinite() ? value : fallback;
            report_.fixedValues += value.IsFinite() ? 0 : 1;
        }

        auto grouped = groups_.Build(mesh_, [&](const detail::TriangleCorner& left,
                                                const detail::TriangleCorner& right) noexcept {
            return CompareValue(values[SourceCorner(left)], values[SourceCorner(right)]);
        });
        if (!grouped) {
            return grouped;
        }

        if (auto created = layer.CreateFromCorners(groups_.Groups(), groups_.Count()); !created) {
            return created;
        }

        for (uint32 group = 0; group < groups_.Count(); ++group) {
            (void)layer.SetValue(group, values[SourceCorner(groups_.Head(group))]);
        }

        return Result<void>::Success();
    }

    Result<void> ReadMaterials() noexcept {
        if (auto enabled = mesh_.Attributes().EnableMaterialIds(); !enabled) {
            return enabled;
        }

        const Span<const uint32> polygons = source_.TrianglePolygons();
        const Span<const uint32> materials = source_.PolygonGroups();
        MeshTriangleLayer& layer = *mesh_.Attributes().MaterialIds();
        for (const uint32 triangle : mesh_.Triangles()) {
            (void)layer.Set(triangle, materials[polygons[triangle]]);
        }

        return Result<void>::Success();
    }

    Result<void> ReadGroupLayers() noexcept {
        const uint32 attribute =
            source_.FindAttribute(MeshElement::Triangle, DynamicMeshAttributeName::GroupLayers);
        // 이름만 같은 다른 형태의 속성은 우리 것이 아니다.
        if (attribute == MeshNoAttribute ||
            source_.AttributeInfo(attribute).type != MeshValueType::UInt32) {
            return Result<void>::Success();
        }

        const uint32 channels = source_.AttributeInfo(attribute).channels;
        if (auto set = mesh_.Attributes().SetGroupLayerCount(channels); !set) {
            return set;
        }

        for (uint32 channel = 0; channel < channels; ++channel) {
            const Span<const uint32> values = source_.UInt32Values(attribute, channel);
            MeshTriangleLayer& layer = *mesh_.Attributes().GroupLayer(channel);
            for (const uint32 triangle : mesh_.Triangles()) {
                (void)layer.Set(triangle, values[triangle]);
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReadWeightLayers() noexcept {
        const uint32 attribute =
            source_.FindAttribute(MeshElement::Vertex, DynamicMeshAttributeName::WeightLayers);
        if (attribute == MeshNoAttribute ||
            source_.AttributeInfo(attribute).type != MeshValueType::Float) {
            return Result<void>::Success();
        }

        const uint32 channels = source_.AttributeInfo(attribute).channels;
        if (auto set = mesh_.Attributes().SetWeightLayerCount(channels); !set) {
            return set;
        }

        const uint32 sourceCount = source_.Count(MeshElement::Vertex);
        for (uint32 channel = 0; channel < channels; ++channel) {
            const Span<const float> values = source_.FloatValues(attribute, channel);
            MeshVertexLayer& layer = *mesh_.Attributes().WeightLayer(channel);
            for (const uint32 vertex : mesh_.Vertices()) {
                const uint32 original =
                    vertex < sourceCount ? vertex : originals_[vertex - sourceCount];
                const bool finite = math::IsFinite(values[original]);
                (void)layer.Set(vertex, finite ? values[original] : 0.0f);
                report_.fixedValues += finite || vertex >= sourceCount ? 0 : 1;
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReadPolygons() noexcept {
        MeshAttributes& attributes = mesh_.Attributes();
        const uint32 index = attributes.GroupLayerCount();
        if (auto set = attributes.SetGroupLayerCount(index + 1); !set) {
            return set;
        }

        const Span<const uint32> polygons = source_.TrianglePolygons();
        for (const uint32 triangle : mesh_.Triangles()) {
            (void)attributes.GroupLayer(index)->Set(triangle, polygons[triangle]);
        }

        report_.polygonLayer = index;
        return Result<void>::Success();
    }

    const MeshSource& source_;
    DynamicMesh& mesh_;
    MeshReadReport report_;
    // 복제한 정점마다 원본의 정점이다.
    Array<uint32> originals_;
    detail::CornerGroups groups_;
};

} // namespace

Result<void> ReadMeshSource(const MeshSource& source, const MeshReadOptions& options,
                            DynamicMesh& mesh, MeshReadReport& report,
                            MeshDiagnostic* failure) noexcept {
    MeshValidateOptions validation;
    validation.scratch = &mesh.GetAllocator();
    if (auto valid = ValidateMeshSource(source, validation, failure); !valid) {
        return valid;
    }

    DynamicMesh built(mesh.GetAllocator());
    MeshSourceReader reader(source, built);
    if (auto read = reader.Read(options); !read) {
        return read;
    }

    mesh = Move(built);
    report = reader.Report();
    return Result<void>::Success();
}

} // namespace rocks

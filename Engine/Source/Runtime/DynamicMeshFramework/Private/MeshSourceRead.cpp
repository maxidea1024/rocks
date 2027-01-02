// MeshSource를 DynamicMesh로 옮기기다(Docs/Design/DynamicMesh 5.6.2절).
#include "CornerGroups.h"

#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMeshFramework/MeshSourceConversion.h>
#include <MeshSource/MeshSource.h>
#include <MeshSource/MeshSourceValidation.h>

namespace rocks {

namespace {

// 유한하지 않은 값을 고친다(SanitizeMeshSource와 같은 규칙). 고쳤으면 참이다.
bool FixUv(Vec2& value) noexcept {
    const Vec2 kept(math::IsFinite(value.x) ? value.x : 0.0f,
                    math::IsFinite(value.y) ? value.y : 0.0f);
    const bool fixed = !value.IsFinite();
    value = kept;
    return fixed;
}

bool FixNormal(Vec3& value) noexcept {
    if (value.IsFinite()) {
        return false;
    }

    value = Vec3();
    return true;
}

// 앞의 셋이 접선이고 w가 종법선의 부호다. 둘은 따로 고친다.
bool FixTangent(Vec4& value) noexcept {
    const Vec3 direction(value.x, value.y, value.z);
    const bool fixed = !value.IsFinite();
    value = Vec4(direction.IsFinite() ? direction : Vec3(), value.w < 0.0f ? -1.0f : 1.0f);
    return fixed;
}

bool FixColor(Vec4& value) noexcept {
    if (value.IsFinite()) {
        return false;
    }

    value = Vec4(1, 1, 1, 1);
    return true;
}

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
          groups_(mesh.GetAllocator()), sectors_(mesh.GetAllocator()), ring_(mesh.GetAllocator()) {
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

    // 이미 두 삼각형이 붙은 모서리의 두 정점을 복제해 삼각형을 붙인다(UE와 같다). 세 모서리가 모두
    // 복제한 정점에 닿으므로 이 삼각형은 이웃에서 통째로 떨어진다.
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

        if (auto read = ReadWeightLayers(); !read) {
            return read;
        }

        return ReadNamedLayers();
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
            auto read = ReadCorners(*mesh_.Attributes().UvLayer(channel), FixUv,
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
        auto hard = ReadSectors();
        if (!hard) {
            return Result<void>::Failure(hard.Error());
        }

        if (attribute == MeshNoAttribute && !hard.Value()) {
            return Result<void>::Success();
        }

        if (auto enabled = mesh_.Attributes().EnableNormals(); !enabled) {
            return enabled;
        }

        const auto read = [&](uint32 corner) noexcept {
            return attribute == MeshNoAttribute ? Vec3() : source_.GetVec3(attribute, 0, corner);
        };
        return ReadCorners(*mesh_.Attributes().Normals(), FixNormal, read,
                           hard.Value() ? sectors_.Data() : nullptr);
    }

    // 딱딱한 모서리(IsHard)가 나누는 조각을 코너마다 sectors_에 적는다. 정점 둘레에서 딱딱하지 않은
    // 모서리로 이어진 삼각형이 한 조각이다. 딱딱한 모서리에 닿지 않는 코너는 0이다. 딱딱한 모서리가
    // 하나라도 있으면 참이다.
    Result<bool> ReadSectors() noexcept {
        const uint32 attribute =
            source_.FindAttribute(MeshElement::Edge, MeshAttributeName::IsHard);
        if (attribute == MeshNoAttribute) {
            return Result<bool>::Success(false);
        }

        Array<bool> hard(mesh_.GetAllocator());
        if (auto resized = hard.TryResize(mesh_.EdgeIdLimit()); !resized) {
            return Result<bool>::Failure(resized.Error());
        }

        // 복제한 정점의 모서리는 경계라 나눌 이웃이 없다.
        const Span<const uint8> values = source_.BoolValues(attribute, 0);
        bool any = false;
        for (uint32 edge = 0; edge < values.Size(); ++edge) {
            const MeshEdgeVertices ends = source_.Edges()[edge];
            const uint32 found =
                values[edge] != 0 ? mesh_.FindEdge(ends.first, ends.second) : InvalidMeshId;
            if (found != InvalidMeshId && !mesh_.IsBoundaryEdge(found)) {
                hard[found] = true;
                any = true;
            }
        }

        if (!any) {
            return Result<bool>::Success(false);
        }

        if (auto resized = sectors_.TryResize(usize{mesh_.TriangleIdLimit()} * 3); !resized) {
            return Result<bool>::Failure(resized.Error());
        }

        for (const uint32 vertex : mesh_.Vertices()) {
            bool touched = false;
            for (const uint32 edge : mesh_.VertexEdges(vertex)) {
                touched = touched || hard[edge];
            }

            if (auto split = touched ? SplitSectors(vertex, hard) : Result<void>::Success();
                !split) {
                return Result<bool>::Failure(split.Error());
            }
        }

        return Result<bool>::Success(true);
    }

    uint32& SectorOf(uint32 triangle, uint32 vertex) noexcept {
        return sectors_[usize{triangle} * 3 + mesh_.TriangleVertices(triangle).IndexOf(vertex)];
    }

    Result<void> SplitSectors(uint32 vertex, const Array<bool>& hard) noexcept {
        uint32 sector = 0;
        for (const uint32 start : mesh_.VertexTriangles(vertex)) {
            if (SectorOf(start, vertex) != 0) {
                continue;
            }

            SectorOf(start, vertex) = ++sector;
            ring_.Clear();
            if (auto added = ring_.TryPushBack(start); !added) {
                return Result<void>::Failure(added.Error());
            }

            while (!ring_.IsEmpty()) {
                const uint32 triangle = ring_.Last();
                (void)ring_.TryPopBack();
                for (const uint32 edge : mesh_.TriangleEdges(triangle).ids) {
                    const uint32 next = mesh_.OtherTriangle(edge, triangle);
                    if (next == InvalidMeshId || hard[edge] ||
                        !mesh_.EdgeVertices(edge).Contains(vertex) || SectorOf(next, vertex) != 0) {
                        continue;
                    }

                    SectorOf(next, vertex) = sector;
                    if (auto added = ring_.TryPushBack(next); !added) {
                        return Result<void>::Failure(added.Error());
                    }
                }
            }
        }

        return Result<void>::Success();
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

        return ReadCorners(*mesh_.Attributes().Tangents(), FixTangent, [&](uint32 corner) noexcept {
            return Vec4(source_.GetVec3(tangents, 0, corner), source_.GetFloat(signs, 0, corner));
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

        return ReadCorners(*mesh_.Attributes().Colors(), FixColor, [&](uint32 corner) noexcept {
            return source_.GetVec4(attribute, 0, corner);
        });
    }

    // 층 하나를 채운다. read(원본 코너)의 값이 같은 코너끼리 원소 하나를 쓴다. fix(값)는 값을
    // 고치고 고쳤으면 참을 준다. sectors를 주면 그 값도 같아야 원소를 나눠 쓴다.
    template <typename Value, typename ReadValue>
    Result<void> ReadCorners(MeshOverlay<Value>& layer, bool (*fix)(Value&) noexcept,
                             const ReadValue& read, const uint32* sectors = nullptr) noexcept {
        Array<Value> values(mesh_.GetAllocator());
        if (auto resized = values.TryResize(source_.Count(MeshElement::Corner)); !resized) {
            return resized;
        }

        for (uint32 corner = 0; corner < values.Size(); ++corner) {
            values[corner] = read(corner);
            report_.fixedValues += fix(values[corner]) ? 1 : 0;
        }

        auto grouped = groups_.Build(mesh_, [&](const detail::TriangleCorner& left,
                                                const detail::TriangleCorner& right) noexcept {
            const int32 difference =
                CompareValue(values[SourceCorner(left)], values[SourceCorner(right)]);
            if (difference != 0 || sectors == nullptr) {
                return difference;
            }

            const uint32 first = sectors[left.Index()];
            const uint32 second = sectors[right.Index()];
            return first < second ? -1 : (second < first ? 1 : 0);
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
                const uint32 original = SourceVertex(vertex);
                const bool finite = math::IsFinite(values[original]);
                (void)layer.Set(vertex, finite ? values[original] : 0.0f);
                report_.fixedValues += finite || vertex >= sourceCount ? 0 : 1;
            }
        }

        return Result<void>::Success();
    }

    // 메시의 정점이 온 원본의 정점이다.
    uint32 SourceVertex(uint32 vertex) const noexcept {
        const uint32 count = source_.Count(MeshElement::Vertex);
        return vertex < count ? vertex : originals_[vertex - count];
    }

    // 스킨 가중치와 morph다. 이름은 접두 뒤의 글자다.
    Result<void> ReadNamedLayers() noexcept {
        for (uint32 attribute = 0; attribute < source_.AttributeCount(); ++attribute) {
            const MeshAttributeInfo info = source_.AttributeInfo(attribute);
            if (info.element != MeshElement::Vertex) {
                continue;
            }

            auto read = Result<void>::Success();
            if (info.type == MeshValueType::BoneInfluences) {
                if (EqualsIgnoringAsciiCase(info.name, MeshAttributeName::SkinWeights)) {
                    read = ReadSkinLayer(attribute, StringView());
                } else if (MatchesMeshAttributePrefix(info.name,
                                                      MeshAttributeName::SkinWeightsPrefix)) {
                    read = ReadSkinLayer(attribute,
                                         After(info.name, MeshAttributeName::SkinWeightsPrefix));
                }
            } else if (info.type == MeshValueType::SparseVec3 &&
                       MatchesMeshAttributePrefix(info.name, MeshAttributeName::MorphPrefix)) {
                read = ReadMorphLayer(attribute, After(info.name, MeshAttributeName::MorphPrefix));
            }

            if (!read) {
                return read;
            }
        }

        return Result<void>::Success();
    }

    static StringView After(StringView name, StringView prefix) noexcept {
        return StringView(name.Data() + prefix.ByteCount(), name.ByteCount() - prefix.ByteCount());
    }

    Result<void> ReadSkinLayer(uint32 attribute, StringView name) noexcept {
        auto index = mesh_.Attributes().AddSkinLayer(name);
        if (!index) {
            return Result<void>::Failure(index.Error());
        }

        // 검증이 정점마다 본 MeshMaxSourceInfluences개까지만 받는다.
        static_assert(MeshMaxSourceInfluences <= MeshBoneWeights::MaxCount);
        static_assert(BoneWeightTotal == MeshBoneWeights::Total);
        MeshSkinLayer& layer = *mesh_.Attributes().SkinLayer(index.Value());
        for (const uint32 vertex : mesh_.Vertices()) {
            MeshBoneWeight items[MeshMaxSourceInfluences];
            uint32 count = 0;
            uint32 total = 0;
            for (const BoneInfluence& influence :
                 source_.Influences(attribute, SourceVertex(vertex))) {
                items[count++] = {influence.boneIndex, influence.weight};
                total += influence.weight;
            }

            (void)layer.Set(vertex,
                            MeshBoneWeights::From(Span<const MeshBoneWeight>(items, count)));
            const bool broken = count != 0 && total != BoneWeightTotal;
            report_.fixedValues += broken && IsOriginal(vertex) ? 1 : 0;
        }

        return Result<void>::Success();
    }

    Result<void> ReadMorphLayer(uint32 attribute, StringView name) noexcept {
        auto index = mesh_.Attributes().AddMorphLayer(name);
        if (!index) {
            return Result<void>::Failure(index.Error());
        }

        MeshMorphLayer& layer = *mesh_.Attributes().MorphLayer(index.Value());
        for (const MeshSparseVec3& item : source_.SparseValues(attribute)) {
            const bool finite = item.value.IsFinite();
            (void)layer.Set(item.index, finite ? item.value : Vec3());
            report_.fixedValues += finite ? 0 : 1;
        }

        for (const uint32 vertex : mesh_.Vertices()) {
            if (!IsOriginal(vertex)) {
                (void)layer.Set(vertex, layer.Get(SourceVertex(vertex)));
            }
        }

        return Result<void>::Success();
    }

    bool IsOriginal(uint32 vertex) const noexcept {
        return vertex < source_.Count(MeshElement::Vertex);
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
    // 코너마다 딱딱한 모서리가 나누는 조각이다(ReadSectors).
    Array<uint32> sectors_;
    // 정점 하나의 삼각형이다. 정점마다 다시 쓴다.
    Array<uint32> ring_;
};

} // namespace

Result<void> ReadMaterialSlotNames(const MeshSource& source, Array<StringView>& names) noexcept {
    const uint32 attribute =
        source.FindAttribute(MeshElement::PolygonGroup, MeshAttributeName::MaterialSlotName);
    const uint32 count = attribute == MeshNoAttribute ? 0 : source.Count(MeshElement::PolygonGroup);
    if (auto reserved = names.TryReserve(count); !reserved) {
        return reserved;
    }

    names.Clear();
    for (uint32 group = 0; group < count; ++group) {
        const bool added = names.TryPushBack(source.NameValue(attribute, 0, group)).IsOk();
        ROCKS_ASSERT(added);
    }

    return Result<void>::Success();
}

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

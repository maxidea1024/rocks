// 변환이 잃는 원본 속성을 다시 옮기기다(Docs/Design/MeshModeling 3.1절).
#include <Base/InitializerList.h>
#include <Core/Text/Name.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshAttributes.h>
#include <DynamicMeshFramework/MeshReadOptions.h>
#include <DynamicMeshFramework/MeshReadReport.h>
#include <DynamicMeshFramework/MeshSourceCarry.h>
#include <DynamicMeshFramework/MeshSourceConversion.h>
#include <MeshSource/MeshSource.h>
#include <MeshSource/MeshTopologyIndex.h>

namespace rocks {

namespace {

// 층으로 옮기는 속성이다. 도구가 층을 지웠을 수 있으므로 written에 없어도 옮기지 않는다.
bool IsConverted(const MeshAttributeInfo& info) noexcept {
    const auto named = [&](StringView name) noexcept { return NameTextEquals(info.name, name); };
    switch (info.element) {
    case MeshElement::Vertex:
        return (info.type == MeshValueType::Float &&
                named(DynamicMeshAttributeName::WeightLayers)) ||
               named(MeshAttributeName::SkinWeights) ||
               MatchesMeshAttributePrefix(info.name, MeshAttributeName::SkinWeightsPrefix) ||
               MatchesMeshAttributePrefix(info.name, MeshAttributeName::MorphPrefix);
    case MeshElement::Corner:
        return named(MeshAttributeName::TexCoord) || named(MeshAttributeName::Normal) ||
               named(MeshAttributeName::Tangent) || named(MeshAttributeName::BinormalSign) ||
               named(MeshAttributeName::Color);
    case MeshElement::Edge:
        return named(MeshAttributeName::IsHard);
    case MeshElement::Triangle:
        return info.type == MeshValueType::UInt32 && named(DynamicMeshAttributeName::GroupLayers);
    case MeshElement::PolygonGroup:
        return named(MeshAttributeName::MaterialSlotName);
    default:
        return false;
    }
}

class AttributeCarrier {
public:
    AttributeCarrier(const MeshSource& original, const DynamicMesh& mesh,
                     MeshSource& written) noexcept
        : original_(original), mesh_(mesh), written_(written), before_(written.GetAllocator()),
          edges_(written.GetAllocator()),
          sources_{Array<uint32>(written.GetAllocator()), Array<uint32>(written.GetAllocator()),
                   Array<uint32>(written.GetAllocator()), Array<uint32>(written.GetAllocator()),
                   Array<uint32>(written.GetAllocator()), Array<uint32>(written.GetAllocator())} {
    }

    Result<void> Carry(Array<uint32>& lost) noexcept {
        bool wanted = false;
        for (uint32 attribute = 0; attribute < original_.AttributeCount(); ++attribute) {
            wanted = wanted || !IsConverted(original_.AttributeInfo(attribute));
        }

        if (!wanted) {
            return Result<void>::Success();
        }

        if (auto mapped = MapElements(); !mapped) {
            return mapped;
        }

        for (uint32 attribute = 0; attribute < original_.AttributeCount(); ++attribute) {
            const MeshAttributeInfo info = original_.AttributeInfo(attribute);
            if (IsConverted(info) || (IsMorphNormal(info) && !KeepsMorph(info.name))) {
                continue;
            }

            auto carried = CarryOne(attribute, info);
            if (!carried) {
                return Result<void>::Failure(carried.Error());
            }

            if (!carried.Value() && mesh_.TriangleCount() > 0) {
                if (auto pushed = lost.TryPushBack(attribute); !pushed) {
                    return pushed;
                }
            }
        }

        return Result<void>::Success();
    }

private:
    Array<uint32>& Sources(MeshElement element) noexcept {
        return sources_[static_cast<usize>(element) - static_cast<usize>(MeshElement::Vertex)];
    }

    // written의 요소마다 값을 가져올 original의 요소를 정한다. 없으면 MeshNoIndex다. written의
    // 요소는 WriteMeshSource가 mesh를 도는 차례로 더한 것이다.
    Result<void> MapElements() noexcept {
        if (written_.Count(MeshElement::Vertex) != mesh_.VertexCount() ||
            written_.Count(MeshElement::Edge) != mesh_.EdgeCount() ||
            written_.Count(MeshElement::Triangle) != mesh_.TriangleCount() ||
            written_.Count(MeshElement::Polygon) != mesh_.TriangleCount() ||
            written_.Count(MeshElement::Corner) != mesh_.TriangleCount() * 3) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        MeshReadReport report;
        if (auto read = ReadMeshSource(original_, {}, before_, report); !read) {
            return read;
        }

        if (auto built = edges_.Build(original_); !built) {
            return built;
        }

        for (const MeshElement element :
             {MeshElement::Vertex, MeshElement::Corner, MeshElement::Edge, MeshElement::Polygon,
              MeshElement::Triangle, MeshElement::PolygonGroup}) {
            Array<uint32>& sources = Sources(element);
            if (auto sized = sources.TryResize(written_.Count(element)); !sized) {
                return sized;
            }

            for (uint32& source : sources) {
                source = MeshNoIndex;
            }
        }

        MapTriangles();
        MapEdges();
        Array<uint32>& groups = Sources(MeshElement::PolygonGroup);
        for (uint32 group = 0;
             group < groups.Size() && group < original_.Count(MeshElement::PolygonGroup); ++group) {
            groups[group] = group;
        }

        return Result<void>::Success();
    }

    void MapTriangles() noexcept {
        uint32 index = 0;
        sameTriangles_ = mesh_.TriangleCount() == before_.TriangleCount();
        for (const uint32 triangle : mesh_.Triangles()) {
            uint32 corners[3] = {};
            if (MatchTriangle(triangle, corners)) {
                Sources(MeshElement::Triangle)[index] = triangle;
                Sources(MeshElement::Polygon)[index] = original_.TrianglePolygons()[triangle];
                for (uint32 corner = 0; corner < 3; ++corner) {
                    const uint32 from =
                        original_.TriangleCorners()[triangle].corners[corners[corner]];
                    const uint32 to = index * 3 + corner;
                    Sources(MeshElement::Corner)[to] = from;
                    Sources(MeshElement::Vertex)[written_.CornerVertices()[to]] =
                        original_.CornerVertices()[from];
                    sameTriangles_ = sameTriangles_ && corners[corner] == corner;
                }
            } else {
                sameTriangles_ = false;
            }

            ++index;
        }
    }

    // triangle이 읽은 직후와 같은 정점을 쓰는지다. corners는 꼭짓점마다 그때의 자리다.
    bool MatchTriangle(uint32 triangle, uint32 (&corners)[3]) const noexcept {
        if (!before_.IsTriangle(triangle)) {
            return false;
        }

        const MeshIndexTriple now = mesh_.TriangleVertices(triangle);
        const MeshIndexTriple old = before_.TriangleVertices(triangle);
        for (uint32 corner = 0; corner < 3; ++corner) {
            uint32 found = 0;
            while (found < 3 && old[found] != now[corner]) {
                ++found;
            }

            if (found == 3) {
                return false;
            }

            corners[corner] = found;
        }

        return true;
    }

    void MapEdges() noexcept {
        // 남은 삼각형에 붙은 모서리는 두 끝의 원본 정점을 잇는 모서리다.
        const Span<const uint32> vertices = Sources(MeshElement::Vertex).View();
        uint32 index = 0;
        for (const uint32 edge : mesh_.Edges()) {
            const MeshEdgeVertices ends = written_.Edges()[index];
            const MeshIndexPair triangles = mesh_.EdgeTriangles(edge);
            uint32 corners[3] = {};
            const bool kept =
                MatchTriangle(triangles[0], corners) ||
                (triangles[1] != InvalidMeshId && MatchTriangle(triangles[1], corners));
            if (kept) {
                Sources(MeshElement::Edge)[index] =
                    edges_.FindEdge(vertices[ends.first], vertices[ends.second]);
            }

            ++index;
        }
    }

    static bool IsMorphNormal(const MeshAttributeInfo& info) noexcept {
        return info.element == MeshElement::Corner &&
               MatchesMeshAttributePrefix(info.name, MeshAttributeName::MorphNormalPrefix);
    }

    // 법선 차이를 다시 써도 되는지다. 차이는 법선과 morph에서 나온 값이라 둘 다 그대로여야 한다.
    bool KeepsMorph(StringView attribute) const noexcept {
        constexpr usize PrefixBytes = MeshAttributeName::MorphNormalPrefix.ByteCount();
        const StringView name =
            attribute.SliceBytes(PrefixBytes, attribute.ByteCount() - PrefixBytes);
        const MeshAttributes& now = mesh_.Attributes();
        const MeshAttributes& old = before_.Attributes();
        const uint32 nowLayer = now.FindMorphLayer(name);
        const uint32 oldLayer = old.FindMorphLayer(name);
        if (!sameTriangles_ || nowLayer == InvalidMeshId || oldLayer == InvalidMeshId ||
            !SameNormals(now.Normals(), old.Normals())) {
            return false;
        }

        for (const uint32 vertex : mesh_.Vertices()) {
            if (!before_.IsVertex(vertex) ||
                now.MorphLayer(nowLayer)->Get(vertex) != old.MorphLayer(oldLayer)->Get(vertex)) {
                return false;
            }
        }

        return true;
    }

    bool SameNormals(const MeshNormalOverlay* now, const MeshNormalOverlay* old) const noexcept {
        if (now == nullptr || old == nullptr) {
            return now == old;
        }

        for (const uint32 triangle : mesh_.Triangles()) {
            if (now->IsTriangleSet(triangle) != old->IsTriangleSet(triangle)) {
                return false;
            }

            if (!now->IsTriangleSet(triangle)) {
                continue;
            }

            const MeshIndexTriple nowElements = now->TriangleElements(triangle);
            const MeshIndexTriple oldElements = old->TriangleElements(triangle);
            for (uint32 corner = 0; corner < 3; ++corner) {
                if (now->GetValue(nowElements[corner]) != old->GetValue(oldElements[corner])) {
                    return false;
                }
            }
        }

        return true;
    }

    // 속성 하나를 옮긴다. 값을 하나라도 옮겼으면 참이다.
    Result<bool> CarryOne(uint32 attribute, const MeshAttributeInfo& info) noexcept {
        auto added = written_.AddAttribute(info.element, info.name, info.type, info.channels);
        if (!added) {
            return Result<bool>::Failure(added.Error());
        }

        const Span<const uint32> sources = Sources(info.element).View();
        bool carried = false;
        for (uint32 index = 0; index < sources.Size(); ++index) {
            if (sources[index] == MeshNoIndex) {
                continue;
            }

            carried = true;
            for (uint32 channel = 0; channel < info.channels; ++channel) {
                if (auto copied = CopyValue(info.type, attribute, added.Value(), channel,
                                            sources[index], index);
                    !copied) {
                    return Result<bool>::Failure(copied.Error());
                }
            }
        }

        return Result<bool>::Success(carried);
    }

    Result<void> CopyValue(MeshValueType type, uint32 fromAttribute, uint32 toAttribute,
                           uint32 channel, uint32 from, uint32 to) noexcept {
        switch (type) {
        case MeshValueType::Float:
            written_.SetFloat(toAttribute, channel, to,
                              original_.GetFloat(fromAttribute, channel, from));
            break;
        case MeshValueType::Vec2:
            written_.SetVec2(toAttribute, channel, to,
                             original_.GetVec2(fromAttribute, channel, from));
            break;
        case MeshValueType::Vec3:
            written_.SetVec3(toAttribute, channel, to,
                             original_.GetVec3(fromAttribute, channel, from));
            break;
        case MeshValueType::Vec4:
            written_.SetVec4(toAttribute, channel, to,
                             original_.GetVec4(fromAttribute, channel, from));
            break;
        case MeshValueType::UInt32:
            written_.UInt32Values(toAttribute, channel)[to] =
                original_.UInt32Values(fromAttribute, channel)[from];
            break;
        case MeshValueType::Bool:
            written_.BoolValues(toAttribute, channel)[to] =
                original_.BoolValues(fromAttribute, channel)[from];
            break;
        case MeshValueType::Name:
            return written_.SetNameValue(toAttribute, channel, to,
                                         original_.NameValue(fromAttribute, channel, from));
        case MeshValueType::BoneInfluences:
            return written_.SetInfluences(toAttribute, to,
                                          original_.Influences(fromAttribute, from));
        case MeshValueType::SparseVec3:
            return written_.SetSparseValue(toAttribute, to,
                                           original_.SparseValue(fromAttribute, from));
        default:
            break;
        }

        return Result<void>::Success();
    }

    const MeshSource& original_;
    const DynamicMesh& mesh_;
    MeshSource& written_;
    // original을 읽은 직후의 메시다.
    DynamicMesh before_;
    MeshTopologyIndex edges_;
    // 요소 종류마다, written의 요소가 값을 가져올 original의 요소다.
    Array<uint32> sources_[MeshElementKindCount];
    bool sameTriangles_ = false;
};

} // namespace

Result<void> CarryMeshSourceAttributes(const MeshSource& original, const DynamicMesh& mesh,
                                       MeshSource& written, Array<uint32>& lost) noexcept {
    lost.Clear();
    return AttributeCarrier(original, mesh, written).Carry(lost);
}

} // namespace rocks

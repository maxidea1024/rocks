// DynamicMesh를 MeshSource로 옮기기다(Docs/Design/DynamicMesh 5.6.2절).
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMeshFramework/MeshSourceConversion.h>
#include <MeshSource/MeshSource.h>

namespace rocks {

namespace {

class MeshSourceWriter {
public:
    MeshSourceWriter(const DynamicMesh& mesh, const MeshWriteOptions& options,
                     MeshSource& source) noexcept
        : mesh_(mesh), attributes_(mesh.Attributes()), options_(options), source_(source),
          vertices_(source.GetAllocator()) {
    }

    Result<void> Write() noexcept {
        if (auto written = WriteVertices(); !written) {
            return written;
        }

        if (auto written = WriteMaterials(); !written) {
            return written;
        }

        if (auto written = WriteTriangles(); !written) {
            return written;
        }

        if (auto written = WriteUvs(); !written) {
            return written;
        }

        if (auto written = WriteNormals(); !written) {
            return written;
        }

        if (auto written = WriteTangents(); !written) {
            return written;
        }

        if (auto written = WriteColors(); !written) {
            return written;
        }

        if (auto written = WriteGroupLayers(); !written) {
            return written;
        }

        if (auto written = WriteWeightLayers(); !written) {
            return written;
        }

        if (auto written = WriteSkinLayers(); !written) {
            return written;
        }

        return WriteMorphLayers();
    }

private:
    Result<void> WriteVertices() noexcept {
        if (auto resized = vertices_.TryResize(mesh_.VertexIdLimit()); !resized) {
            return resized;
        }

        for (const uint32 vertex : mesh_.Vertices()) {
            const Vec3 position(mesh_.Position(vertex));
            if (!position.IsFinite()) {
                return Result<void>::Failure(ErrorCode::Overflow);
            }

            auto added = source_.AddVertex(position);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            vertices_[vertex] = added.Value();
        }

        for (const uint32 edge : mesh_.Edges()) {
            const MeshIndexPair ends = mesh_.EdgeVertices(edge);
            if (auto added = source_.AddEdge(vertices_[ends[0]], vertices_[ends[1]]); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        return Result<void>::Success();
    }

    uint32 MaterialOf(uint32 triangle) const noexcept {
        const MeshTriangleLayer* const materials = attributes_.MaterialIds();
        return materials == nullptr ? 0 : materials->Get(triangle);
    }

    Result<void> WriteMaterials() noexcept {
        const Span<const StringView> names = options_.materialSlotNames;
        usize count = names.Size();
        for (const uint32 triangle : mesh_.Triangles()) {
            const usize needed = usize{MaterialOf(triangle)} + 1;
            count = needed > count ? needed : count;
        }

        // 하나씩 더하다가 상한에 걸리기 전에 알린다.
        if (count > MeshMaxPolygonGroups) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        for (usize group = 0; group < count; ++group) {
            if (auto added = source_.AddPolygonGroup(); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        if (names.IsEmpty()) {
            return Result<void>::Success();
        }

        auto attribute = source_.AddAttribute(
            MeshElement::PolygonGroup, MeshAttributeName::MaterialSlotName, MeshValueType::Name, 1);
        if (!attribute) {
            return Result<void>::Failure(attribute.Error());
        }

        for (uint32 group = 0; group < names.Size(); ++group) {
            if (auto set = source_.SetNameValue(attribute.Value(), 0, group, names[group]); !set) {
                return set;
            }
        }

        return Result<void>::Success();
    }

    Result<void> WriteTriangles() noexcept {
        // 코너는 삼각형마다 셋을 새로 만든다. 값이 같아도 나눠 쓰지 않는다: 정적 메시 빌드가 접선과
        // 라이트맵 UV를 코너마다 쓰므로, 나눠 쓰면 마지막 삼각형의 값이 다른 삼각형에도 남는다.
        for (const uint32 triangle : mesh_.Triangles()) {
            const MeshIndexTriple corners = mesh_.TriangleVertices(triangle);
            uint32 ids[3] = {};
            for (uint32 corner = 0; corner < 3; ++corner) {
                auto added = source_.AddCorner(vertices_[corners[corner]]);
                if (!added) {
                    return Result<void>::Failure(added.Error());
                }

                ids[corner] = added.Value();
            }

            auto polygon = source_.AddPolygon(ids, MaterialOf(triangle));
            if (!polygon) {
                return Result<void>::Failure(polygon.Error());
            }

            if (auto added = source_.AddTriangle(ids[0], ids[1], ids[2], polygon.Value()); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        return Result<void>::Success();
    }

    Result<uint32> AddCornerAttribute(StringView name, MeshValueType type,
                                      uint32 channels) noexcept {
        return source_.AddAttribute(MeshElement::Corner, name, type, static_cast<uint8>(channels));
    }

    // 값이 있는 코너마다 write(코너, 값)을 부른다. 없는 코너는 원본의 기본값으로 남는다.
    template <typename Value, typename WriteValue>
    void ForEachCorner(const MeshOverlay<Value>& layer, const WriteValue& write) const noexcept {
        // 코너는 삼각형을 도는 차례대로 셋씩 더했다.
        uint32 first = 0;
        for (const uint32 triangle : mesh_.Triangles()) {
            if (layer.IsTriangleSet(triangle)) {
                const MeshIndexTriple elements = layer.TriangleElements(triangle);
                for (uint32 corner = 0; corner < 3; ++corner) {
                    write(first + corner, layer.GetValue(elements[corner]));
                }
            }

            first += 3;
        }
    }

    Result<void> WriteUvs() noexcept {
        const uint32 layers = attributes_.UvLayerCount();
        if (layers == 0) {
            return Result<void>::Success();
        }

        static_assert(MeshAttributes::MaxUvLayers <= MeshMaxTexCoords);
        auto attribute =
            AddCornerAttribute(MeshAttributeName::TexCoord, MeshValueType::Vec2, layers);
        if (!attribute) {
            return Result<void>::Failure(attribute.Error());
        }

        for (uint32 layer = 0; layer < layers; ++layer) {
            ForEachCorner(*attributes_.UvLayer(layer),
                          [&](uint32 corner, const Vec2& value) noexcept {
                              source_.SetVec2(attribute.Value(), layer, corner, value);
                          });
        }

        return Result<void>::Success();
    }

    Result<void> WriteNormals() noexcept {
        const MeshNormalOverlay* const normals = attributes_.Normals();
        if (normals == nullptr) {
            return Result<void>::Success();
        }

        auto attribute = AddCornerAttribute(MeshAttributeName::Normal, MeshValueType::Vec3, 1);
        if (!attribute) {
            return Result<void>::Failure(attribute.Error());
        }

        ForEachCorner(*normals, [&](uint32 corner, const Vec3& value) noexcept {
            source_.SetVec3(attribute.Value(), 0, corner, value);
        });

        auto hard = source_.AddAttribute(MeshElement::Edge, MeshAttributeName::IsHard,
                                         MeshValueType::Bool, 1);
        if (!hard) {
            return Result<void>::Failure(hard.Error());
        }

        // 모서리는 도는 차례대로 더했다.
        const Span<uint8> values = source_.BoolValues(hard.Value(), 0);
        usize index = 0;
        for (const uint32 edge : mesh_.Edges()) {
            values[index++] = normals->IsSeamEdge(edge) ? 1 : 0;
        }

        return Result<void>::Success();
    }

    Result<void> WriteTangents() noexcept {
        const MeshTangentOverlay* const tangents = attributes_.Tangents();
        if (tangents == nullptr) {
            return Result<void>::Success();
        }

        auto directions = AddCornerAttribute(MeshAttributeName::Tangent, MeshValueType::Vec3, 1);
        if (!directions) {
            return Result<void>::Failure(directions.Error());
        }

        auto signs = AddCornerAttribute(MeshAttributeName::BinormalSign, MeshValueType::Float, 1);
        if (!signs) {
            return Result<void>::Failure(signs.Error());
        }

        ForEachCorner(*tangents, [&](uint32 corner, const Vec4& value) noexcept {
            source_.SetVec3(directions.Value(), 0, corner, Vec3(value.x, value.y, value.z));
            source_.SetFloat(signs.Value(), 0, corner, value.w);
        });
        return Result<void>::Success();
    }

    Result<void> WriteColors() noexcept {
        const MeshColorOverlay* const colors = attributes_.Colors();
        if (colors == nullptr) {
            return Result<void>::Success();
        }

        auto attribute = AddCornerAttribute(MeshAttributeName::Color, MeshValueType::Vec4, 1);
        if (!attribute) {
            return Result<void>::Failure(attribute.Error());
        }

        ForEachCorner(*colors, [&](uint32 corner, const Vec4& value) noexcept {
            source_.SetVec4(attribute.Value(), 0, corner, value);
        });
        return Result<void>::Success();
    }

    // 층마다 채널 하나인 속성을 더한다.
    Result<uint32> AddLayerAttribute(MeshElement element, StringView name, MeshValueType type,
                                     uint32 layers) noexcept {
        if (layers > NumericLimits<uint8>::Max()) {
            return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
        }

        return source_.AddAttribute(element, name, type, static_cast<uint8>(layers));
    }

    Result<void> WriteGroupLayers() noexcept {
        const uint32 layers = attributes_.GroupLayerCount();
        if (layers == 0) {
            return Result<void>::Success();
        }

        auto attribute =
            AddLayerAttribute(MeshElement::Triangle, DynamicMeshAttributeName::GroupLayers,
                              MeshValueType::UInt32, layers);
        if (!attribute) {
            return Result<void>::Failure(attribute.Error());
        }

        for (uint32 layer = 0; layer < layers; ++layer) {
            const Span<uint32> values = source_.UInt32Values(attribute.Value(), layer);
            usize index = 0;
            for (const uint32 triangle : mesh_.Triangles()) {
                values[index++] = attributes_.GroupLayer(layer)->Get(triangle);
            }
        }

        return Result<void>::Success();
    }

    Result<void> WriteWeightLayers() noexcept {
        const uint32 layers = attributes_.WeightLayerCount();
        if (layers == 0) {
            return Result<void>::Success();
        }

        auto attribute =
            AddLayerAttribute(MeshElement::Vertex, DynamicMeshAttributeName::WeightLayers,
                              MeshValueType::Float, layers);
        if (!attribute) {
            return Result<void>::Failure(attribute.Error());
        }

        for (uint32 layer = 0; layer < layers; ++layer) {
            const Span<float> values = source_.FloatValues(attribute.Value(), layer);
            for (const uint32 vertex : mesh_.Vertices()) {
                values[vertices_[vertex]] = attributes_.WeightLayer(layer)->Get(vertex);
            }
        }

        return Result<void>::Success();
    }

    // 엔진 접두 이름의 정점 속성을 더한다. name이 비면 alone이 속성의 이름이다.
    Result<uint32> AddNamedAttribute(StringView prefix, StringView name, StringView alone,
                                     MeshValueType type) noexcept {
        String full(source_.GetAllocator());
        auto built = full.TryAssign(name.IsEmpty() ? alone : prefix);
        if (built) {
            built = full.TryAppend(name);
        }

        return built ? source_.AddAttribute(MeshElement::Vertex, full.View(), type, 1)
                     : Result<uint32>::Failure(built.Error());
    }

    Result<void> WriteSkinLayers() noexcept {
        for (uint32 index = 0; index < attributes_.SkinLayerCount(); ++index) {
            const MeshSkinLayer& layer = *attributes_.SkinLayer(index);
            auto attribute =
                AddNamedAttribute(MeshAttributeName::SkinWeightsPrefix, layer.Name(),
                                  MeshAttributeName::SkinWeights, MeshValueType::BoneInfluences);
            if (!attribute) {
                return Result<void>::Failure(attribute.Error());
            }

            for (const uint32 vertex : mesh_.Vertices()) {
                const MeshBoneWeights weights = layer.Get(vertex);
                BoneInfluence influences[MeshBoneWeights::MaxCount];
                uint32 count = 0;
                for (const MeshBoneWeight& item : weights.Items()) {
                    influences[count++] = {item.bone, item.weight};
                }

                auto set = source_.SetInfluences(attribute.Value(), vertices_[vertex],
                                                 Span<const BoneInfluence>(influences, count));
                if (!set) {
                    return set;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> WriteMorphLayers() noexcept {
        for (uint32 index = 0; index < attributes_.MorphLayerCount(); ++index) {
            const MeshMorphLayer& layer = *attributes_.MorphLayer(index);
            auto attribute = AddNamedAttribute(MeshAttributeName::MorphPrefix, layer.Name(),
                                               StringView(), MeshValueType::SparseVec3);
            if (!attribute) {
                return Result<void>::Failure(attribute.Error());
            }

            // 번호가 느는 차례로 더하므로 언제나 끝에 붙는다.
            for (const uint32 vertex : mesh_.Vertices()) {
                const Vec3 delta = layer.Get(vertex);
                auto set = delta == Vec3() ? Result<void>::Success()
                                           : source_.SetSparseValue(attribute.Value(),
                                                                    vertices_[vertex], delta);
                if (!set) {
                    return set;
                }
            }
        }

        return Result<void>::Success();
    }

    const DynamicMesh& mesh_;
    const MeshAttributes& attributes_;
    const MeshWriteOptions& options_;
    MeshSource& source_;
    // 정점 번호로 찾는 원본의 정점 번호다.
    Array<uint32> vertices_;
};

} // namespace

Result<void> WriteMeshSource(const DynamicMesh& mesh, const MeshWriteOptions& options,
                             MeshSource& source) noexcept {
    MeshSource built(source.GetAllocator());
    if (auto written = MeshSourceWriter(mesh, options, built).Write(); !written) {
        return written;
    }

    source = Move(built);
    return Result<void>::Success();
}

} // namespace rocks

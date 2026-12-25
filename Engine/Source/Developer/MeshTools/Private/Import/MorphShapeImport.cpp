#include <MeshTools/Import/MorphShapeImport.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <MeshSource/MeshSource.h>
#include <MeshSource/MeshSourceTypes.h>

namespace rocks {

namespace morph_shape_import_file {

namespace {

uint32 FindMorphAttribute(const MeshSource& mesh, MeshElement element, StringView prefix,
                          StringView name) noexcept {
    for (uint32 index = 0; index < mesh.AttributeCount(); ++index) {
        const MeshAttributeInfo info = mesh.AttributeInfo(index);
        if (info.element == element && MatchesMeshAttributePrefix(info.name, prefix) &&
            NameTextEquals(info.name.SliceBytes(prefix.ByteCount(),
                                                info.name.ByteCount() - prefix.ByteCount()),
                           name)) {
            return index;
        }
    }

    return MeshNoAttribute;
}

// mesh에 있던 morph name을 지운다. 뒤에 있던 속성의 번호가 바뀐다.
void RemoveMorph(MeshSource& mesh, StringView name) noexcept {
    if (const uint32 old =
            FindMorphAttribute(mesh, MeshElement::Vertex, MeshAttributeName::MorphPrefix, name);
        old != MeshNoAttribute) {
        mesh.RemoveAttribute(old);
    }

    if (const uint32 old = FindMorphAttribute(mesh, MeshElement::Corner,
                                              MeshAttributeName::MorphNormalPrefix, name);
        old != MeshNoAttribute) {
        mesh.RemoveAttribute(old);
    }
}

// 빈 morph 속성 prefix + name을 끝에 더한다. 있던 속성의 번호는 그대로다.
Result<uint32> AddMorph(MeshSource& mesh, MeshElement element, StringView prefix,
                        StringView name) noexcept {
    String text(mesh.GetAllocator());
    auto built = text.TryAssign(prefix);
    if (built) {
        built = text.TryAppend(name);
    }

    return built ? mesh.AddAttribute(element, text.View(), MeshValueType::SparseVec3, 1)
                 : Result<uint32>::Failure(built.Error());
}

// to의 코너마다 짝인 from의 코너다. 어느 다각형도 쓰지 않는 코너는 MeshNoIndex다. 두 원본의
// 다각형은 맞는다(CompareMorphShape).
Result<void> PairCorners(const MeshSource& from, const MeshSource& to,
                         Array<uint32>& out) noexcept {
    if (auto reserved = out.TryReserve(to.CornerVertices().Size()); !reserved) {
        return reserved;
    }

    for (usize corner = 0; corner < to.CornerVertices().Size(); ++corner) {
        (void)out.TryPushBack(MeshNoIndex);
    }

    const Span<const uint32> fromCorners = from.PolygonCornerList();
    const Span<const uint32> toCorners = to.PolygonCornerList();
    for (usize index = 0; index < toCorners.Size(); ++index) {
        out[toCorners[index]] = fromCorners[index];
    }

    return Result<void>::Success();
}

} // namespace

} // namespace morph_shape_import_file

using namespace morph_shape_import_file;

MorphShapeIssue CompareMorphShape(const MeshSource& shape, const MeshSource& base) noexcept {
    if (shape.Count(MeshElement::Vertex) != base.Count(MeshElement::Vertex)) {
        return MorphShapeIssue::VertexCount;
    }

    const Span<const uint32> shapeEnds = shape.PolygonCornerEnds();
    const Span<const uint32> baseEnds = base.PolygonCornerEnds();
    const Span<const uint32> shapeCorners = shape.PolygonCornerList();
    const Span<const uint32> baseCorners = base.PolygonCornerList();
    bool same = shapeEnds.Size() == baseEnds.Size() && shapeCorners.Size() == baseCorners.Size();
    for (usize polygon = 0; same && polygon < baseEnds.Size(); ++polygon) {
        same = shapeEnds[polygon] == baseEnds[polygon];
    }

    const Span<const uint32> shapeVertices = shape.CornerVertices();
    const Span<const uint32> baseVertices = base.CornerVertices();
    for (usize index = 0; same && index < baseCorners.Size(); ++index) {
        same = shapeVertices[shapeCorners[index]] == baseVertices[baseCorners[index]];
    }

    return same ? MorphShapeIssue::None : MorphShapeIssue::Topology;
}

Result<void> WriteMorphShape(const MeshSource& shape, StringView name, bool normals,
                             MeshSource& base, MorphShapeIssue* issue) noexcept {
    const MorphShapeIssue found = CompareMorphShape(shape, base);
    if (issue != nullptr) {
        *issue = found;
    }

    if (found != MorphShapeIssue::None) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    RemoveMorph(base, name);
    const auto positions =
        AddMorph(base, MeshElement::Vertex, MeshAttributeName::MorphPrefix, name);
    if (!positions) {
        return Result<void>::Failure(positions.Error());
    }

    const MeshSource& before = base;
    for (uint32 vertex = 0; vertex < base.Count(MeshElement::Vertex); ++vertex) {
        const Vec3 delta = shape.Positions()[vertex] - before.Positions()[vertex];
        if (delta == Vec3(0.0f, 0.0f, 0.0f)) {
            continue;
        }

        if (auto set = base.SetSparseValue(positions.Value(), vertex, delta); !set) {
            return set;
        }
    }

    const uint32 shapeNormal = shape.FindAttribute(MeshElement::Corner, MeshAttributeName::Normal);
    const uint32 baseNormal = base.FindAttribute(MeshElement::Corner, MeshAttributeName::Normal);
    if (!normals || shapeNormal == MeshNoAttribute || baseNormal == MeshNoAttribute) {
        return Result<void>::Success();
    }

    Array<uint32> pairs(base.GetAllocator());
    if (auto paired = PairCorners(shape, base, pairs); !paired) {
        return paired;
    }

    const auto target =
        AddMorph(base, MeshElement::Corner, MeshAttributeName::MorphNormalPrefix, name);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    for (uint32 corner = 0; corner < pairs.Size(); ++corner) {
        if (pairs[corner] == MeshNoIndex) {
            continue;
        }

        const Vec3 delta =
            shape.GetVec3(shapeNormal, 0, pairs[corner]) - before.GetVec3(baseNormal, 0, corner);
        if (delta == Vec3(0.0f, 0.0f, 0.0f)) {
            continue;
        }

        if (auto set = base.SetSparseValue(target.Value(), corner, delta); !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

bool HasMorphShape(const MeshSource& mesh, StringView name) noexcept {
    return FindMorphAttribute(mesh, MeshElement::Vertex, MeshAttributeName::MorphPrefix, name) !=
               MeshNoAttribute ||
           FindMorphAttribute(mesh, MeshElement::Corner, MeshAttributeName::MorphNormalPrefix,
                              name) != MeshNoAttribute;
}

uint32 CountMorphVertices(const MeshSource& mesh, StringView name) noexcept {
    const uint32 position =
        FindMorphAttribute(mesh, MeshElement::Vertex, MeshAttributeName::MorphPrefix, name);
    return position != MeshNoAttribute ? static_cast<uint32>(mesh.SparseValues(position).Size())
                                       : 0;
}

Result<void> CarryMorphShape(const MeshSource& from, StringView name, MeshSource& to) noexcept {
    const uint32 position =
        FindMorphAttribute(from, MeshElement::Vertex, MeshAttributeName::MorphPrefix, name);
    const uint32 normal =
        FindMorphAttribute(from, MeshElement::Corner, MeshAttributeName::MorphNormalPrefix, name);
    if (position == MeshNoAttribute && normal == MeshNoAttribute) {
        return Result<void>::Success();
    }

    if (CompareMorphShape(from, to) != MorphShapeIssue::None) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    RemoveMorph(to, name);
    if (position != MeshNoAttribute) {
        const auto target = AddMorph(to, MeshElement::Vertex, MeshAttributeName::MorphPrefix, name);
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        for (const MeshSparseVec3& entry : from.SparseValues(position)) {
            if (auto set = to.SetSparseValue(target.Value(), entry.index, entry.value); !set) {
                return set;
            }
        }
    }

    if (normal == MeshNoAttribute) {
        return Result<void>::Success();
    }

    Array<uint32> pairs(to.GetAllocator());
    if (auto paired = PairCorners(from, to, pairs); !paired) {
        return paired;
    }

    const auto target =
        AddMorph(to, MeshElement::Corner, MeshAttributeName::MorphNormalPrefix, name);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    for (uint32 corner = 0; corner < pairs.Size(); ++corner) {
        if (pairs[corner] == MeshNoIndex) {
            continue;
        }

        // 항목이 없으면 0이고, 0은 항목을 만들지 않는다.
        if (auto set =
                to.SetSparseValue(target.Value(), corner, from.SparseValue(normal, pairs[corner]));
            !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

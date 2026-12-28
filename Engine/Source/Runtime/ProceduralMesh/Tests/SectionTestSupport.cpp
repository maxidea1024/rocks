#include "SectionTestSupport.h"

#include <ProceduralMesh/ProceduralShapes.h>

namespace rocks::procedural_mesh_test {

bool AppendGeometry(const ProceduralMeshGeometry& geometry, const Vec3& offset, bool inverted,
                    ProceduralMeshSection& section) noexcept {
    const auto base = static_cast<uint32>(section.vertices.Size());
    for (usize index = 0; index < geometry.positions.Size(); ++index) {
        ProceduralMeshVertex vertex;
        vertex.position = geometry.positions[index] + offset;
        if (index < geometry.normals.Size()) {
            vertex.normal = inverted ? -geometry.normals[index] : geometry.normals[index];
        }
        if (index < geometry.uvs.Size()) {
            vertex.uv0 = geometry.uvs[index];
        }
        if (index < geometry.tangents.Size()) {
            vertex.tangent = geometry.tangents[index];
        }
        if (!section.vertices.TryPushBack(vertex)) {
            return false;
        }
    }

    for (usize first = 0; first < geometry.indices.Size(); first += 3) {
        const uint32 triangle[] = {base + geometry.indices[first],
                                   base + geometry.indices[first + (inverted ? 2 : 1)],
                                   base + geometry.indices[first + (inverted ? 1 : 2)]};
        if (!section.indices.TryAppend(Span<const uint32>(triangle))) {
            return false;
        }
    }

    return true;
}

bool AppendBox(const Vec3& center, const Vec3& halfExtent, bool inverted,
               ProceduralMeshSection& section) noexcept {
    ProceduralMeshGeometry box(section.vertices.GetAllocator());
    return GenerateBoxMesh(halfExtent, box).IsOk() &&
           AppendGeometry(box, center, inverted, section);
}

Vec3d FrontVector(const Vec3& a, const Vec3& b, const Vec3& c) noexcept {
    return Cross(Vec3d(c) - Vec3d(a), Vec3d(b) - Vec3d(a));
}

double SignedVolume(const ProceduralMeshSection& section) noexcept {
    double sum = 0.0;
    for (usize first = 0; first + 2 < section.indices.Size(); first += 3) {
        const Vec3& a = section.vertices[section.indices[first]].position;
        const Vec3& b = section.vertices[section.indices[first + 1]].position;
        const Vec3& c = section.vertices[section.indices[first + 2]].position;
        sum += Dot(Vec3d(a), FrontVector(a, b, c));
    }

    return sum / 6.0;
}

double OpenArea(const ProceduralMeshSection& section) noexcept {
    Vec3d sum;
    for (usize first = 0; first + 2 < section.indices.Size(); first += 3) {
        sum += FrontVector(section.vertices[section.indices[first]].position,
                           section.vertices[section.indices[first + 1]].position,
                           section.vertices[section.indices[first + 2]].position);
    }

    return sum.Length() * 0.5;
}

double TriangleArea(const ProceduralMeshSection& section, usize firstIndex) noexcept {
    double sum = 0.0;
    for (usize first = firstIndex; first + 2 < section.indices.Size(); first += 3) {
        sum += FrontVector(section.vertices[section.indices[first]].position,
                           section.vertices[section.indices[first + 1]].position,
                           section.vertices[section.indices[first + 2]].position)
                   .Length();
    }

    return sum * 0.5;
}

bool FrontsMatchNormals(const ProceduralMeshSection& section, usize firstIndex) noexcept {
    for (usize first = firstIndex; first + 2 < section.indices.Size(); first += 3) {
        const Vec3d front = FrontVector(section.vertices[section.indices[first]].position,
                                        section.vertices[section.indices[first + 1]].position,
                                        section.vertices[section.indices[first + 2]].position);
        // 평면에 닿은 삼각형은 float 반올림만 남는다.
        if (front.Length() < 1.0e-3) {
            continue;
        }
        for (usize corner = first; corner < first + 3; ++corner) {
            if (Dot(front, Vec3d(section.vertices[section.indices[corner]].normal)) <= 0.0) {
                return false;
            }
        }
    }

    return true;
}

} // namespace rocks::procedural_mesh_test

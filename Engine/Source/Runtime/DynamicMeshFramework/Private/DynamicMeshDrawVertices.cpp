// 편집 메시의 그릴 정점 만들기다(Docs/Design/DynamicMesh 6.4절).
#include "DynamicMeshDrawVertices.h"

#include <Core/Math/VectorUtility.h>
#include <DynamicMesh/MeshTangents.h>

namespace rocks::detail {
namespace {

constexpr Vec3 DrawFallbackNormal(0.0f, 0.0f, 1.0f);

constexpr Color DrawGroupColors[] = {
    Color(0, 255, 127),   Color(221, 160, 221), Color(240, 230, 140), Color(152, 251, 152),
    Color(176, 196, 222), Color(127, 255, 212), Color(250, 128, 114), Color(218, 165, 32),
    Color(32, 178, 170),  Color(205, 92, 92),   Color(233, 150, 122), Color(255, 127, 80),
    Color(222, 184, 135), Color(173, 255, 47),  Color(230, 230, 250), Color(102, 205, 170),
    Color(216, 191, 216), Color(245, 222, 179), Color(135, 206, 250), Color(255, 182, 193),
    Color(0, 250, 154)};
constexpr uint32 DrawGroupColorCount = sizeof(DrawGroupColors) / sizeof(DrawGroupColors[0]);

Vec2 DrawUvAt(const MeshUvOverlay* layer, uint32 triangle, uint32 corner) noexcept {
    return layer == nullptr || !layer->IsTriangleSet(triangle)
               ? Vec2()
               : layer->GetValue(layer->TriangleElements(triangle)[corner]);
}

} // namespace

Color MeshGroupColor(uint32 group) noexcept {
    return group == 0 ? Color(255, 255, 255) : DrawGroupColors[(group - 1) % DrawGroupColorCount];
}

DynamicMeshDrawVertices::DynamicMeshDrawVertices(Allocator& allocator) noexcept
    : tangents_(allocator), vertices_(allocator),
      extraUvs_{Array<Vec2>(allocator), Array<Vec2>(allocator), Array<Vec2>(allocator)} {
}

Result<void> DynamicMeshDrawVertices::Prepare(const DynamicMesh& mesh,
                                              const DynamicMeshDrawOptions& options,
                                              uint32 uvChannels) noexcept {
    mesh_ = &mesh;
    options_ = &options;
    uvChannels_ = uvChannels;
    // 앞에 만든 값이 남아 이번 메시의 것으로 읽히지 않게 한다.
    tangents_.corners.Clear();
    tangents_.values.Clear();
    for (Array<Vec2>& uvs : extraUvs_) {
        uvs.Clear();
    }

    const bool computes = options.tangents == DynamicMeshTangentMode::Computed &&
                          mesh.Attributes().UvLayer(0) != nullptr;
    return computes ? ComputeCornerTangents(mesh, 0, tangents_) : Result<void>::Success();
}

Result<void> DynamicMeshDrawVertices::Make(Span<const uint32> triangles) noexcept {
    vertices_.Clear();
    const usize count = triangles.Size() * 3;
    if (auto reserved = vertices_.TryReserve(count); !reserved) {
        return reserved;
    }

    for (uint32 channel = 1; channel < uvChannels_; ++channel) {
        Array<Vec2>& uvs = extraUvs_[channel - 1];
        uvs.Clear();
        if (auto reserved = uvs.TryReserve(count); !reserved) {
            return reserved;
        }
    }

    for (const uint32 triangle : triangles) {
        AddTriangle(triangle);
    }

    for (const SceneMeshVertex& vertex : vertices_) {
        if (!vertex.position.IsFinite()) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }
    }

    return Result<void>::Success();
}

// Make가 자리를 잡았으므로 추가는 실패하지 않는다.
void DynamicMeshDrawVertices::AddTriangle(uint32 triangle) noexcept {
    const MeshAttributes& attributes = mesh_->Attributes();
    const MeshIndexTriple corners = mesh_->TriangleVertices(triangle);
    const Vec3 face = Vec3(mesh_->TriangleNormal(triangle)).NormalizedOr(DrawFallbackNormal);
    const MeshColorOverlay* const colors = attributes.Colors();
    const bool usesVertexColors = colors != nullptr && colors->IsTriangleSet(triangle) &&
                                  options_->colorMode != DynamicMeshColorMode::Groups &&
                                  options_->colorMode != DynamicMeshColorMode::Constant &&
                                  !options_->triangleColor.IsBound();
    const Color uniform = usesVertexColors ? Color(255, 255, 255) : UniformColor(triangle);
    for (uint32 corner = 0; corner < 3; ++corner) {
        SceneMeshVertex vertex;
        vertex.position = Vec3(mesh_->Position(corners[corner]));
        vertex.normal = options_->flatShading ? face : NormalAt(triangle, corner, face);
        WriteTangent(triangle, corner, vertex);
        vertex.uv = DrawUvAt(attributes.UvLayer(0), triangle, corner);
        vertex.color =
            usesVertexColors ? ColorOf(colors->TriangleElements(triangle)[corner]) : uniform;
        (void)vertices_.TryPushBack(vertex);
        for (uint32 channel = 1; channel < uvChannels_; ++channel) {
            (void)extraUvs_[channel - 1].TryPushBack(
                DrawUvAt(attributes.UvLayer(channel), triangle, corner));
        }
    }
}

// 길이가 0인 법선은 "계산할 값"이므로 없는 것과 같다.
Vec3 DynamicMeshDrawVertices::NormalAt(uint32 triangle, uint32 corner,
                                       const Vec3& face) const noexcept {
    const MeshNormalOverlay* const normals = mesh_->Attributes().Normals();
    return normals == nullptr || !normals->IsTriangleSet(triangle)
               ? face
               : normals->GetValue(normals->TriangleElements(triangle)[corner]).NormalizedOr(face);
}

void DynamicMeshDrawVertices::WriteTangent(uint32 triangle, uint32 corner,
                                           SceneMeshVertex& vertex) const noexcept {
    Vec3 perpendicular;
    Vec3 unused;
    math::FindBestAxisVectors(vertex.normal, perpendicular, unused);
    vertex.tangent = perpendicular;
    Vec4 value;
    if (options_->tangents == DynamicMeshTangentMode::FromMesh) {
        const MeshTangentOverlay* const layer = mesh_->Attributes().Tangents();
        if (layer == nullptr || !layer->IsTriangleSet(triangle)) {
            return;
        }

        value = layer->GetValue(layer->TriangleElements(triangle)[corner]);
    } else {
        // 계산하지 않았으면 비었다.
        const usize index = usize{triangle} * 3 + corner;
        const uint32 found =
            index < tangents_.corners.Size() ? tangents_.corners[index] : InvalidMeshId;
        if (found == InvalidMeshId) {
            return;
        }

        value = tangents_.values[found];
    }

    vertex.tangent = Vec3(value.x, value.y, value.z).NormalizedOr(perpendicular);
    vertex.bitangentSign = value.w < 0.0f ? -1.0f : 1.0f;
}

Color DynamicMeshDrawVertices::UniformColor(uint32 triangle) const noexcept {
    if (options_->triangleColor.IsBound()) {
        return options_->triangleColor.Execute(*mesh_, triangle);
    }

    if (options_->colorMode == DynamicMeshColorMode::Groups) {
        const MeshTriangleLayer* const groups = mesh_->Attributes().GroupLayer(0);
        return MeshGroupColor(groups == nullptr ? 0 : groups->Get(triangle));
    }

    return options_->colorMode == DynamicMeshColorMode::Constant ? options_->constantColor
                                                                 : Color(255, 255, 255);
}

Color DynamicMeshDrawVertices::ColorOf(uint32 element) const noexcept {
    const Vec4 value = mesh_->Attributes().Colors()->GetValue(element);
    LinearColor color(value.x, value.y, value.z, value.w);
    if (options_->remapColor.IsBound()) {
        color = options_->remapColor.Execute(color);
    }

    switch (options_->colorSpace) {
    case DynamicMeshVertexColorSpace::LinearToSrgb:
        return color.ToSRGB();
    case DynamicMeshVertexColorSpace::SrgbToLinear:
        return LinearColor::FromSRGB(color.QuantizeRound()).QuantizeRound();
    case DynamicMeshVertexColorSpace::Unchanged:
        break;
    }

    return color.QuantizeRound();
}

} // namespace rocks::detail

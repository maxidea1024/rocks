#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Mesh/Common/VirtualGeometrySettings.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <Platform/PlatformMath.h>

// 조립 메시의 시험이 함께 쓰는 부품이다(Docs/Design/Polyte 11.9절). 정적 메시와 스킨 메시가 같은
// 모양을 놓는다.
namespace rocks::assembly_part_test {

inline constexpr uint32 PartCells = 32;
inline constexpr float PartCell = 2.0f;
inline constexpr float PartSize = PartCell * static_cast<float>(PartCells);
inline constexpr uint32 PartTriangles = PartCells * PartCells * 2;

// 물결진 정사각형 부품이다. U는 가운데 선에서 거울처럼 접혀 tangent가 갈라진다. 섹션은 아래(슬롯
// 0)와 위(슬롯 1)다.
inline bool MakePart(StaticMeshBuildResult& mesh, uint32 channels, bool colors) noexcept {
    const uint32 side = PartCells + 1;
    mesh.texCoordChannels = channels;
    for (uint32 y = 0; y < side; ++y) {
        for (uint32 x = 0; x < side; ++x) {
            const float px = static_cast<float>(x) * PartCell;
            const float py = static_cast<float>(y) * PartCell;
            const float height = 6.0f * platform::PlatformMath::Sin(px * 0.2f) *
                                 platform::PlatformMath::Cos(py * 0.15f);
            const Vec3 position(px, py, height);
            mesh.bounds.boxMin = Vec3d(math::Min(mesh.bounds.boxMin.x, double{position.x}),
                                       math::Min(mesh.bounds.boxMin.y, double{position.y}),
                                       math::Min(mesh.bounds.boxMin.z, double{position.z}));
            mesh.bounds.boxMax = Vec3d(math::Max(mesh.bounds.boxMax.x, double{position.x}),
                                       math::Max(mesh.bounds.boxMax.y, double{position.y}),
                                       math::Max(mesh.bounds.boxMax.z, double{position.z}));
            if (!mesh.positions.TryPushBack(position) ||
                !mesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f)) ||
                !mesh.tangents.TryPushBack(Vec3(1.0f, 0.0f, 0.0f)) ||
                !mesh.binormalSigns.TryPushBack(1.0f) ||
                (colors && !mesh.colors.TryPushBack(Vec4(0.0f, 0.0f, 0.0f, 1.0f)))) {
                return false;
            }
        }
    }

    for (uint32 channel = 0; channel < channels; ++channel) {
        for (uint32 y = 0; y < side; ++y) {
            for (uint32 x = 0; x < side; ++x) {
                // 채널 1의 값은 모두 1보다 크다(없는 채널을 채운 0과 가린다).
                const uint32 u = channel == 0 ? math::Min(x, PartCells - x) : x + PartCells * 2;
                if (!mesh.texCoords.TryPushBack(
                        Vec2(static_cast<float>(u) / static_cast<float>(PartCells),
                             static_cast<float>(y) / static_cast<float>(PartCells)))) {
                    return false;
                }
            }
        }
    }

    for (uint32 half = 0; half < 2; ++half) {
        MeshBuildSection section;
        section.materialIndex = half;
        section.firstIndex = static_cast<uint32>(mesh.indices.Size());
        section.triangleCount = PartTriangles / 2;
        for (uint32 y = half * PartCells / 2; y < (half + 1) * PartCells / 2; ++y) {
            for (uint32 x = 0; x < PartCells; ++x) {
                const uint32 corner = y * side + x;
                const uint32 corners[] = {corner, corner + side + 1, corner + 1,
                                          corner, corner + side,     corner + side + 1};
                if (!mesh.indices.TryAppend(Span<const uint32>(corners, 6))) {
                    return false;
                }
            }
        }

        section.minVertex = half * PartCells / 2 * side;
        section.maxVertex = section.minVertex + (PartCells / 2 + 1) * side - 1;
        if (!mesh.sections.TryPushBack(section)) {
            return false;
        }
    }

    return true;
}

// 대체 메시를 원본의 percent(0–1)로 줄이는 설정이다.
inline VirtualGeometrySettings PercentSettings(float percent) noexcept {
    VirtualGeometrySettings settings;
    settings.enabled = true;
    settings.fallbackTarget = VirtualGeometryFallbackTarget::PercentTriangles;
    settings.fallbackPercentTriangles = percent;
    return settings;
}

} // namespace rocks::assembly_part_test

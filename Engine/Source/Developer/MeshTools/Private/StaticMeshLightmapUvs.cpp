#include "StaticMeshLightmapUvs.h"

#include "LightmapUvLayout.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Math/MathUtility.h>

// 정적 메시 빌드의 라이트맵 UV 단계다(Docs/Design/Ignis 14.7.2절).
namespace rocks::mesh_build {

namespace {

// 채널 규칙을 적용한 원본·결과 채널 번호다.
struct LightmapChannels {
    uint32 source = 0;
    uint32 destination = 0;
};

// UE MeshDescriptionHelper.cpp:104–121과 같다: src가 채널 수 밖이면 0, dst가 채널 수 밖이면
// min(dst, 최대 − 1) + 1까지 채널을 늘리고 첫 빈 채널(원래 채널 수)에 쓴다. 원래 채널이 이미 최대
// 수면 마지막 채널에 쓴다(UE는 그 경우 채널 밖에 쓴다 — 15.2절).
LightmapChannels ApplyChannelRules(const MeshBuildSettings& settings, uint32 sourceChannels,
                                   uint32& channelCount) noexcept {
    LightmapChannels channels;
    channels.source = static_cast<uint32>(settings.srcLightmapIndex);
    if (channels.source >= sourceChannels) {
        channels.source = 0;
    }

    channels.destination = static_cast<uint32>(settings.dstLightmapIndex);
    channelCount = LightmapUvChannelCount(settings, sourceChannels);
    if (channels.destination >= sourceChannels) {
        channels.destination = math::Min(sourceChannels, MeshMaxTexCoords - 1);
    }

    return channels;
}

// 배치 입력(wedge 단위 위치·코너 법선·원본 채널 UV)이다.
struct WedgeArrays {
    explicit WedgeArrays(Allocator& allocator) noexcept
        : positions(allocator), normals(allocator), texCoords(allocator) {
    }

    Array<Vec3> positions;
    Array<Vec3> normals;
    Array<Vec2> texCoords;
};

Vec2 CornerUv(Span<const float> values, uint32 corner) noexcept {
    return values.IsEmpty() ? Vec2(0.0f, 0.0f)
                            : Vec2(values[2 * static_cast<usize>(corner)],
                                   values[2 * static_cast<usize>(corner) + 1]);
}

// UE FLayoutUVMeshDescriptionView의 GetPosition·GetNormal·GetInputTexcoord와 같다(wedge =
// 3 × 삼각형 + 칸, 위치는 buildScale 전).
Result<void> GatherWedges(const MeshSource& work, const CornerBasis& basis,
                          Span<const float> sourceUvs, WedgeArrays& out) noexcept {
    const uint32 triangles = work.Count(MeshElement::Triangle);
    const usize wedges = static_cast<usize>(triangles) * 3;
    if (auto resized = out.positions.TryResize(wedges); !resized) {
        return resized;
    }

    if (auto resized = out.normals.TryResize(wedges); !resized) {
        return resized;
    }

    if (auto resized = out.texCoords.TryResize(wedges); !resized) {
        return resized;
    }

    const Span<const Vec3> positions = work.Positions();
    const Span<const uint32> cornerVertices = work.CornerVertices();
    for (uint32 triangle = 0; triangle < triangles; ++triangle) {
        const MeshTriangleCorners& corners = work.TriangleCorners()[triangle];
        for (uint32 slot = 0; slot < 3; ++slot) {
            const usize wedge = 3 * static_cast<usize>(triangle) + slot;
            const uint32 corner = corners.corners[slot];
            out.positions[wedge] = positions[cornerVertices[corner]];
            out.normals[wedge] = basis.Normal(corner);
            out.texCoords[wedge] = CornerUv(sourceUvs, corner);
        }
    }

    return Result<void>::Success();
}

} // namespace

uint32 LightmapUvChannelCount(const MeshBuildSettings& settings, uint32 sourceChannels) noexcept {
    const auto destination = static_cast<uint32>(settings.dstLightmapIndex);
    return destination >= sourceChannels ? math::Min(destination, MeshMaxTexCoords - 1) + 1
                                         : sourceChannels;
}

bool ValidateLightmapSettings(const MeshBuildSettings& settings,
                              MeshBuildSettingField& field) noexcept {
    if (!settings.generateLightmapUVs) {
        return true;
    }

    if (settings.minLightmapResolution < MinLightmapResolutionLowest ||
        settings.minLightmapResolution > MinLightmapResolutionHighest) {
        field = MeshBuildSettingField::MinLightmapResolution;
        return false;
    }

    if (settings.srcLightmapIndex < 0) {
        field = MeshBuildSettingField::SrcLightmapIndex;
        return false;
    }

    if (settings.dstLightmapIndex < 0) {
        field = MeshBuildSettingField::DstLightmapIndex;
        return false;
    }

    return true;
}

Result<void> BuildLightmapUvs(const LightmapUvBuildInput& input, StaticMeshBuildResult& result,
                              LightmapUvBuild& out) noexcept {
    out.generated = GeneratedTexCoords{};
    const MeshSource& work = *input.work;
    const uint32 corners = work.Count(MeshElement::Corner);
    if (!input.settings->generateLightmapUVs || corners == 0) {
        return Result<void>::Success();
    }

    // 원본 채널 수는 사본 TexCoord 속성의 채널 수다(속성이 없으면 0 — 0 UV로 chart를 찾는다).
    const uint32 uvAttribute = input.attributes->work[TexCoordSlot];
    const uint32 sourceChannels =
        uvAttribute == MeshNoAttribute ? 0 : work.AttributeInfo(uvAttribute).channels;
    uint32 channelCount = 0;
    const LightmapChannels channels =
        ApplyChannelRules(*input.settings, sourceChannels, channelCount);
    result.texCoordChannels = channelCount;

    Allocator& scratch = *input.scratch;
    const Span<const float> sourceUvs =
        sourceChannels == 0 ? Span<const float>() : work.FloatValues(uvAttribute, channels.source);
    WedgeArrays wedges(scratch);
    if (auto gathered = GatherWedges(work, *input.basis, sourceUvs, wedges); !gathered) {
        return gathered;
    }

    LightmapUvLayoutInput layoutInput;
    layoutInput.positions = wedges.positions.View();
    layoutInput.normals = wedges.normals.View();
    layoutInput.texCoords = wedges.texCoords.View();
    layoutInput.overlapping = input.overlaps;
    layoutInput.minLightmapResolution = static_cast<uint32>(input.settings->minLightmapResolution);
    layoutInput.scheduler = input.scheduler;
    layoutInput.scratch = &scratch;
    LightmapUvLayoutResult layout(scratch);
    LightmapUvLayoutFailure failure;
    if (auto laid = LayoutLightmapUvs(layoutInput, layout, &failure); !laid) {
        // 배치 실패는 failure를 채운다(해상도 R ≥ 1). 그 밖의 오류는 할당 실패다.
        if (laid.Error() != ErrorCode::CapacityExceeded || failure.resolution == 0) {
            return laid;
        }

        return result.warnings.TryPushBack(
            MakeWarning(AssetDiagnosticCode::LightmapUvPackFailed, MeshIssue::LightmapUvPackFailed,
                        MeshElement::Invalid, MeshNoAttribute, static_cast<uint32>(failure.reason),
                        failure.chartCount));
    }

    // 결과 채널의 코너 값이다. 처음엔 그 채널의 원본 값(새 채널은 0)이고, UE CommitPackedUVs가
    // 쓰는 삼각형 순서(chart 순서 — layout.triangleOrder)로 덮는다. 한 코너를 여러 삼각형이 쓰면
    // 그 순서의 마지막 값이 남는다(UE SetOutputTexcoord가 vertex instance에 쓰는 것과 같다).
    // chart가 다른 두 삼각형이 코너를 나누는 경우(UV가 접힌 다각형)에 삼각형 순서와 값이 갈린다.
    if (auto resized = out.corners.TryResize(corners); !resized) {
        return resized;
    }

    const Span<const float> destinationUvs =
        channels.destination < sourceChannels ? work.FloatValues(uvAttribute, channels.destination)
                                              : Span<const float>();
    for (uint32 corner = 0; corner < corners; ++corner) {
        out.corners[corner] = CornerUv(destinationUvs, corner);
    }

    for (const uint32 triangle : layout.triangleOrder) {
        const MeshTriangleCorners& triangleCorners = work.TriangleCorners()[triangle];
        for (uint32 slot = 0; slot < 3; ++slot) {
            out.corners[triangleCorners.corners[slot]] =
                layout.texCoords[3 * static_cast<usize>(triangle) + slot];
        }
    }

    out.generated.channel = channels.destination;
    out.generated.corners = out.corners.View();
    return Result<void>::Success();
}

} // namespace rocks::mesh_build

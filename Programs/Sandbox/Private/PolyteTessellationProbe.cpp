#include "PolyteTessellationProbe.h"

#include <Renderer/PolyteDisplacement.h>
#include <Renderer/PolyteTessellationReference.h>

namespace sandbox::engine_shaders {
namespace {

using namespace rocks;
namespace tessellation = render::polyte_tessellation;

void SetRecord(float (&record)[4], double x, double y, double z, double w) noexcept {
    record[0] = static_cast<float>(x);
    record[1] = static_cast<float>(y);
    record[2] = static_cast<float>(z);
    record[3] = static_cast<float>(w);
}

void FillGrid(Span<const uint32> table, uint32 factor01, float (&record)[4]) noexcept {
    const tessellation::PatchTriangle patches[] = {
        tessellation::PatchTriangle::Whole(),
        tessellation::PatchTriangle{{{12288, 9001}, {20480, 4096}, {14000, 17000}}}};
    uint32 hash = 2166136261u;
    uint32 flipped = 0;
    uint32 empty = 0;
    for (uint32 grid = 0; grid < 128; ++grid) {
        const tessellation::PatchFactors factors{factor01, 1 + grid % 8, 1 + grid / 8 % 8};
        const uint32 count = tessellation::MicroTriangleCount(table, factors);
        for (uint32 index = 0; index < count; ++index) {
            const tessellation::PatchTriangle micro =
                tessellation::MicroTriangle(table, patches[grid / 64], factors, index);
            for (const tessellation::PatchPoint& corner : micro.corners) {
                hash = (hash ^ (corner.x | corner.y << 16)) * 16777619u;
            }

            flipped += micro.Area() < 0 ? 1 : 0;
            empty += micro.Area() == 0 ? 1 : 0;
        }
    }

    SetRecord(record, hash & 0xFFFFu, hash >> 16, flipped, empty);
}

void FillFactors(float (&expected)[PolyteTessellationRecords][4]) noexcept {
    tessellation::EdgeFactorView view;
    view.nearDepth = 10.0f;
    view.scale = 490.0f;
    const Vec3 from(0.0f, 0.0f, 0.0f);
    const Vec3 to(3.0f, 4.0f, 0.0f);
    tessellation::EdgeFactorView fading = view;
    fading.fadeEnd = 200.0f;
    SetRecord(expected[PolyteTessellationGridRecords],
              tessellation::EdgeFactor(view, from, to, 100.0f, 250.0f),
              tessellation::EdgeFactor(view, to, from, -30.0f, 250.0f),
              tessellation::EdgeFactor(view, from, to * 1.0e8f, 100.0f, 250.0f),
              tessellation::EdgeFactor(fading, from, to, 201.0f, 250.0f));
    uint32 all = 0;
    uint32 small = 0;
    for (uint32 factor = 1; factor <= 4096; ++factor) {
        const uint32 pieces = tessellation::SplitCount(factor);
        all += pieces;
        small += factor <= 64 ? pieces : 0;
    }

    SetRecord(expected[PolyteTessellationGridRecords + 1], all, small, tessellation::SplitCount(1),
              tessellation::SplitCount(9));
    SetRecord(expected[PolyteTessellationGridRecords + 2], tessellation::RefitScale(1.0f),
              tessellation::RefitScale(1.25f), tessellation::RefitScale(3.0f),
              tessellation::RefitScale(64.0f));
}

void FillLengths(float (&expected)[PolyteTessellationRecords][4]) noexcept {
    const render::PolyteDisplacementRow row{8.0f, 0.25f, 1500.0f, 6000.0f};
    SetRecord(
        expected[PolyteTessellationFactorRecords], tessellation::DisplacementFade(row, 1000.0),
        tessellation::DisplacementFade(row, 3750.0), tessellation::DisplacementFade(row, 7000.0),
        tessellation::DisplacementLength(row, 0.0, 1.0, true));
    SetRecord(expected[PolyteTessellationFactorRecords + 1],
              tessellation::DisplacementLength(row, 2.0, 1.0, false),
              tessellation::DisplacementLength(row, 0.75, 0.5, false),
              tessellation::DisplacementLength(row, 0.75, 0.5, true),
              tessellation::DisplacementLength(row, 0.75, 0.0, true));
}

} // namespace

void FillExpectedPolyteTessellation(Span<const uint32> table,
                                    float (&expected)[PolyteTessellationRecords][4]) noexcept {
    for (uint32 row = 0; row < PolyteTessellationGridRecords; ++row) {
        FillGrid(table, row + 1, expected[row]);
    }

    FillFactors(expected);
    FillLengths(expected);
    // 역변환의 기록은 오차라 답이 0이다.
    for (uint32 row = PolyteTessellationLengthRecords; row < PolyteTessellationRecords; ++row) {
        SetRecord(expected[row], 0.0, 0.0, 0.0, 0.0);
    }
}

} // namespace sandbox::engine_shaders

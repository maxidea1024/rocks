// 가져온 높이에 맞는 새 지형 크기(Docs/Design/Terrain 7.9.5절 — UE LandscapeImportHelper).
#include <TerrainTools/Files/TerrainImportSizing.h>

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

namespace {

// UE FLandscapeConfig::SubsectionSizeQuadsValues의 순서다.
constexpr int32 ImportSubsectionQuads[] = {7, 15, 31, 63, 127, 255};
constexpr usize ImportSubsectionQuadsCount =
    sizeof(ImportSubsectionQuads) / sizeof(ImportSubsectionQuads[0]);

// 꼭 맞는 배치가 없을 때 이 칸 수 안에 들 때까지 subsection을 키운다(UE의 32).
constexpr int32 PreferredComponentCount = 32;

int32 CountToCover(int32 vertices, int32 componentQuads) noexcept {
    return (vertices - 1 + componentQuads - 1) / componentQuads;
}

bool FitsExactly(int32 vertices, int32 componentQuads) noexcept {
    return (vertices - 1) % componentQuads == 0 &&
           (vertices - 1) / componentQuads <= TerrainSizing::MaxComponentsPerSide;
}

// 파일 전체를 덮는 수를 새 지형의 범위로 자른다. 한 줄짜리 파일도 component 하나는 있어야 한다.
TerrainSizing MakeImportSizing(const TerrainFileSize& size, int32 subsectionQuads,
                               int32 subsections) noexcept {
    const int32 componentQuads = subsectionQuads * subsections;
    const int32 most = TerrainSizing::MaxComponentCount(componentQuads);
    TerrainSizing sizing;
    sizing.subsectionSizeQuads = subsectionQuads;
    sizing.numSubsections = subsections;
    sizing.componentCountX = math::Clamp(CountToCover(size.width, componentQuads), 1, most);
    sizing.componentCountY = math::Clamp(CountToCover(size.height, componentQuads), 1, most);
    return sizing;
}

// 가운데에 놓인 파일에서 대상 index가 읽는 자리다. 파일 밖은 가장자리다.
int32 CenteredSource(int32 index, int32 need, int32 source) noexcept {
    const int32 offset = (need - source) / 2;
    return math::Clamp(index - offset, 0, source - 1);
}

template <class TSample>
Result<void> FitTerrainSamples(Span<const TSample> values, const TerrainFileSize& size,
                               const TerrainSizing& sizing, Array<TSample>& out) noexcept {
    out.Clear();
    if (!size.IsValid() || values.Size() != size.Count()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = sizing.Validate(); !valid) {
        return valid;
    }

    const int32 width = sizing.VertexCountX();
    const int32 height = sizing.VertexCountY();
    if (auto resized = out.TryResize(static_cast<usize>(width) * static_cast<usize>(height));
        !resized) {
        return resized;
    }

    usize at = 0;
    for (int32 y = 0; y < height; ++y) {
        const Span<const TSample> row =
            values.Slice(static_cast<usize>(CenteredSource(y, height, size.height)) *
                             static_cast<usize>(size.width),
                         static_cast<usize>(size.width));
        for (int32 x = 0; x < width; ++x) {
            out[at++] = row[static_cast<usize>(CenteredSource(x, width, size.width))];
        }
    }

    return Result<void>::Success();
}

} // namespace

TerrainSizing TerrainImportSizing::Choose(const TerrainFileSize& size,
                                          const TerrainSizing& current) noexcept {
    ROCKS_ASSERT(size.IsValid());
    for (usize index = ImportSubsectionQuadsCount; index-- > 0;) {
        const int32 quads = ImportSubsectionQuads[index];
        for (int32 subsections = 1; subsections <= TerrainSizing::MaxNumSubsections;
             ++subsections) {
            if (FitsExactly(size.width, quads * subsections) &&
                FitsExactly(size.height, quads * subsections)) {
                return MakeImportSizing(size, quads, subsections);
            }
        }
    }

    const int32 subsections = TerrainSizing::IsValidNumSubsections(current.numSubsections)
                                  ? current.numSubsections
                                  : TerrainSizing::DefaultNumSubsections;
    const int32 smallest = TerrainSizing::IsValidSubsectionSizeQuads(current.subsectionSizeQuads)
                               ? current.subsectionSizeQuads
                               : TerrainSizing::MinSubsectionSizeQuads;
    for (const int32 quads : ImportSubsectionQuads) {
        if (quads >= smallest &&
            CountToCover(size.width, quads * subsections) <= PreferredComponentCount &&
            CountToCover(size.height, quads * subsections) <= PreferredComponentCount) {
            return MakeImportSizing(size, quads, subsections);
        }
    }

    return MakeImportSizing(size, TerrainSizing::MaxSubsectionSizeQuads,
                            TerrainSizing::MaxNumSubsections);
}

bool TerrainImportSizing::IsCropped(const TerrainFileSize& size,
                                    const TerrainSizing& sizing) noexcept {
    return sizing.VertexCountX() < size.width || sizing.VertexCountY() < size.height;
}

Result<void> TerrainImportSizing::Fit(Span<const uint16> values, const TerrainFileSize& size,
                                      const TerrainSizing& sizing, Array<uint16>& out) noexcept {
    return FitTerrainSamples(values, size, sizing, out);
}

Result<void> TerrainImportSizing::Fit(Span<const uint8> values, const TerrainFileSize& size,
                                      const TerrainSizing& sizing, Array<uint8>& out) noexcept {
    return FitTerrainSamples(values, size, sizing, out);
}

} // namespace rocks

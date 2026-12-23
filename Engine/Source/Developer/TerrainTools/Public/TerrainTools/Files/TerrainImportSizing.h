#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Terrain/TerrainSizing.h>
#include <TerrainTools/Files/TerrainFileSize.h>

namespace rocks {

// 가져온 파일에 맞는 새 지형의 크기를 고르고 값을 그 크기로 맞춘다(Docs/Design/Terrain 7.9.5절).
struct ROCKS_TERRAINTOOLS_API TerrainImportSizing {
    // size에 맞는 배치다. 꼭 맞는 배치를 큰 subsection부터 찾고, 없으면 current의 subsection 수로
    // 32 × 32 칸 안에 들 때까지 subsection을 키운다(UE ChooseBestComponentSizeForImport). 마지막에
    // component 수를 새 지형의 상한(TerrainSizing::MaxComponentCount)으로 자른다. current는 지금
    // 고른 값이다. size는 IsValid()다(계약).
    //
    // 예: 1009 × 1009 → 63 quad, subsection 1, 16 × 16.
    static TerrainSizing Choose(const TerrainFileSize& size, const TerrainSizing& current) noexcept;

    // sizing의 정점이 파일보다 적어 가장자리가 잘리는지다.
    static bool IsCropped(const TerrainFileSize& size, const TerrainSizing& sizing) noexcept;

    // values(size 크기)를 sizing의 정점 수로 맞춰 out에 담는다. 넘치면 가운데를 쓰고, 모자라면
    // 가운데에 두고 가장자리 값을 늘인다(UE ExpandCentered). out과 values는 다른 배열이다. 오류:
    // 크기가 맞지 않는 values InvalidArgument, 할당 실패 OutOfMemory(out은 빈다). 높이와 weight에
    // 같은 식을 쓴다.
    static Result<void> Fit(Span<const uint16> values, const TerrainFileSize& size,
                            const TerrainSizing& sizing, Array<uint16>& out) noexcept;
    static Result<void> Fit(Span<const uint8> values, const TerrainFileSize& size,
                            const TerrainSizing& sizing, Array<uint8>& out) noexcept;
};

} // namespace rocks

// 미리보기의 볼륨을 만드는 시험이다(Docs/Design/Ignis 14.20.4절). 벽돌이 모두 주 Level의 것이면
// 나눈 결과의 주 몫과 byte까지 같다.
#include "../Private/Lightmap/SplitBakedVolume.h"
#include "../Private/Preview/MakePreviewVolume.h"
#include "BakedVolumeTestData.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Ignis/BakeExtractResult.h>
#include <Ignis/BakedVolumeParts.h>
#include <string.h>

namespace rocks::make_preview_volume_tests_file {

namespace {

bool IsSame(Span<const uint8> left, const Array<uint8>& right) noexcept {
    return left.Size() == right.Size() && memcmp(left.Data(), right.Data(), left.Size()) == 0;
}

bool IsSame(const VolumeLightmapLayerView& left, const Array<uint8>& right,
            graphics::PixelFormat format) noexcept {
    return left.format == format && IsSame(left.texels, right);
}

} // namespace

TEST(MakePreviewVolume_MatchesTheWholePart) {
    using graphics::PixelFormat;
    for (const bool hasSkyLayer : {true, false}) {
        SystemAllocator allocator;
        ignis::BakedVolume baked(allocator);
        baked.first = ignis::BakeVolumeGridPoint{-12, 2, 1};
        baked.cellSize = 25.0;
        // 단계 0만 2,048개라 atlas가 여러 줄이다.
        baked.indexCells = IntVec3(16, 16, 32);
        baked.hasSkyLayer = hasSkyLayer;
        baked_volume_test::AddTestBricks(baked, 8, [](const IntVec3&) noexcept { return 0u; });
        baked_volume_test::FillTestTexels(baked, 11);
        BakeExtractResult extracted;
        extracted.mainLevel = AssetId{Guid{1, 1}};
        REQUIRE((extracted.levels.TryPushBack(BakeTargetLevel{extracted.mainLevel, Guid{}}) &&
                 extracted.publishLevels.TryPushBack(extracted.mainLevel)));
        BakedVolumeParts parts;
        REQUIRE(bake_publish::SplitBakedVolume(extracted, baked, parts));
        REQUIRE(parts.parts.Size() == 1);
        const BakedVolumePart& part = parts.parts[0];

        auto made = bake_preview::MakePreviewVolume(baked);
        REQUIRE(made);
        const VolumeLightmapView& view = made.Value()->view;
        CHECK((view.bounds.min == parts.bounds.min && view.bounds.max == parts.bounds.max));
        CHECK(view.indirectionDimensions == parts.indexCells);
        CHECK(IsSame(view.indirection, parts.mainIndirection));
        CHECK(view.brickSize == ignis::BakeVolumeBrickSize);
        CHECK(view.brickDataDimensions == part.atlasBricks * ignis::BakedVolumeBrickSize);
        CHECK(part.atlasBricks.y > 1);
        CHECK(IsSame(view.ambientVector, part.ambientVector, PixelFormat::RG11B10Ufloat));
        for (uint32 layer = 0; layer < VolumeLightmapShLayerCount; ++layer) {
            CHECK(IsSame(view.shCoefficients[layer], part.shCoefficients[layer],
                         PixelFormat::RGBA8Unorm));
        }

        CHECK(IsSame(view.directionalLightShadowing, part.directionalLightShadowing,
                     PixelFormat::R8Unorm));
        CHECK(view.skyBentNormal.texels.IsEmpty() == !hasSkyLayer);
        if (hasSkyLayer) {
            CHECK(IsSame(view.skyBentNormal, part.skyBentNormal, PixelFormat::RGBA8Unorm));
        }
    }
}

} // namespace rocks::make_preview_volume_tests_file

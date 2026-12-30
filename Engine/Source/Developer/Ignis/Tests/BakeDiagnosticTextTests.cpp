// 굽기 진단 문구의 시험이다(Docs/Design/Ignis 14.16.5절): 모든 코드에 문구가 있고, 인자가 다
// 채워지고, 모르는 detail도 문구가 된다.
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Ignis/BakeDiagnosticText.h>
#include <IgnisCore/Worker/BakeSampleSource.h>
#include <IgnisCore/Volume/BakeVolumeGrid.h>
#include <IgnisCore/Worker/BakeWorkerFailure.h>
#include <Localization/TextContext.h>
#include <TestSupport/Test.h>
#include "../Private/Extract/BakeDiagnosticDetail.h"

namespace rocks::bake_diagnostic_text_tests {

namespace {

// 문구를 원문(영어)으로 푼다.
bool ShowsAs(const BakeDiagnostic& diagnostic, StringView expected) noexcept {
    const Text text = FormatBakeDiagnostic(diagnostic);
    auto shown = ResolveText(text, TextContextSnapshot::Source());
    return shown && shown.Value().value.View() == expected;
}

} // namespace

TEST(BakeDiagnosticText_EveryCodeHasText) {
    // detail마다 뜻이 다른 코드가 있으므로 정해진 값과 그 밖의 값을 함께 본다.
    constexpr uint64 Details[] = {0, 1, 2, 3, 4, 5, 7, 9, 22, 99, 101, 1000, uint64{2} << 32};
    SystemAllocator allocator;
    for (uint32 code = 1; code <= IgnisDiagnosticCodeMax; ++code) {
        if (!IsKnownIgnisDiagnosticCode(static_cast<uint16>(code))) {
            continue;
        }

        for (const uint64 detail : Details) {
            BakeDiagnostic diagnostic(allocator);
            diagnostic.code = static_cast<IgnisDiagnosticCode>(code);
            diagnostic.severity = IgnisDiagnosticSeverity::Error;
            diagnostic.detail = detail;
            const Text text = FormatBakeDiagnostic(diagnostic);
            auto shown = ResolveText(text, TextContextSnapshot::Source());
            REQUIRE(shown);
            const StringView line = shown.Value().value.View();
            CHECK(!line.IsEmpty());
            CHECK(!line.Contains("{"));
            CHECK(!line.StartsWith("Unknown"));
        }
    }
}

TEST(BakeDiagnosticText_FillsArguments) {
    SystemAllocator allocator;
    BakeDiagnostic diagnostic(allocator);
    diagnostic.severity = IgnisDiagnosticSeverity::Error;

    diagnostic.code = IgnisDiagnosticCode::WorkerFailed;
    diagnostic.detail = static_cast<uint64>(ignis::BakeWorkerFailure::ComputeFailed);
    diagnostic.values[0] = static_cast<uint64>(ErrorCode::OutOfMemory);
    CHECK(ShowsAs(diagnostic, "The lighting computation failed (OutOfMemory)."));

    diagnostic.code = IgnisDiagnosticCode::LightmapResolutionOutOfRange;
    diagnostic.detail = static_cast<uint64>(int64{-3});
    CHECK(ShowsAs(diagnostic, "The lightmap resolution -3 is outside 0-4096."));

    diagnostic.code = IgnisDiagnosticCode::LightmapUvMissing;
    diagnostic.detail = 3;
    CHECK(ShowsAs(diagnostic, "The lightmap coordinates of the mesh cover no area, so its lightmap "
                              "stays empty."));

    diagnostic.code = IgnisDiagnosticCode::LightmapUvOverlap;
    diagnostic.detail = (uint64{12} << bake_extract::DiagnosticCauseShift) | 5;
    CHECK(ShowsAs(diagnostic, "The lightmap coordinates of the mesh overlap or leave the 0-1 "
                              "range (overlapping: 12, out of range: 5)."));

    diagnostic.code = IgnisDiagnosticCode::SettingOutOfRange;
    diagnostic.detail = 3;
    CHECK(ShowsAs(diagnostic, "The light bake setting giSamples is out of range."));

    // 저장하지 못한 것과 옛 파일이 남은 것은 심각도로 갈린다.
    diagnostic.code = IgnisDiagnosticCode::PublishFailed;
    diagnostic.detail = static_cast<uint64>(ErrorCode::PermissionDenied);
    CHECK(ShowsAs(diagnostic, "The lighting of the level could not be saved (PermissionDenied). "
                              "The previous lighting is unchanged."));
    diagnostic.severity = IgnisDiagnosticSeverity::Warning;
    diagnostic.values[0] = 2;
    CHECK(ShowsAs(diagnostic, "The lighting was saved, but old lightmap textures could not be "
                              "deleted (count: 2)."));

    diagnostic.code = IgnisDiagnosticCode::StreamingCellsUnavailable;
    diagnostic.detail = static_cast<uint64>(ErrorCode::CorruptData);
    CHECK(ShowsAs(diagnostic, "The level could not be split into streaming cells (CorruptData), so "
                              "its cells share lightmap textures and use more memory. Fix the "
                              "errors in the log and build lighting again."));

    diagnostic.code = IgnisDiagnosticCode::SamplesDiscarded;
    diagnostic.detail = 3;
    diagnostic.values[0] = 40;
    diagnostic.values[1] = static_cast<uint64>(ignis::BakeSampleSource::Lightmap);
    CHECK(ShowsAs(diagnostic, "Samples with invalid values were discarded (3 of 40)."));
    diagnostic.values[1] = static_cast<uint64>(ignis::BakeSampleSource::Volume);
    CHECK(ShowsAs(diagnostic,
                  "Volume lightmap samples with invalid values were discarded (3 of 40)."));

    diagnostic.code = IgnisDiagnosticCode::TranslucentLayersExceeded;
    diagnostic.values[0] = 0;
    CHECK(ShowsAs(diagnostic, "Some rays of the volume lightmap crossed too many translucent "
                              "layers and were treated as blocked (count: 3)."));
    diagnostic.values[1] = static_cast<uint64>(ignis::BakeSampleSource::Lightmap);
    CHECK(ShowsAs(diagnostic, "Some rays crossed too many translucent layers and were treated as "
                              "blocked (count: 3)."));

    diagnostic.code = IgnisDiagnosticCode::VolumeBricksDropped;
    diagnostic.detail = 12;
    diagnostic.values[0] = 7600;
    diagnostic.values[1] = (uint64{1} << 20) * 5 / 2;
    CHECK(ShowsAs(diagnostic, "Volume lightmap bricks were dropped to stay inside the 2.5 MiB "
                              "memory limit (dropped: 12, kept: 7,600)."));

    diagnostic.code = IgnisDiagnosticCode::VolumeCellSizeIncreased;
    diagnostic.detail = static_cast<uint64>(ignis::BakeVolumeGrowth::Index);
    diagnostic.values[0] = 12500;
    diagnostic.values[1] = 25000;
    CHECK(ShowsAs(diagnostic, "The level is too large for a volume lightmap with 12.5 cm cells, so "
                              "25 cm cells were used. Use a larger cell size, or add importance "
                              "volumes around the parts that need it."));
}

} // namespace rocks::bake_diagnostic_text_tests

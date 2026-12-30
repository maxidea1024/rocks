// 칠 layer의 weight 파일과 "나머지" 방식을 푸는 계산의 시험이다(Docs/Design/Terrain 8.10.6절
// TN8e1): PNG와 RAW의 값, 높이와 같은 확장자, 타일, 왕복, 가운데 맞춤.
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/FileRead.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringView.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainSizing.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TerrainTools/Files/TerrainImportSizing.h>
#include <TerrainTools/Files/TerrainLayeredWeightResolve.h>
#include <TerrainTools/Files/TerrainLayeredWeights.h>
#include <TerrainTools/Files/TerrainSampleFile.h>
#include <TerrainTools/Files/TerrainSampleImage.h>
#include <TestSupport/Test.h>

#include "TerrainFileTestFolder.h"

namespace rocks::terrain_file_test::weight_files_tests_file {

namespace {

constexpr usize WeightFileMaxBytes = 4096;

struct WeightFolder : FileTestFolder {
    WeightFolder() noexcept {
        created = created && formats.AddDefaults();
    }

    // name을 열고 첫 크기로 읽는다. 실패하면 image의 값이 빈다.
    TerrainFileReport Open(StringView name, TerrainWeightImage& image,
                           bool flipY = false) noexcept {
        const StringView target = Path(name);
        TerrainWeightFile file;
        TerrainFileReport report = file.Open(Files(), target, formats.FindWeight(target), flipY);
        image.Clear();
        if (report.IsError()) {
            return report;
        }

        CHECK(file.Sizes().Size() == 1);
        image.size = file.Sizes()[0];
        report.Merge(file.Read(Files(), 0, image.values));
        CHECK(report.IsError() == image.values.IsEmpty());
        return report;
    }

    ErrorCode HeightError(StringView name) noexcept {
        const StringView target = Path(name);
        TerrainHeightFile file;
        return file.Open(Files(), target, formats.FindHeight(target), false).error;
    }

    TerrainFileReport Save(StringView name, const TerrainWeightImage& image) noexcept {
        const StringView target = Path(name);
        return TerrainWeightFile::Write(Files(), target, formats.FindWeight(target), image);
    }

    TerrainFileFormatRegistry formats;
};

bool Holds(const TerrainWeightImage& image, int32 width, int32 height,
           Span<const uint8> expected) noexcept {
    if (!(image.size == TerrainFileSize{.width = width, .height = height}) ||
        image.values.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        if (image.values[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

bool MakeWeights(int32 width, int32 height, TerrainWeightImage& image) noexcept {
    image.size = {.width = width, .height = height};
    if (!image.values.TryResize(image.size.Count())) {
        return false;
    }

    for (usize index = 0; index < image.values.Size(); ++index) {
        image.values[index] = static_cast<uint8>(255 - index * 37 % 256);
    }

    return true;
}

// 3×1 4 bit 회색 PNG다. 값은 0, 5, 15다.
constexpr uint8 FourBitPng[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48,
    0x44, 0x52, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x01, 0x04, 0x00, 0x00, 0x00,
    0x00, 0xfb, 0x7b, 0xa6, 0x69, 0x00, 0x00, 0x00, 0x0b, 0x49, 0x44, 0x41, 0x54, 0x78,
    0xda, 0x63, 0x60, 0xfd, 0x00, 0x00, 0x00, 0xfd, 0x00, 0xf6, 0x39, 0x95, 0x63, 0x1d,
    0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82};

} // namespace

TEST(TerrainWeightFiles_ReadsPng) {
    WeightFolder folder;
    REQUIRE(folder.created);
    TerrainWeightImage image;
    const uint16 gray[] = {0, 1, 127, 128, 254, 255};
    const uint8 same[] = {0, 1, 127, 128, 254, 255};
    REQUIRE(folder.WritePng("Grass.png", raster::PixelFormat::G8, 3, 2, gray));
    CHECK(folder.Open("Grass.png", image).outcome == TerrainFileOutcome::Success);
    CHECK(Holds(image, 3, 2, same));

    // 16 bit는 가장 가까운 값으로 줄인다: 높이가 8 bit를 편 257배를 되돌린다.
    const uint16 wide[] = {0, 128, 129, 257 * 200, 257 * 200 + 129, 65535};
    const uint8 rounded[] = {0, 0, 1, 200, 201, 255};
    REQUIRE(folder.WritePng("Wide.png", raster::PixelFormat::G16, 6, 1, wide));
    const TerrainFileReport low = folder.Open("Wide.png", image);
    CHECK(low.outcome == TerrainFileOutcome::Warning && !low.message.IsEmpty());
    CHECK(Holds(image, 6, 1, rounded));

    const uint16 color[] = {200, 7, 8, 255, 3, 9, 10, 255};
    const uint8 red[] = {200, 3};
    REQUIRE(folder.WritePng("Color.png", raster::PixelFormat::RGBA8, 1, 2, color));
    const TerrainFileReport tinted = folder.Open("Color.png", image);
    CHECK(tinted.outcome == TerrainFileOutcome::Warning && !tinted.message.IsEmpty());
    CHECK(Holds(image, 1, 2, red));

    // 8 bit보다 낮은 회색은 0–255로 편다.
    const uint8 widened[] = {0, 85, 255};
    REQUIRE(folder.Write("Low.png", FourBitPng));
    CHECK(folder.Open("Low.png", image).outcome == TerrainFileOutcome::Success);
    CHECK(Holds(image, 3, 1, widened));
}

TEST(TerrainWeightFiles_ReadsRaw) {
    WeightFolder folder;
    REQUIRE(folder.created);
    TerrainWeightImage image;
    const uint8 bytes[] = {0, 1, 2, 253, 254, 255};
    REQUIRE(folder.Write("Square.r8", Span<const uint8>(bytes, 4)));
    CHECK(folder.Open("Square.r8", image).outcome == TerrainFileOutcome::Success);
    CHECK(Holds(image, 2, 2, Span<const uint8>(bytes, 4)));

    // .raw는 정사각형이어도 크기 파일이 있어야 한다.
    REQUIRE(folder.Write("Rock.raw", Span<const uint8>(bytes, 4)));
    CHECK(folder.Open("Rock.raw", image).error == ErrorCode::NotFound);
    for (const StringView name : {StringView("Rock.raw"), StringView("Rock.r8")}) {
        REQUIRE(folder.Write(name, bytes));
        REQUIRE(folder.WriteText("Rock.json", "{\"width\": 3, \"height\": 2, \"bpp\": 8}"));
        CHECK(folder.Open(name, image).outcome == TerrainFileOutcome::Success);
        CHECK(Holds(image, 3, 2, bytes));
        // 높이의 크기 파일이다.
        REQUIRE(folder.WriteText("Rock.json", "{\"width\": 3, \"height\": 1, \"bpp\": 16}"));
        CHECK(folder.Open(name, image).error == ErrorCode::Unsupported);
        REQUIRE(folder.WriteText("Rock.json", "{\"width\": 2, \"height\": 2, \"bpp\": 8}"));
        CHECK(folder.Open(name, image).error == ErrorCode::CorruptData);
    }

    REQUIRE(folder.Write("Odd.r8", bytes));
    CHECK(folder.Open("Odd.r8", image).error == ErrorCode::InvalidArgument);
}

// .raw와 .png는 높이와 weight가 함께 쓰고 .r16과 .r8은 한쪽만 쓴다.
TEST(TerrainWeightFiles_SharesExtensions) {
    WeightFolder folder;
    REQUIRE(folder.created);
    CHECK(folder.formats.HeightFormats().Size() == 2 && folder.formats.WeightFormats().Size() == 2);
    CHECK(folder.formats.FindHeight("A.raw") && folder.formats.FindWeight("A.RAW"));
    CHECK(folder.formats.FindHeight("A.png") && folder.formats.FindWeight("A.PNG"));
    CHECK(folder.formats.FindHeight("A.r16") && !folder.formats.FindWeight("A.r16"));
    CHECK(!folder.formats.FindHeight("A.r8") && folder.formats.FindWeight("A.r8"));

    // 한쪽의 형식을 빼도 다른 쪽은 그대로다.
    const uint8 bytes[] = {1, 2, 3, 4};
    REQUIRE(folder.Write("Both.raw", bytes));
    REQUIRE(folder.WriteText("Both.json", "{\"width\": 2, \"height\": 2, \"bpp\": 8}"));
    CHECK(folder.HeightError("Both.raw") == ErrorCode::Unsupported);
    const TerrainWeightFormatRef raw = folder.formats.FindWeight("A.raw");
    REQUIRE(raw);
    CHECK(folder.formats.AddWeight(raw.format).Error() == ErrorCode::AlreadyExists);
    folder.formats.RemoveWeight(*raw.format);
    CHECK(!folder.formats.FindWeight("A.raw") && !folder.formats.FindWeight("A.r8"));
    CHECK(folder.formats.FindHeight("A.raw") && folder.formats.FindWeight("A.png"));
    REQUIRE(folder.formats.AddWeight(raw.format));
    TerrainWeightImage image;
    CHECK(!folder.Open("Both.raw", image).IsError() && Holds(image, 2, 2, bytes));
}

TEST(TerrainWeightFiles_JoinsTiles) {
    WeightFolder folder;
    REQUIRE(folder.created);
    // 타일은 1 × 2다.
    const uint8 left[] = {1, 2};
    const uint8 right[] = {3, 4};
    REQUIRE(folder.Write("Snow_x0_y0.r8", left) && folder.Write("Snow_x1_y0.r8", right));
    for (const StringView size : {StringView("Snow_x0_y0.json"), StringView("Snow_x1_y0.json")}) {
        REQUIRE(folder.WriteText(size, "{\"width\": 1, \"height\": 2, \"bpp\": 8}"));
    }

    TerrainWeightImage image;
    const uint8 joined[] = {1, 3, 2, 4};
    CHECK(folder.Open("Snow_x<x>_y<y>.r8", image).outcome == TerrainFileOutcome::Success);
    CHECK(Holds(image, 2, 2, joined));
}

TEST(TerrainWeightFiles_WritesAndReadsBack) {
    WeightFolder folder;
    REQUIRE(folder.created);
    TerrainWeightImage image;
    TerrainWeightImage back;
    for (const StringView name : {StringView("A.png"), StringView("B.raw"), StringView("C.r8")}) {
        for (const int32 height : {5, 3}) {
            REQUIRE(MakeWeights(5, height, image));
            CHECK(folder.Save(name, image).outcome == TerrainFileOutcome::Success);
            CHECK(folder.Open(name, back).outcome == TerrainFileOutcome::Success);
            CHECK(Holds(back, 5, height, image.values.View()));
        }
    }

    Array<uint8> text(folder.allocator);
    bool existed = false;
    REQUIRE(ReadWholeFile(FileTestFolder::Files(), folder.Path("B.json"), WeightFileMaxBytes, text,
                          existed) &&
            existed);
    CHECK(StringView(reinterpret_cast<const char*>(text.Data()), text.Size()) ==
          "{\n  \"width\": 5,\n  \"height\": 3,\n  \"bpp\": 8\n}\n");
}

// 새 지형의 크기에 맞추는 식은 높이와 같다: 넘치면 가운데, 모자라면 가장자리 값이다.
TEST(TerrainWeightFiles_FitsSizing) {
    TerrainSizing sizing;
    sizing.subsectionSizeQuads = 7;
    sizing.numSubsections = 1;
    sizing.componentCountX = 1;
    sizing.componentCountY = 1;
    for (const TerrainFileSize size :
         {TerrainFileSize{.width = 12, .height = 3}, TerrainFileSize{.width = 8, .height = 8}}) {
        TerrainWeightImage image;
        REQUIRE(MakeWeights(size.width, size.height, image));
        TerrainHeightImage wide;
        wide.size = size;
        for (const uint8 value : image.values) {
            REQUIRE(wide.values.TryPushBack(value));
        }

        Array<uint8> weights(TerrainAllocator());
        Array<uint16> heights(TerrainAllocator());
        REQUIRE(TerrainImportSizing::Fit(image.values.View(), size, sizing, weights));
        REQUIRE(TerrainImportSizing::Fit(wide.values.View(), size, sizing, heights));
        REQUIRE(weights.Size() == 64 && heights.Size() == 64);
        usize wrong = 0;
        for (usize index = 0; index < weights.Size(); ++index) {
            wrong += weights[index] == heights[index] ? 0u : 1u;
        }

        CHECK(wrong == 0);
        CHECK(TerrainImportSizing::Fit(image.values.View().Mid(1), size, sizing, weights).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(weights.IsEmpty());
    }
}

// 위 layer가 남긴 몫만 아래에 남는다. 섞지 않는 layer는 줄지도 줄이지도 않는다.
TEST(TerrainWeightFiles_ResolvesLayered) {
    constexpr usize LayerCount = 4;
    constexpr usize Mixed = 2;
    const uint8 source[LayerCount][4] = {
        {255, 200, 10, 0}, {255, 128, 90, 255}, {255, 60, 255, 7}, {0, 100, 255, 51}};
    uint8 values[LayerCount][4] = {};
    TerrainLayeredWeights layers[LayerCount];
    for (const bool hasUnblended : {false, true}) {
        for (usize layer = 0; layer < LayerCount; ++layer) {
            for (usize vertex = 0; vertex < 4; ++vertex) {
                values[layer][vertex] = source[layer][vertex];
            }

            layers[layer] = {.values = Span<uint8>(values[layer]),
                             .isBlended = !(hasUnblended && layer == Mixed)};
        }

        REQUIRE(ResolveLayeredWeights(Span<const TerrainLayeredWeights>(layers)));
        for (usize vertex = 0; vertex < 4; ++vertex) {
            // 위에서 아래로 남은 비율을 이어 곱한다. 마지막에 한 번 반올림한다.
            double rest = 1.0;
            int32 sum = 0;
            for (usize layer = LayerCount; layer-- > 0;) {
                if (!layers[layer].isBlended) {
                    CHECK(values[layer][vertex] == source[layer][vertex]);
                    continue;
                }

                const double expected = source[layer][vertex] * rest;
                CHECK(math::Abs(values[layer][vertex] - expected) <= 0.501);
                rest *= 1.0 - source[layer][vertex] / 255.0;
                sum += values[layer][vertex];
            }

            CHECK(sum <= 257);
        }

        // 맨 위는 그대로이고, 위가 꽉 차면 아래는 0이다.
        CHECK(values[3][1] == 100 && values[1][2] == 0 && values[0][2] == 0);
        CHECK(values[2][2] == (hasUnblended ? 255 : 0));
    }

    // 위에서부터 40%, 남은 것의 60%, 나머지 모두다.
    uint8 low[] = {255};
    uint8 middle[] = {153};
    uint8 high[] = {102};
    const TerrainLayeredWeights stack[] = {{.values = Span<uint8>(low)},
                                           {.values = Span<uint8>(middle)},
                                           {.values = Span<uint8>(high)}};
    REQUIRE(ResolveLayeredWeights(Span<const TerrainLayeredWeights>(stack)));
    // 0.4, 0.6 · 0.6 = 0.36, 0.6 · 0.4 = 0.24(91.8과 61.2).
    CHECK(high[0] == 102 && middle[0] == 92 && low[0] == 61);
}

TEST(TerrainWeightFiles_LayeredRefusesSizes) {
    uint8 first[] = {10, 20};
    uint8 second[] = {30};
    const TerrainLayeredWeights layers[] = {{.values = Span<uint8>(first)},
                                            {.values = Span<uint8>(second)}};
    CHECK(ResolveLayeredWeights(Span<const TerrainLayeredWeights>(layers)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(first[0] == 10 && first[1] == 20 && second[0] == 30);
    CHECK(ResolveLayeredWeights({}));
}

} // namespace rocks::terrain_file_test::weight_files_tests_file

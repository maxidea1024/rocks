#include "LayeredVisualizeSelfTest.h"

#include "GBufferDTestDesc.h"
#include "LayeredVisualizeCases.h"
#include "RenderGraphTestRig.h"
#include "SandboxShaders.h"
#include "TexelCodec.h"
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Platform/PlatformMath.h>
#include <RenderData/ViewDesc.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/LayeredSurfaceTargets.h>
#include <Renderer/LayeredVisualizeGpu.h>
#include <Renderer/LayeredVisualizeLabels.h>
#include <Renderer/MiniFont.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/SceneGpuFrame.h>
#include <Shared/LayeredVisualizeLayout.h>
#include <stdio.h>
#include <string.h>

namespace sandbox {

namespace layered_visualize_test {

using namespace rocks;
using namespace rocks::render;

// 장면 텍스처는 격자보다 크고 view는 안쪽에 있다. 나머지 화소는 틀린 자리를 읽으면 드러나는 값이다.
constexpr IntVec2 SceneSize{12, 5};
constexpr IntVec2 ViewMin{3, 2};
constexpr uint32 OutsideWord = 0xA5A5A5A5u;
// 표의 열 둘과 묶음 둘이 들어간다.
constexpr IntVec2 TargetSize{640, 704};
constexpr IntVec2 CellSize{TargetSize.x / LayeredVisualizeGrid.x,
                           TargetSize.y / LayeredVisualizeGrid.y};
constexpr uint32 TableColumns = 2;
constexpr uint32 TableBlocks = 2;
constexpr Vec3d ViewForward(1.0, 0.0, 0.0);
// 덮기 전 화면의 byte다.
constexpr uint8 Screen[4] = {204, 102, 153, 255};

constexpr uint32 SliceCount =
    LayeredExtraWordSlice + LayeredVisualizeCase::MaxWords - LayeredTargetWords;
constexpr usize SceneTexels = static_cast<usize>(SceneSize.x * SceneSize.y);
constexpr usize TargetBytes = static_cast<usize>(TargetSize.x * TargetSize.y) * 4;

// LayeredVisualize.rsf의 식이다.
constexpr double DimScale = 0.25;
constexpr double MinShade = 0.35;
constexpr double PanelScale = 0.2;
constexpr double HueStep = 0.61803399;
constexpr int32 ProbeRadius = 4;
// 법선의 양자화와 byte 반올림이다.
constexpr double ColorTolerance = 2.0;
// 표에 셋째 자리까지 찍은 값의 오차와, 최상층 법선 11 bit의 오차다.
constexpr double NumberTolerance = 0.0011;
constexpr double NormalTolerance = 0.003;

constexpr LayeredVisualization ColorModes[] = {
    LayeredVisualization::ClosureCount, LayeredVisualization::ByteCount,
    LayeredVisualization::StorageKind, LayeredVisualization::Closures};
constexpr uint32 ColorModeCount = 4;
constexpr uint32 PassCount = ColorModeCount + LayeredVisualizeCaseCount;

struct Scene {
    bool layered = true;
    LayeredVisualizeCase cases[LayeredVisualizeCaseCount];
};

// ---- CPU의 색(sRGB 부호 값) ----

Vec3d Turbo(double t) noexcept {
    constexpr double Terms[6][3] = {
        {0.13572138, 0.09140261, 0.10667330},      {4.61539260, 2.19418839, 12.64194608},
        {-42.66032258, 4.84296658, -60.58204836},  {132.13108234, -14.18503333, 110.36276771},
        {-152.94239396, 4.27729857, -89.90310912}, {59.28637943, 2.82956604, 27.34824973}};
    double sums[3] = {};
    double power = 1.0;
    for (const auto& term : Terms) {
        for (uint32 channel = 0; channel < 3; ++channel) {
            sums[channel] += term[channel] * power;
        }

        power *= t;
    }

    return Vec3d(math::Clamp(sums[0], 0.0, 1.0), math::Clamp(sums[1], 0.0, 1.0),
                 math::Clamp(sums[2], 0.0, 1.0));
}

Vec3d ByteCountColor(uint32 bytes) noexcept {
    const double count = bytes;
    double place = math::Min((count - 64.0) / 64.0, 1.0) * 0.25 + 0.75;
    if (bytes < 32) {
        place = math::Max((count - 16.0) / 32.0, 0.0) * 0.25 + 0.25;
    } else if (bytes < 64) {
        place = (count - 32.0) / 32.0 * 0.25 + 0.5;
    }

    return Turbo(place);
}

Vec3d KindColor(uint32 kind) noexcept {
    const double saturation = (kind & 1u) != 0 ? 0.9 : 0.55;
    const auto channel = [&](double offset) noexcept {
        const double turn = kind * HueStep + offset / 6.0;
        const double k = (turn - math::Floor(turn)) * 6.0;
        const double ramp = math::Clamp(math::Abs(k - 3.0) - 1.0, 0.0, 1.0);
        return 0.95 * (1.0 + (ramp - 1.0) * saturation);
    };
    return Vec3d(channel(0.0), channel(4.0), channel(2.0));
}

Vec3d ClosureColor(const Vec3d& color) noexcept {
    return Vec3d(LinearToSrgb(math::Min(color.x, 1.0)), LinearToSrgb(math::Min(color.y, 1.0)),
                 LinearToSrgb(math::Min(color.z, 1.0)));
}

Vec3d ScreenColor(double scale) noexcept {
    return Vec3d(Screen[0], Screen[1], Screen[2]) * (scale / 255.0);
}

// 사례의 closure 하나가 보여야 하는 색이다.
Vec3d ExpectedColor(const LayeredVisualizeCase& drawn, LayeredVisualization mode,
                    uint32 closure) noexcept {
    if (drawn.kind == LayeredKindNone) {
        return ScreenColor(DimScale);
    }

    if (closure >= drawn.closures) {
        return Vec3d(0.0, 0.0, 0.0);
    }

    Vec3d color = Turbo(static_cast<double>(drawn.closures) / LayeredMaxClosures);
    if (mode == LayeredVisualization::ByteCount) {
        color = ByteCountColor(drawn.bytes);
    } else if (mode == LayeredVisualization::StorageKind) {
        color = KindColor(drawn.kind);
    } else if (mode == LayeredVisualization::Closures) {
        color = ClosureColor(drawn.colors[closure]);
    }

    const double facing = math::Abs(Dot(drawn.normals[closure], ViewForward));
    return color * (MinShade + (1.0 - MinShade) * facing);
}

// ---- 그린 화면 읽기 ----

const uint8* TexelAt(Span<const uint8> image, int32 x, int32 y) noexcept {
    return &image[(static_cast<usize>(y) * static_cast<usize>(TargetSize.x) +
                   static_cast<usize>(x)) *
                  4];
}

bool HasColor(Span<const uint8> image, int32 x, int32 y, const Vec3d& color,
              const char* what) noexcept {
    const uint8* const texel = TexelAt(image, x, y);
    const double expected[3] = {color.x * 255.0, color.y * 255.0, color.z * 255.0};
    bool same = true;
    for (uint32 channel = 0; channel < 3; ++channel) {
        same = same && math::Abs(texel[channel] - expected[channel]) <= ColorTolerance;
    }

    if (!same) {
        printf("    %s at (%d, %d): GPU (%u, %u, %u) expected (%.1f, %.1f, %.1f)\n", what, x, y,
               texel[0], texel[1], texel[2], expected[0], expected[1], expected[2]);
    }

    return same;
}

// 표의 글자 하나다. 글꼴에 없는 모양이면 0이다.
char GlyphAt(Span<const uint8> image, int32 left, int32 top) noexcept {
    for (int32 code = MiniFontFirstCode; code < MiniFontLastCode; ++code) {
        bool same = true;
        for (int32 texel = 0; same && texel < MiniFontCharacterSize * MiniFontCharacterSize;
             ++texel) {
            const int32 x = texel % MiniFontCharacterSize;
            const int32 y = texel / MiniFontCharacterSize;
            const Vec3d color =
                MiniFontTexel(code, x, y) ? Vec3d(1.0, 1.0, 1.0) : ScreenColor(PanelScale);
            const uint8* const actual = TexelAt(image, left + x, top + y);
            same = math::Abs(actual[0] - color.x * 255.0) <= ColorTolerance &&
                   math::Abs(actual[1] - color.y * 255.0) <= ColorTolerance;
        }

        if (same) {
            return static_cast<char>(code);
        }
    }

    return 0;
}

// 표의 칸 하나의 글자다.
struct CellText {
    char glyphs[LayeredVisualizeColumnGlyphs + 1] = {};
};

CellText ReadCell(Span<const uint8> image, uint32 column, uint32 top, uint32 row) noexcept {
    CellText text;
    for (uint32 index = 0; index < LayeredVisualizeColumnGlyphs; ++index) {
        const uint32 x = LayeredVisualizeValueX + (column * LayeredVisualizeColumnGlyphs + index) *
                                                      LayeredVisualizeGlyphSize;
        const char glyph = GlyphAt(image, static_cast<int32>(x),
                                   static_cast<int32>(top + row * LayeredVisualizeRowStep));
        text.glyphs[index] = glyph == 0 ? '?' : glyph;
    }

    return text;
}

// 부호 자리 하나를 띄우고 쓴 이름과, 그 뒤의 빈칸이다.
bool IsText(const CellText& cell, const char* text) noexcept {
    const usize count = strlen(text);
    bool same = cell.glyphs[0] == ' ' && count < LayeredVisualizeColumnGlyphs;
    for (usize index = 1; same && index < LayeredVisualizeColumnGlyphs; ++index) {
        same = cell.glyphs[index] == (index <= count ? text[index - 1] : ' ');
    }

    return same;
}

// 숫자 하나(부호, 다섯 글자, 빈칸)를 읽는다.
bool ReadNumber(const char* glyphs, double& out) noexcept {
    double value = 0.0;
    double scale = 0.0;
    uint32 digits = 0;
    for (uint32 index = 1; index < LayeredVisualizeNumberGlyphs - 1; ++index) {
        const char glyph = glyphs[index];
        if (glyph == '.' && scale == 0.0 && digits > 0) {
            scale = 1.0;
        } else if (glyph >= '0' && glyph <= '9') {
            value = value * 10.0 + (glyph - '0');
            scale *= 10.0;
            ++digits;
        } else if (glyph != ' ' || digits > 0) {
            return false;
        }
    }

    const bool negative = glyphs[0] == '-';
    out = (negative ? -value : value) / (scale > 0.0 ? scale : 1.0);
    return digits > 0 && (negative || glyphs[0] == ' ') &&
           glyphs[LayeredVisualizeNumberGlyphs - 1] == ' ';
}

bool AreNumbers(const CellText& cell, uint32 count, const Vec3d& values,
                double tolerance) noexcept {
    const double expected[3] = {values.x, values.y, values.z};
    bool same = true;
    for (uint32 index = 0; same && index < count; ++index) {
        double actual = 0.0;
        // 숫자 넷만 찍으므로 큰 수는 마지막 자리가 굵다.
        const double step = math::Abs(expected[index]) >= 9.9995 ? 0.0051 : 0.0;
        same = ReadNumber(cell.glyphs + index * LayeredVisualizeNumberGlyphs, actual) &&
               math::Abs(actual - expected[index]) <= tolerance + step;
    }

    for (uint32 index = count * LayeredVisualizeNumberGlyphs;
         same && index < LayeredVisualizeColumnGlyphs; ++index) {
        same = cell.glyphs[index] == ' ';
    }

    return same;
}

// ---- 시험 ----

class Run {
public:
    Run(RenderGraphTestRig& rig, ShaderSet& shaders) noexcept
        : rig_(rig), shaders_(shaders), visualizer_(rig.allocator), image_(rig.allocator) {
    }

    void Compare(const Scene& scene) noexcept {
        RenderHandle targets[PassCount] = {};
        if (!Draw(scene, targets)) {
            return;
        }

        for (uint32 index = 0; index < PassCount; ++index) {
            if (!rig_.ReadTexture(targets[index], image_.View())) {
                continue;
            }

            if (index < ColorModeCount) {
                CompareColors(scene, ColorModes[index]);
            } else {
                CompareTable(scene.cases[index - ColorModeCount], index - ColorModeCount);
            }
        }
    }

    bool Open() noexcept {
        const bool opened = visualizer_.Open(shaders_).IsOk();
        rig_.Check(opened, "the visualization shader opens");
        const bool sized = image_.TryResize(TargetBytes).IsOk();
        rig_.Check(sized, "the image fits in memory");
        return opened && sized;
    }

private:
    // 장면 텍스처의 설명이다. 장이 하나면 배열이 아니다.
    static graphics::TextureDesc SceneDesc(graphics::PixelFormat format, uint32 slices) noexcept {
        graphics::TextureDesc desc;
        desc.width = static_cast<uint32>(SceneSize.x);
        desc.height = static_cast<uint32>(SceneSize.y);
        desc.format = format;
        desc.usage = graphics::TextureUsage::Sampled;
        if (slices > 1) {
            desc.dimension = graphics::TextureDimension::Texture2DArray;
            desc.arraySize = slices;
        }

        return desc;
    }

    // 화소마다 한 값인 텍스처를 올린다. 자리는 (slice, 사례)다. view 밖은 OutsideWord다.
    template <class ValueOf>
    GraphTexture Upload(RenderGraph& graph, const graphics::TextureDesc& desc, const char* name,
                        ValueOf valueOf) noexcept {
        Array<uint32> texels(rig_.allocator);
        if (!texels.TryResize(SceneTexels * desc.arraySize)) {
            return GraphTexture{};
        }

        for (usize index = 0; index < texels.Size(); ++index) {
            const int32 place = static_cast<int32>(index % SceneTexels);
            const IntVec2 inside(place % SceneSize.x - ViewMin.x, place / SceneSize.x - ViewMin.y);
            const bool drawn = inside.x >= 0 && inside.y >= 0 &&
                               inside.x < LayeredVisualizeGrid.x &&
                               inside.y < LayeredVisualizeGrid.y;
            texels[index] =
                drawn ? valueOf(static_cast<uint32>(index / SceneTexels),
                                static_cast<uint32>(inside.y * LayeredVisualizeGrid.x + inside.x))
                      : OutsideWord;
        }

        auto texture = graph.CreateTexture(desc, name);
        const bool uploaded =
            texture &&
            graph
                .UploadTexture(texture.Value(), 0,
                               Span<const uint8>(reinterpret_cast<const uint8*>(texels.Data()),
                                                 texels.Size() * sizeof(uint32)))
                .IsOk();
        rig_.Check(uploaded, name);
        return uploaded ? texture.Value() : GraphTexture{};
    }

    GraphTexture UploadScreen(RenderGraph& graph) noexcept {
        graphics::TextureDesc desc;
        desc.width = static_cast<uint32>(TargetSize.x);
        desc.height = static_cast<uint32>(TargetSize.y);
        desc.format = graphics::PixelFormat::RGBA8Unorm;
        desc.usage = graphics::TextureUsage::Sampled;
        for (usize index = 0; index < TargetBytes; ++index) {
            image_[index] = Screen[index % 4];
        }

        auto texture = graph.CreateTexture(desc, "LayeredVisualizeTestScreen");
        const bool uploaded =
            texture && graph.UploadTexture(texture.Value(), 0, image_.View()).IsOk();
        rig_.Check(uploaded, "the screen to cover is uploaded");
        return uploaded ? texture.Value() : GraphTexture{};
    }

    // 고를 화소의 출력 픽셀이다. 테두리가 표의 글자를 덮지 않는 자리다.
    static IntVec2 ProbeOf(uint32 index) noexcept {
        const int32 column = static_cast<int32>(index) % LayeredVisualizeGrid.x;
        const bool first = static_cast<int32>(index) < LayeredVisualizeGrid.x;
        return IntVec2(column * CellSize.x + CellSize.x / 2, first ? 10 : TargetSize.y - 6);
    }

    bool FillInputs(RenderGraph& graph, const Scene& scene,
                    LayeredVisualizeInputs& inputs) noexcept {
        inputs.storage.layered = scene.layered;
        inputs.storage.bytesPerPixel = scene.layered ? (SliceCount + 1) * 4 : 16;
        inputs.storage.closures = scene.layered ? LayeredMaxClosures : 1;
        if (scene.layered) {
            inputs.layeredSurface =
                Upload(graph, SceneDesc(LayeredSurfaceFormat, SliceCount),
                       "LayeredVisualizeTestWords", [&](uint32 slice, uint32 index) noexcept {
                           // 산란 데이터의 장은 시각화가 읽지 않는다.
                           if (slice >= LayeredScatterSlice && slice < LayeredExtraWordSlice) {
                               return OutsideWord;
                           }

                           const uint32 word =
                               slice < LayeredTargetWords ? slice : slice - LayeredScatterWords;
                           const LayeredVisualizeCase& drawn = scene.cases[index];
                           return word < drawn.wordCount ? drawn.words[word] : 0u;
                       });
            inputs.layeredTopLayer =
                Upload(graph, SceneDesc(LayeredSurfaceFormat, 1), "LayeredVisualizeTestTopLayer",
                       [&](uint32, uint32 index) noexcept { return scene.cases[index].topLayer; });
        } else {
            const graphics::TextureDesc descs[4] = {
                SceneDesc(RendererGBufferAFormat, 1), SceneDesc(RendererGBufferBFormat, 1),
                SceneDesc(RendererGBufferCFormat, 1),
                GBufferDTestDesc(SceneDesc(RendererGBufferDFormat, 1))};
            GraphTexture* const slots[4] = {&inputs.gbufferA, &inputs.gbufferB, &inputs.gbufferC,
                                            &inputs.gbufferD};
            for (uint32 slot = 0; slot < 4; ++slot) {
                *slots[slot] = Upload(graph, descs[slot], "LayeredVisualizeTestGBuffer",
                                      [&](uint32, uint32 index) noexcept {
                                          return scene.cases[index].gbuffer[slot];
                                      });
            }
        }

        auto font = AddMiniFontTexture(graph);
        rig_.Check(font.IsOk(), "the font is uploaded");
        inputs.font = font ? font.Value() : GraphTexture{};
        inputs.color = UploadScreen(graph);
        inputs.viewRectMin = ViewMin;
        inputs.viewRectSize = LayeredVisualizeGrid;
        inputs.viewForward = ViewForward;
        inputs.targetSize = TargetSize;
        inputs.targetFormat = graphics::PixelFormat::RGBA8Unorm;
        return font && !inputs.color.IsNull();
    }

    bool Draw(const Scene& scene, RenderHandle (&targets)[PassCount]) noexcept {
        Array<RenderHandle> retired(rig_.allocator);
        RenderGraph graph(rig_.Desc());
        const SceneGpuFrame frame{rig_.device, rig_.handles, graph, rig_.cache, shaders_, retired};
        LayeredVisualizeInputs inputs;
        bool built = FillInputs(graph, scene, inputs);
        graphics::TextureDesc desc;
        desc.width = static_cast<uint32>(TargetSize.x);
        desc.height = static_cast<uint32>(TargetSize.y);
        desc.format = inputs.targetFormat;
        desc.usage = graphics::TextureUsage::RenderTarget;
        for (uint32 index = 0; built && index < PassCount; ++index) {
            const bool colors = index < ColorModeCount;
            inputs.mode = colors ? ColorModes[index] : LayeredVisualization::Properties;
            inputs.probe = colors ? IntVec2(-1, -1) : ProbeOf(index - ColorModeCount);
            auto target = graph.CreateTexture(desc, "LayeredVisualizeTestTarget");
            built = target.IsOk();
            inputs.target = built ? target.Value() : GraphTexture{};
            built = built && visualizer_.AddPass(frame, inputs).IsOk();
            auto exported =
                built ? graph.ExportTexture(target.Value(), graphics::ResourceAccess::CopySource)
                      : Result<RenderHandle>::Failure(ErrorCode::InvalidArgument);
            built = exported.IsOk();
            targets[index] = built ? exported.Value() : RenderHandle{};
        }

        return rig_.Execute(graph, built, "the visualization graph executes");
    }

    void CompareColors(const Scene& scene, LayeredVisualization mode) noexcept {
        const Span<const uint8> image = image_.View();
        const bool tiled = mode == LayeredVisualization::Closures;
        constexpr int32 Columns = static_cast<int32>(LayeredVisualizeTileColumns);
        constexpr int32 Rows = static_cast<int32>(LayeredVisualizeTileRows);
        const int32 tileCount = tiled ? Columns * Rows : 1;
        bool same = true;
        for (int32 tile = 0; tile < tileCount; ++tile) {
            for (uint32 index = 0; index < LayeredVisualizeCaseCount; ++index) {
                // 색 표본과 화소의 경계를 피한 자리다.
                const int32 column = static_cast<int32>(index) % LayeredVisualizeGrid.x;
                const int32 row = static_cast<int32>(index) / LayeredVisualizeGrid.x;
                IntVec2 place(column * CellSize.x + CellSize.x / 2,
                              row * CellSize.y + CellSize.y * 3 / 4);
                Vec3d expected = ExpectedColor(scene.cases[index], mode, 0);
                if (tiled) {
                    place = IntVec2((tile % Columns * TargetSize.x + place.x) / Columns,
                                    (tile / Columns * TargetSize.y + place.y) / Rows);
                    expected = tile == 0 ? ScreenColor(1.0)
                                         : ExpectedColor(scene.cases[index], mode,
                                                         static_cast<uint32>(tile - 1));
                }

                same = HasColor(image, place.x, place.y, expected, scene.cases[index].name) && same;
            }
        }

        rig_.Check(same, "every pixel has the color of its case");
        CheckSwatches(scene, mode);
    }

    void CheckSwatches(const Scene& scene, LayeredVisualization mode) noexcept {
        constexpr uint32 Bytes[] = {16, 32, 64, 96, 128};
        const LayeredVisualizeStorage storage{scene.layered, 16, 1};
        const LayeredVisualizeLegend legend = MakeLayeredVisualizeLegend(mode, storage);
        bool same = true;
        for (uint32 index = 0; index < legend.count; ++index) {
            Vec3d color = Turbo((index + 1.0) / LayeredMaxClosures);
            if (mode == LayeredVisualization::ByteCount) {
                color = ByteCountColor(Bytes[index]);
            } else if (mode == LayeredVisualization::StorageKind) {
                color = KindColor(legend.firstKind + index);
            }

            const int32 middle = static_cast<int32>(LayeredVisualizeSwatchSize / 2);
            const int32 x = static_cast<int32>(LayeredVisualizeTextX) + middle;
            const int32 y =
                static_cast<int32>(LayeredVisualizeTableY + index * LayeredVisualizeRowStep) +
                middle;
            same = HasColor(image_.View(), x, y, color, "swatch") && same;
        }

        rig_.Check(same, "the swatches have the colors of the legend");
    }

    void CheckCell(const LayeredVisualizeCase& drawn, const CellText& cell, bool same,
                   const char* row, uint32 closure) noexcept {
        if (!same) {
            printf("    %s, %s, closure %u: read \"%s\"\n", drawn.name, row, closure + 1,
                   cell.glyphs);
        }

        tableSame_ = tableSame_ && same;
    }

    void ComparePixelRows(const LayeredVisualizeCase& drawn, uint32 index) noexcept {
        const Span<const uint8> image = image_.View();
        const auto read = [&](uint32 row) noexcept {
            return ReadCell(image, 0, LayeredVisualizeTableY, row);
        };
        const auto check = [&](uint32 row, const char* name, uint32 count, const Vec3d& values,
                               double tolerance) noexcept {
            const CellText cell = read(row);
            CheckCell(drawn, cell,
                      count == 0 ? IsText(cell, "-") : AreNumbers(cell, count, values, tolerance),
                      name, 0);
        };
        const uint32 columns = static_cast<uint32>(LayeredVisualizeGrid.x);
        check(LayeredVisualizeRowPixel, "pixel", 2, Vec3d(index % columns, index / columns, 0.0),
              0.0);
        const CellText storage = read(LayeredVisualizeRowStorage);
        CheckCell(drawn, storage, IsText(storage, drawn.name), "storage", 0);
        check(LayeredVisualizeRowClosures, "closures", 1, Vec3d(drawn.closures, 0.0, 0.0), 0.0);
        check(LayeredVisualizeRowBytes, "bytes", 1, Vec3d(drawn.bytes, 0.0, 0.0), 0.0);
        check(LayeredVisualizeRowSharedNormals, "shared normals", 1, Vec3d(drawn.bases, 0.0, 0.0),
              0.0);
        const uint32 stored = drawn.kind == LayeredKindNone ? 0u : 1u;
        check(LayeredVisualizeRowOcclusion, "occlusion", stored, Vec3d(drawn.occlusion, 0.0, 0.0),
              NumberTolerance);
        check(LayeredVisualizeRowTopRoughness, "top roughness", stored,
              Vec3d(drawn.topRoughness, 0.0, 0.0), NumberTolerance);
        check(LayeredVisualizeRowTopNormal, "top normal", stored * 3, drawn.topNormal,
              NormalTolerance);
    }

    CellText ReadClosureCell(uint32 closure, uint32 columns, uint32 row) const noexcept {
        const uint32 top = LayeredVisualizeBlockY + closure / columns * LayeredVisualizeBlockHeight;
        return ReadCell(image_.View(), closure % columns, top, row);
    }

    void CompareTable(const LayeredVisualizeCase& drawn, uint32 index) noexcept {
        const Span<const uint8> image = image_.View();
        // 다층 저장은 여덟 층까지라 열 둘과 묶음 둘이고, GBuffer 저장은 열 하나다.
        const uint32 columns = drawn.kind == LayeredVisualizeKindGBuffer ? 1u : TableColumns;
        tableSame_ = true;
        ComparePixelRows(drawn, index);
        for (uint32 closure = 0; closure < math::Min(drawn.closures, columns * TableBlocks);
             ++closure) {
            const CellText number = ReadClosureCell(closure, columns, LayeredVisualizeRowClosure);
            CheckCell(drawn, number, AreNumbers(number, 1, Vec3d(closure + 1.0, 0.0, 0.0), 0.0),
                      "closure", closure);
            const CellText normal = ReadClosureCell(closure, columns, LayeredVisualizeRowNormal);
            CheckCell(drawn, normal, AreNumbers(normal, 3, drawn.normals[closure], NormalTolerance),
                      "normal", closure);
        }

        for (uint32 line = 0; line < drawn.rowCount; ++line) {
            const LayeredVisualizeRow& row = drawn.rows[line];
            const CellText cell = ReadClosureCell(row.closure, columns, row.row);
            char name[24];
            snprintf(name, sizeof(name), "row %u", row.row);
            CheckCell(drawn, cell,
                      row.text != nullptr
                          ? IsText(cell, row.text)
                          : AreNumbers(cell, row.count, row.values, NumberTolerance + row.slack),
                      name, row.closure);
        }

        rig_.Check(tableSame_, "the table shows the values of the pixel");
        // 표의 오른쪽은 원래 화면이고, 고른 화소의 테두리는 노란색이다.
        const IntVec2 probe = ProbeOf(index);
        rig_.Check(HasColor(image, TargetSize.x - 1, TargetSize.y / 2, ScreenColor(1.0),
                            "outside the table") &&
                       HasColor(image, probe.x + ProbeRadius, probe.y, Vec3d(1.0, 1.0, 0.0),
                                "the outline"),
                   "the table and the outline are where they belong");
    }

    RenderGraphTestRig& rig_;
    ShaderSet& shaders_;
    LayeredVisualizeGpu visualizer_;
    // 올리는 화면과 읽은 화면이 함께 쓴다.
    Array<uint8> image_;
    bool tableSame_ = true;
};

} // namespace layered_visualize_test

rocks::uint32 RunLayeredVisualizeChecks(const char* name, rocks::graphics::Device& device,
                                        rocks::Allocator& allocator) noexcept {
    using namespace layered_visualize_test;
    RenderGraphTestRig rig(device, allocator, name, "layered surface visualization");
    ShaderSet* const set = shaders::ActiveSet();
    if (set == nullptr) {
        rig.Check(false, "the active engine shader set is ready");
        return rig.Finish();
    }

    {
        Run run(rig, *set);
        if (run.Open()) {
            Scene scene;
            for (uint32 index = 0; index < LayeredVisualizeCaseCount; ++index) {
                scene.cases[index] = MakeLayeredVisualizeCase(index);
            }

            run.Compare(scene);
            scene.layered = false;
            for (uint32 index = 0; index < LayeredVisualizeCaseCount; ++index) {
                scene.cases[index] = MakeGBufferVisualizeCase(index);
            }

            run.Compare(scene);
        }
    }

    return rig.Finish();
}

} // namespace sandbox

#include "BlendSpaceSelfTest.h"

#include "DemoCapture.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/ScopeExit.h>
#include <ToolElements/Colors/ColorSpectrum.h>
#include <ToolElements/Colors/ColorSquare.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/PaintList.h>
#include <UiCore/Rendering/SurfaceRecorder.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Colors/ColorPickerMath.h>
#include <UiFramework/Effects/OffscreenLayer.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogBlendSpaceSelfTest{"UiDemo.BlendSpaceSelfTest"};

enum BlendSpaceFailure : int {
    BlendSetupFailed = 310,
    BlendGammaWrong = 311,
    BlendLinearWrong = 312,
    BlendOpaqueWrong = 313,
    BlendImageWrong = 314,
    BlendTargetImageWrong = 315,
    BlendSurfaceWrong = 316,
    BlendPickerWrong = 317
};

constexpr usize RgbaBytes = 4;
constexpr usize RgbChannels = 3;
constexpr float ByteMax = 255.0f;
// 허용 오차(byte)다: 8비트 저장 한 번의 반올림이다.
constexpr int32 ByteTolerance = 1;
constexpr LinearColor Black{0, 0, 0, 1};

// 256단계 회색을 칸 하나씩 그리는 판이다(16 × 16칸, 한 칸 8 px). 칸 가운데 화소를 본다.
constexpr uint32 GrayLevels = 256;
constexpr uint32 GrayCellsPerRow = 16;
constexpr uint32 GrayCellPixels = 8;
constexpr uint32 GrayBoardPixels = GrayCellsPerRow * GrayCellPixels;
constexpr uint32 GrayCellCenter = GrayCellPixels / 2;

// 반투명 견본이다: 바탕 #101014 위에 흰색 #FFFFFF0D(에디터 강조 줄)와 #26A0DA80, 검정 #00000080.
constexpr Color BackdropColor{0x10, 0x10, 0x14, 0xFF};
constexpr Color BlendColors[] = {
    {0xFF, 0xFF, 0xFF, 0x0D}, {0x26, 0xA0, 0xDA, 0x80}, {0x00, 0x00, 0x00, 0x80}};
constexpr uint32 BlendCellPixels = 8;
constexpr uint32 BlendCells = static_cast<uint32>(sizeof(BlendColors) / sizeof(BlendColors[0]));
constexpr uint32 BlendWidth = BlendCellPixels * BlendCells;

struct TargetTexture {
    UiRenderer& renderer;
    UiTextureId id{};

    explicit TargetTexture(UiRenderer& owner) noexcept : renderer(owner) {
    }

    TargetTexture(const TargetTexture&) = delete;
    TargetTexture& operator=(const TargetTexture&) = delete;

    ~TargetTexture() {
        if (!id.IsNull()) {
            renderer.ReleaseTexture(id);
        }
    }

    bool Create(uint32 width, uint32 height, UiTargetBlendSpace space) noexcept {
        auto made = renderer.CreateRenderTarget(width, height, UiTextureSampling::Image, space);
        if (made) {
            id = made.Value();
        }

        return static_cast<bool>(made);
    }
};

struct Capture {
    explicit Capture(Allocator& allocator) noexcept : rgba(allocator) {
    }

    int32 At(uint32 x, uint32 y, usize channel) const noexcept {
        return rgba[(static_cast<usize>(y) * width + x) * RgbaBytes + channel];
    }

    Array<uint8> rgba;
    uint32 width = 0;
};

bool Draw(Allocator& allocator, UiRenderer& renderer, const PaintList& list, UiTextureId target,
          uint32 width, uint32 height, LinearColor clear, Capture& out) noexcept {
    DrawBatch batch(allocator);
    UiDrawBuffer buffer(allocator);
    out.width = width;
    return batch.Build(list) &&
           DrawAndCapture(renderer, buffer, target, width, height, clear, batch, out.rgba) &&
           out.rgba.Size() == static_cast<usize>(width) * height * RgbaBytes;
}

Geometry CellGeometry(float left, float top, float width, float height) noexcept {
    return Geometry::Root({width, height}, {1, 0, 0, 1, left, top});
}

int Fail(int code, StringView what, uint32 index, int32 actual, int32 expected) noexcept {
    Log::Error(
        LogBlendSpaceSelfTest,
        "Blend space self-test failed: {Case} at {Index} shows {Actual}, expected {Expected}", what,
        index, actual, expected);
    return code;
}

// 부호화된 값 그대로 SrcAlpha, InvSrcAlpha로 섞은 값이다(UE Slate — 셰이더와 따로 구한 기준).
float EncodedBlend(uint8 source, uint8 backdrop, uint8 alpha) noexcept {
    const float a = static_cast<float>(alpha) / ByteMax;
    return static_cast<float>(source) * a + static_cast<float>(backdrop) * (1.0f - a);
}

uint8 ChannelOf(Color color, usize channel) noexcept {
    return channel == 0 ? color.r : channel == 1 ? color.g : color.b;
}

bool RecordBlendCells(PaintList& list) noexcept {
    for (uint32 cell = 0; cell < BlendCells; ++cell) {
        const Geometry geometry =
            CellGeometry(static_cast<float>(cell * BlendCellPixels), 0,
                         static_cast<float>(BlendCellPixels), static_cast<float>(BlendCellPixels));
        if (!list.TryAddBox({geometry, LinearColor::FromSRGB(BlendColors[cell]), 0})) {
            return false;
        }
    }

    return true;
}

// 반투명: 감마 타깃은 부호화된 값으로, 선형 타깃(월드 위젯)은 선형 값으로 섞는다.
int CheckTranslucentBlend(Allocator& allocator, UiRenderer& renderer) noexcept {
    PaintList list(allocator);
    TargetTexture gamma(renderer);
    TargetTexture linear(renderer);
    Capture encoded(allocator);
    Capture physical(allocator);
    const LinearColor backdrop = LinearColor::FromSRGB(BackdropColor);
    if (!RecordBlendCells(list) ||
        !gamma.Create(BlendWidth, BlendCellPixels, UiTargetBlendSpace::Gamma) ||
        !linear.Create(BlendWidth, BlendCellPixels, UiTargetBlendSpace::Linear) ||
        !Draw(allocator, renderer, list, gamma.id, BlendWidth, BlendCellPixels, backdrop,
              encoded) ||
        !Draw(allocator, renderer, list, linear.id, BlendWidth, BlendCellPixels, backdrop,
              physical)) {
        return Fail(BlendSetupFailed, "drawing translucent boxes", 0, 0, 0);
    }

    for (uint32 cell = 0; cell < BlendCells; ++cell) {
        const Color source = BlendColors[cell];
        const LinearColor sourceLinear = LinearColor::FromSRGB(source);
        const uint32 x = cell * BlendCellPixels + BlendCellPixels / 2;
        const LinearColor mixed = LinearColor::Lerp(backdrop, sourceLinear, sourceLinear.a);
        const Color mixedBytes = mixed.ToSRGB();
        for (usize channel = 0; channel < RgbChannels; ++channel) {
            const int32 expected =
                static_cast<int32>(EncodedBlend(ChannelOf(source, channel),
                                                ChannelOf(BackdropColor, channel), source.a) +
                                   0.5f);
            const int32 actual = encoded.At(x, BlendCellPixels / 2, channel);
            if (math::Abs(actual - expected) > ByteTolerance) {
                return Fail(BlendGammaWrong, "a translucent box on a gamma target", cell, actual,
                            expected);
            }

            const int32 linearExpected = ChannelOf(mixedBytes, channel);
            const int32 linearActual = physical.At(x, BlendCellPixels / 2, channel);
            if (math::Abs(linearActual - linearExpected) > ByteTolerance) {
                return Fail(BlendLinearWrong, "a translucent box on a linear target", cell,
                            linearActual, linearExpected);
            }
        }
    }

    return 0;
}

enum class GrayShape : uint8 {
    Solid,
    Rounded,
    Line
};

bool RecordGrayBoard(PaintList& list, GrayShape shape) noexcept {
    constexpr float Cell = static_cast<float>(GrayCellPixels);
    for (uint32 level = 0; level < GrayLevels; ++level) {
        const auto byte = static_cast<uint8>(level);
        const LinearColor gray = LinearColor::FromSRGB(Color{byte, byte, byte, 0xFF});
        const Geometry geometry =
            CellGeometry(static_cast<float>(level % GrayCellsPerRow) * Cell,
                         static_cast<float>(level / GrayCellsPerRow) * Cell, Cell, Cell);
        bool added = false;
        if (shape == GrayShape::Line) {
            const Vec2 points[] = {{0, Cell / 2}, {Cell, Cell / 2}};
            added = list.TryAddLines(geometry, points, {.color = gray, .thickness = Cell / 2}, 0)
                        .IsOk();
        } else {
            PaintBox box{geometry, gray, 0};
            if (shape == GrayShape::Rounded) {
                box.roundedBox = true;
                box.roundedSize = geometry.size;
                box.cornerRadius = {1, 1, 1, 1};
            }

            added = list.TryAddBox(box).IsOk();
        }

        if (!added) {
            return false;
        }
    }

    return true;
}

// 회색 판의 칸 가운데가 원래 값인지 본다.
int CheckGrayBoard(const Capture& board, int code, StringView what) noexcept {
    for (uint32 level = 0; level < GrayLevels; ++level) {
        const uint32 x = (level % GrayCellsPerRow) * GrayCellPixels + GrayCellCenter;
        const uint32 y = (level / GrayCellsPerRow) * GrayCellPixels + GrayCellCenter;
        for (usize channel = 0; channel < RgbChannels; ++channel) {
            const int32 actual = board.At(x, y, channel);
            if (math::Abs(actual - static_cast<int32>(level)) > ByteTolerance) {
                return Fail(code, what, level, actual, static_cast<int32>(level));
            }
        }
    }

    return 0;
}

// 불투명 색 0–255는 어느 그리기 종류로도 그대로다.
int CheckOpaqueColors(Allocator& allocator, UiRenderer& renderer) noexcept {
    struct Case {
        GrayShape shape;
        StringView name;
    };

    const Case cases[] = {{GrayShape::Solid, "an opaque box"},
                          {GrayShape::Rounded, "an opaque rounded box"},
                          {GrayShape::Line, "an opaque line"}};
    TargetTexture target(renderer);
    if (!target.Create(GrayBoardPixels, GrayBoardPixels, UiTargetBlendSpace::Gamma)) {
        return Fail(BlendSetupFailed, "creating the gray board", 0, 0, 0);
    }

    for (const Case& test : cases) {
        PaintList list(allocator);
        Capture board(allocator);
        if (!RecordGrayBoard(list, test.shape) ||
            !Draw(allocator, renderer, list, target.id, GrayBoardPixels, GrayBoardPixels, Black,
                  board)) {
            return Fail(BlendSetupFailed, test.name, 0, 0, 0);
        }

        if (const int checked = CheckGrayBoard(board, BlendOpaqueWrong, test.name); checked != 0) {
            return checked;
        }
    }

    return 0;
}

bool RecordImage(PaintList& list, UiTextureId texture, uint32 pixels) noexcept {
    PaintBox box{Geometry::Root({static_cast<float>(pixels), static_cast<float>(pixels)}, {}),
                 {1, 1, 1, 1},
                 0};
    box.resource = texture;
    return list.TryAddBox(box).IsOk();
}

// 정적 이미지(sRGB 텍스처)를 1:1로 그리면 원래 byte다.
int CheckStaticImage(Allocator& allocator, UiRenderer& renderer) noexcept {
    Array<uint8> pixels(allocator);
    for (uint32 level = 0; level < GrayLevels; ++level) {
        const auto byte = static_cast<uint8>(level);
        for (const uint8 value : {byte, byte, byte, static_cast<uint8>(0xFF)}) {
            if (!pixels.TryPushBack(value)) {
                return Fail(BlendSetupFailed, "allocating the image", level, 0, 0);
            }
        }
    }

    UiTextureDesc desc;
    desc.width = GrayCellsPerRow;
    desc.height = GrayCellsPerRow;
    auto image = renderer.CreateTexture(desc, pixels.View());
    if (!image) {
        return Fail(BlendSetupFailed, "creating the image", 0, 0, 0);
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(image.Value());
    };
    PaintList list(allocator);
    TargetTexture target(renderer);
    Capture drawn(allocator);
    if (!RecordImage(list, image.Value(), GrayCellsPerRow) ||
        !target.Create(GrayCellsPerRow, GrayCellsPerRow, UiTargetBlendSpace::Gamma) ||
        !Draw(allocator, renderer, list, target.id, GrayCellsPerRow, GrayCellsPerRow, Black,
              drawn)) {
        return Fail(BlendSetupFailed, "drawing the image", 0, 0, 0);
    }

    for (uint32 level = 0; level < GrayLevels; ++level) {
        const int32 actual = drawn.At(level % GrayCellsPerRow, level / GrayCellsPerRow, 0);
        if (math::Abs(actual - static_cast<int32>(level)) > ByteTolerance) {
            return Fail(BlendImageWrong, "an sRGB image", level, actual, static_cast<int32>(level));
        }
    }

    return 0;
}

// 렌더 타깃을 이미지로 그려도 원래 값이다(감마 = 끌기 미리보기, 선형 = 3D 장면 텍스처).
int CheckTargetAsImage(Allocator& allocator, UiRenderer& renderer,
                       UiTargetBlendSpace space) noexcept {
    const StringView what = space == UiTargetBlendSpace::Gamma
                                ? "a gamma target drawn as an image"
                                : "a linear target drawn as an image";
    PaintList board(allocator);
    PaintList image(allocator);
    TargetTexture source(renderer);
    TargetTexture target(renderer);
    Capture first(allocator);
    Capture second(allocator);
    if (!RecordGrayBoard(board, GrayShape::Solid) ||
        !source.Create(GrayBoardPixels, GrayBoardPixels, space) ||
        !target.Create(GrayBoardPixels, GrayBoardPixels, UiTargetBlendSpace::Gamma) ||
        !RecordImage(image, source.id, GrayBoardPixels) ||
        !Draw(allocator, renderer, board, source.id, GrayBoardPixels, GrayBoardPixels, Black,
              first) ||
        !Draw(allocator, renderer, image, target.id, GrayBoardPixels, GrayBoardPixels, Black,
              second)) {
        return Fail(BlendSetupFailed, what, 0, 0, 0);
    }

    return CheckGrayBoard(second, BlendTargetImageWrong, what);
}

// 반투명 견본 칸과 불투명 칸 하나를 그리는 부품이다(보관 표면 안팎에서 같은 내용).
class BlendProbe final : public Element {
    ROCKS_UI_ELEMENT(BlendProbe, Element)

public:
    explicit BlendProbe(Allocator& allocator) noexcept : Element(allocator) {
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return {static_cast<float>(BlendWidth), static_cast<float>(BlendCellPixels)};
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        constexpr float Cell = static_cast<float>(BlendCellPixels);
        for (uint32 cell = 0; cell < BlendCells; ++cell) {
            const Geometry geometry = GetGeometry().MakeChild(
                {Cell, Cell}, {1, 0, 0, 1, static_cast<float>(cell) * Cell, 0}, {}, {});
            // 칸마다 위 절반은 불투명한 같은 색 위에 겹친다(표면 안에서도 섞임이 일어난다).
            Color opaque = BlendColors[cell];
            opaque.a = 0xFF;
            const Geometry top = GetGeometry().MakeChild(
                {Cell, Cell / 2}, {1, 0, 0, 1, static_cast<float>(cell) * Cell, 0}, {}, {});
            const Color under = BlendColors[(cell + 1) % BlendCells];
            const Color solid{under.r, under.g, under.b, 0xFF};
            auto added = list.TryAddBox({top, LinearColor::FromSRGB(solid), layer});
            if (added) {
                added = list.TryAddBox({geometry, LinearColor::FromSRGB(BlendColors[cell]), layer});
            }

            if (!added) {
                return added;
            }
        }

        return Result<void>::Success();
    }
};

// 같은 내용을 바로 그린 것과 보관 표면을 거친 것이 같다. 불투명도가 1이 아니면 겹치지 않는 아래
// 절반만 견준다(겹친 칸은 묶음 불투명도와 칸마다의 불투명도가 뜻이 달라 같을 수 없다).
int CheckSurfacePath(Allocator& allocator, UiRenderer& renderer, UiTargetBlendSpace space,
                     float opacity) noexcept {
    const LinearColor backdrop = LinearColor::FromSRGB(BackdropColor);
    auto draw = [&](bool retained, Capture& out) noexcept {
        auto probe = SharedPtr<BlendProbe>::TryMake(allocator, allocator);
        auto layer = SharedPtr<OffscreenLayer>::TryMake(allocator, allocator);
        TargetTexture target(renderer);
        if (!probe || !layer || !target.Create(BlendWidth, BlendCellPixels, space) ||
            (retained && !layer.Value()->TryAddChild(probe.Value()))) {
            return false;
        }

        const SharedPtr<Element> root =
            retained ? SharedPtr<Element>(layer.Value()) : SharedPtr<Element>(probe.Value());
        const Geometry bounds = Geometry::Root(
            {static_cast<float>(BlendWidth), static_cast<float>(BlendCellPixels)}, {});
        if (!root->SetRenderOpacity(opacity) || !root->Prepass(1) || !root->Arrange(bounds)) {
            return false;
        }

        SurfaceRecorder recorder(allocator, renderer, space);
        UiDrawBuffer buffer(allocator);
        PaintList list(allocator);
        DrawBatch batch(allocator);
        out.width = BlendWidth;
        return recorder.Record(root, 1, BlendWidth, BlendCellPixels, buffer) &&
               (!retained || !layer.Value()->ManagedSurface().IsNull()) && root->Paint(list, 0) &&
               batch.Build(list) &&
               DrawAndCapture(renderer, buffer, target.id, BlendWidth, BlendCellPixels, backdrop,
                              batch, out.rgba) &&
               out.rgba.Size() == static_cast<usize>(BlendWidth) * BlendCellPixels * RgbaBytes;
    };
    Capture direct(allocator);
    Capture surface(allocator);
    if (!draw(false, direct) || !draw(true, surface)) {
        return Fail(BlendSetupFailed, "drawing through a retained surface", 0, 0, 0);
    }

    const uint32 firstRow = opacity == 1.0f ? 0 : BlendCellPixels / 2;
    // 표면에 8비트로 한 번 더 저장하므로 반올림이 한 번 더 든다.
    constexpr int32 SurfaceTolerance = ByteTolerance + 1;
    for (uint32 y = firstRow; y < BlendCellPixels; ++y) {
        for (uint32 x = 0; x < BlendWidth; ++x) {
            for (usize channel = 0; channel < RgbChannels; ++channel) {
                const int32 expected = direct.At(x, y, channel);
                const int32 actual = surface.At(x, y, channel);
                if (math::Abs(actual - expected) > SurfaceTolerance) {
                    return Fail(BlendSurfaceWrong, "a retained surface", y * BlendWidth + x, actual,
                                expected);
                }
            }
        }
    }

    return 0;
}

// 색 선택기 영역의 그려진 색이 그 자리를 눌러 고른 색과 같다(25.4절).
template <typename Area>
int CheckPickerArea(Allocator& allocator, UiRenderer& renderer, StringView what, Vec2 extent,
                    LinearColor selected) noexcept {
    constexpr uint32 SampleStep = 23;
    auto area = SharedPtr<Area>::TryMake(allocator, allocator);
    if (!area || !area.Value()->SetSelectedColor(selected)) {
        return Fail(BlendSetupFailed, what, 0, 0, 0);
    }

    area.Value()->SetShowSelector(false);
    const Vec2 size = area.Value()->ComputeDesiredSize(1);
    const auto width = static_cast<uint32>(size.x);
    const auto height = static_cast<uint32>(size.y);
    Application app(allocator);
    ROCKS_ON_SCOPE_EXIT {
        app.Shutdown();
    };
    app.SetRoot(area.Value());
    TargetTexture target(renderer);
    PaintList list(allocator);
    Capture drawn(allocator);
    if (!app.PrepareLayout(Geometry::Root(size, {}), 1) ||
        !target.Create(width, height, UiTargetBlendSpace::Gamma) || !area.Value()->Paint(list, 0) ||
        !Draw(allocator, renderer, list, target.id, width, height, Black, drawn)) {
        return Fail(BlendSetupFailed, what, 0, 0, 0);
    }

    for (uint32 y = 0; y < static_cast<uint32>(extent.y); y += SampleStep) {
        for (uint32 x = 0; x < static_cast<uint32>(extent.x); x += SampleStep) {
            const Vec2 at{static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f};
            if (!app.RoutePointer({.type = PointerEventType::Down, .position = at}) ||
                !app.RoutePointer({.type = PointerEventType::Up, .position = at})) {
                return Fail(BlendSetupFailed, what, y * width + x, 0, 0);
            }

            const Color picked = HsvToLinearColor(area.Value()->SelectedColor()).ToSRGB();
            for (usize channel = 0; channel < RgbChannels; ++channel) {
                const int32 expected = ChannelOf(picked, channel);
                const int32 actual = drawn.At(x, y, channel);
                if (math::Abs(actual - expected) > ByteTolerance) {
                    return Fail(BlendPickerWrong, what, y * width + x, actual, expected);
                }
            }
        }
    }

    return 0;
}

} // namespace

int VerifyBlendSpaces(Allocator& allocator, UiRenderer& renderer) noexcept {
    if (const int checked = CheckTranslucentBlend(allocator, renderer); checked != 0) {
        return checked;
    }

    if (const int checked = CheckOpaqueColors(allocator, renderer); checked != 0) {
        return checked;
    }

    if (const int checked = CheckStaticImage(allocator, renderer); checked != 0) {
        return checked;
    }

    for (const UiTargetBlendSpace space : {UiTargetBlendSpace::Gamma, UiTargetBlendSpace::Linear}) {
        if (const int checked = CheckTargetAsImage(allocator, renderer, space); checked != 0) {
            return checked;
        }
    }

    // 선형 쪽은 월드 위젯 안의 보관 표면이다.
    for (const UiTargetBlendSpace space : {UiTargetBlendSpace::Gamma, UiTargetBlendSpace::Linear}) {
        for (const float opacity : {1.0f, 0.5f}) {
            if (const int checked = CheckSurfacePath(allocator, renderer, space, opacity);
                checked != 0) {
                return checked;
            }
        }
    }

    const Vec2 square{ColorSquareSide, ColorSquareSide};
    if (const int checked = CheckPickerArea<ColorSquare>(allocator, renderer, "the color square",
                                                         square, {30, 0, 0, 1});
        checked != 0) {
        return checked;
    }

    return CheckPickerArea<ColorSpectrum>(allocator, renderer, "the color spectrum",
                                          ColorSpectrumSize, {0, 1, 1, 1});
}

} // namespace rocks::ui

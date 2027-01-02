#include "TextureSceneCapture.h"

#include "TexelCodec.h"

#include <Texture/TextureBlockDecode.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace sandbox {

namespace {

// 2D·배열·volume의 표본점(사분면 가운데)이다.
constexpr uint32 QuadrantPoints[4][2] = {{SceneCaptureWidth / 4, SceneCaptureHeight / 4},
                                         {SceneCaptureWidth * 3 / 4, SceneCaptureHeight / 4},
                                         {SceneCaptureWidth / 4, SceneCaptureHeight * 3 / 4},
                                         {SceneCaptureWidth * 3 / 4, SceneCaptureHeight * 3 / 4}};

// 가로 십자(4 × 3 칸) 칸 가운데의 화면 점과 그 면이다(TextureInspector.rsf
// InspectorCrossDirection).
struct CrossCell {
    uint32 column;
    uint32 row;
    uint32 face;
};

constexpr CrossCell CrossCells[graphics::CubeFaceCount] = {{2, 1, 0}, {0, 1, 1}, {1, 0, 2},
                                                           {1, 2, 3}, {1, 1, 4}, {3, 1, 5}};
constexpr uint32 CrossColumns = 4;
constexpr uint32 CrossRows = 3;
// 색 블록(BC1·BC3)에서 장치가 끝점 사이 색을 푸는 식의 차이다(블록의 색 범위에 대한 비율). D3D 식은
// 1/3이고 NVIDIA GPU의 초록은 (80 + 1/4) / 256이라 범위의 2%쯤 다르다(RTX 3070 Ti에서 잼).
constexpr double ColorBlockDeviceError = 0.03;
// 장치 사이 대조의 기준(처음 돈 장치)을 담을 수 있는 key 수다(capture 자리마다 점 8).
constexpr uint32 MaxReferenceKeys = screen::MaxCaptureSlots * MaxScenePoints;
constexpr usize MaxDeviceName = 64;
constexpr usize MaxGroups = 2;

struct Reference {
    char group[MaxDeviceName] = {};
    char device[MaxDeviceName] = {};
    bool valid[MaxReferenceKeys] = {};
    int rgb[MaxReferenceKeys][3] = {};
};

Reference references[MaxGroups];

void CopyText(const char* text, char* out, usize capacity) noexcept {
    snprintf(out, capacity, "%s", text);
}

bool PixelAt(const uint8* pixels, usize size, uint32 x, uint32 y, int (&rgb)[3]) noexcept {
    const usize offset = (static_cast<usize>(y) * SceneCaptureWidth + x) * 4;
    if (x >= SceneCaptureWidth || y >= SceneCaptureHeight || offset + 4 > size) {
        return false;
    }

    rgb[0] = pixels[offset];
    rgb[1] = pixels[offset + 1];
    rgb[2] = pixels[offset + 2];
    return true;
}

void AddCheck(Array<SceneCheck>& checks, uint32 key, uint32 slot, uint32 x, uint32 y,
              const DisplayPixel& expected, const char* sceneName, const char* point,
              int tolerance = SceneCaptureTolerance) noexcept {
    SceneCheck check;
    check.tolerance = tolerance;
    check.key = key;
    check.slot = slot;
    check.x = x;
    check.y = y;
    check.expected = expected;
    snprintf(check.what, sizeof(check.what), "%s %s", sceneName, point);
    (void)checks.TryPushBack(check);
}

} // namespace

Result<Span<const uint8>> MipBytes(const TexturePlatformData& data, PlatformBulkReader reader,
                                   void* context, uint32 level) noexcept {
    if (level >= data.mips.Size() || data.residentTailMips > data.mips.Size()) {
        return Result<Span<const uint8>>::Failure(ErrorCode::InvalidArgument);
    }

    const TextureMipData& mip = data.mips[level];
    const uint32 streamed = static_cast<uint32>(data.mips.Size()) - data.residentTailMips;
    if (level < streamed) {
        return reader(context, mip.bulk);
    }

    auto tail = reader(context, data.tailBulk);
    if (!tail) {
        return tail;
    }

    if (mip.tailOffset > tail.Value().Size() ||
        mip.byteSize > tail.Value().Size() - mip.tailOffset) {
        return Result<Span<const uint8>>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<Span<const uint8>>::Success(
        Span<const uint8>(tail.Value().Data() + mip.tailOffset, static_cast<usize>(mip.byteSize)));
}

void AppendInspectorChecks(const screen::InspectorTexture& texture, uint32 layer, uint32 mip,
                           uint32 width, uint32 height, uint32 slices, uint32 depth,
                           graphics::PixelFormat format, TextureSamplerFilter filter,
                           Span<const uint8> bytes, uint32 sceneIndex, uint32 slot,
                           const char* sceneName, Array<SceneCheck>& checks) noexcept {
    (void)mip;
    const uint32 base = sceneIndex * MaxScenePoints;
    const DisplayPixel black{{0, 0, 0}};
    const bool cube = graphics::IsCubeDimension(texture.dimension);
    if (texture.cpuPlaceholder ||
        (cube && texture.component != screen::InspectorComponent::Float)) {
        AddCheck(checks, base, slot, SceneCaptureWidth / 2, SceneCaptureHeight / 2, black,
                 sceneName,
                 texture.cpuPlaceholder ? "placeholder is black" : "integer cube is black");
        return;
    }

    // plane은 slice 다음 z다(6.5절 배치 — 블록 형식은 plane마다 블록 행).
    auto texelAt = [&](uint32 slice, uint32 x, uint32 y, uint32 z,
                       float (&value)[4]) noexcept -> bool {
        return DecodeImageTexel(format, bytes, width, height, slice * depth + z, x, y, value);
    };
    // 면 좌표 (u, v)(0..1)에서 GPU 표본이 읽는 값이다. 표시 PS는 텍스처 자신의 sampler로
    // SampleLevel(고른 mip 하나 — mip 사이 섞임 없음)한다. 점이 아닌 필터(Bilinear·Trilinear·
    // AnisotropicPoint·AnisotropicLinear — 비등방은 mip 안 축소·확대가 선형이고 Point·Linear는 mip
    // 선택만이다(D3D MIN_MAG_ANISOTROPIC_MIP_POINT·ANISOTROPIC), 화면에 나란한 사각형이라 비등방도
    // bilinear와 같다)면 texel 가운데 기준
    // 이웃 2 × 2를 선형 값으로 섞는다(sRGB는 해석이 선형이라 GPU 필터와 같은 공간 — 표본점이 texel
    // 가운데가 아니면 무늬가 매끈한 텍스처에서 한 texel과 다르다). 점 필터와 정수 형식(Load)은 덮는
    // texel 하나다. 이웃은 가장자리에서 clamp한다(표본점은 사분면·면 가운데라 경계에 닿지 않고, 1 ×
    // 1·2 × 2 mip에서만 같은 texel을 다시 읽는다). volume z는 표시 PS가 단면 가운데(w = (z + 0.5) /
    // 깊이)에서 읽어 섞이지 않는다.
    auto sampleAt = [&](uint32 slice, uint32 z, double u, double v,
                        float (&value)[4]) noexcept -> bool {
        auto clampIndex = [](double index, uint32 size) noexcept -> uint32 {
            if (index <= 0.0) {
                return 0u;
            }

            return index >= static_cast<double>(size - 1) ? size - 1 : static_cast<uint32>(index);
        };
        const bool linear = filter != TextureSamplerFilter::Point;
        if (texture.component != screen::InspectorComponent::Float || !linear) {
            return texelAt(slice, clampIndex(floor(u * width), width),
                           clampIndex(floor(v * height), height), z, value);
        }

        const double fx = u * width - 0.5;
        const double fy = v * height - 0.5;
        const double x0 = floor(fx);
        const double y0 = floor(fy);
        const double ax = fx - x0;
        const double ay = fy - y0;
        const uint32 xs[2] = {clampIndex(x0, width), clampIndex(x0 + 1.0, width)};
        const uint32 ys[2] = {clampIndex(y0, height), clampIndex(y0 + 1.0, height)};
        const double wx[2] = {1.0 - ax, ax};
        const double wy[2] = {1.0 - ay, ay};
        double sum[4] = {};
        for (uint32 j = 0; j < 2; ++j) {
            for (uint32 i = 0; i < 2; ++i) {
                float texel[4];
                if (!texelAt(slice, xs[i], ys[j], z, texel)) {
                    return false;
                }

                for (uint32 channel = 0; channel < 4; ++channel) {
                    sum[channel] += wx[i] * wy[j] * texel[channel];
                }
            }
        }

        for (uint32 channel = 0; channel < 4; ++channel) {
            value[channel] = static_cast<float>(sum[channel]);
        }

        return true;
    };
    // 표본이 읽는 texel들의 색 블록에서 채널의 가장 큰 범위를 저장 값(sRGB면 부호화 값)으로 구해,
    // 그 비율만큼 허용 차를 넓힌다. 한 색 블록과 다른 형식은 그대로다.
    TextureBlockFormat blockFormat = TextureBlockFormat::Bc1;
    const bool isColorBlock =
        TextureBlockFormatOf(format, blockFormat) &&
        (blockFormat == TextureBlockFormat::Bc1 || blockFormat == TextureBlockFormat::Bc3);
    const bool isSrgb = graphics::GetPixelFormatInfo(format).srgb;
    auto blockRange = [&](uint32 slice, uint32 z, uint32 texelX, uint32 texelY) noexcept -> double {
        const uint32 left = texelX - texelX % TextureBlockSize;
        const uint32 top = texelY - texelY % TextureBlockSize;
        double lowest[3] = {1.0, 1.0, 1.0};
        double highest[3] = {};
        for (uint32 y = top; y < top + TextureBlockSize && y < height; ++y) {
            for (uint32 x = left; x < left + TextureBlockSize && x < width; ++x) {
                float texel[4];
                if (!texelAt(slice, x, y, z, texel)) {
                    continue;
                }

                for (uint32 channel = 0; channel < 3; ++channel) {
                    const double stored =
                        isSrgb ? LinearToSrgb(texel[channel]) : static_cast<double>(texel[channel]);
                    lowest[channel] = fmin(lowest[channel], stored);
                    highest[channel] = fmax(highest[channel], stored);
                }
            }
        }

        double range = 0.0;
        for (uint32 channel = 0; channel < 3; ++channel) {
            range = fmax(range, highest[channel] - lowest[channel]);
        }

        return range;
    };
    auto toleranceAt = [&](uint32 slice, uint32 z, double u, double v) noexcept -> int {
        if (!isColorBlock) {
            return SceneCaptureTolerance;
        }

        // sampleAt이 읽는 이웃 2 × 2다(점 필터면 그 안의 하나).
        const double x0 = fmax(floor(u * width - 0.5), 0.0);
        const double y0 = fmax(floor(v * height - 0.5), 0.0);
        double range = 0.0;
        for (uint32 j = 0; j < 2; ++j) {
            for (uint32 i = 0; i < 2; ++i) {
                const uint32 x = static_cast<uint32>(fmin(x0 + i, width - 1.0));
                const uint32 y = static_cast<uint32>(fmin(y0 + j, height - 1.0));
                range = fmax(range, blockRange(slice, z, x, y));
            }
        }

        constexpr double ChannelMax = 255.0;
        return SceneCaptureTolerance +
               static_cast<int>(ceil(range * ColorBlockDeviceError * ChannelMax));
    };
    if (cube) {
        const uint32 cellWidth = SceneCaptureWidth / CrossColumns;
        const uint32 cellHeight = SceneCaptureHeight / CrossRows;
        for (uint32 point = 0; point < graphics::CubeFaceCount; ++point) {
            const CrossCell& cell = CrossCells[point];
            const uint32 px = cell.column * cellWidth + cellWidth / 2;
            const uint32 py = cell.row * cellHeight + cellHeight / 2;
            // 화면 픽셀 가운데의 칸 안 비율이 곧 면 좌표다(InspectorCrossDirection의 면마다 부호가
            // D3D cube 규약의 s·t와 맞아 s = (st.x + 1) ÷ 2, t = (st.y + 1) ÷ 2 — 여섯 면 모두).
            const double u = (px + 0.5) * CrossColumns / SceneCaptureWidth - cell.column;
            const double v = (py + 0.5) * CrossRows / SceneCaptureHeight - cell.row;
            float value[4];
            const uint32 faceSlice = layer * graphics::CubeFaceCount + cell.face;
            if (!sampleAt(faceSlice, 0, u, v, value)) {
                continue;
            }

            char label[32];
            snprintf(label, sizeof(label), "face %u", cell.face);
            AddCheck(checks, base + point, slot, px, py, ExpectedInspectorPixel(texture, value),
                     sceneName, label, toleranceAt(faceSlice, 0, u, v));
        }

        return;
    }

    const bool volume = texture.dimension == graphics::TextureDimension::Texture3D;
    const uint32 slice = volume ? 0u : layer;
    const uint32 z = volume ? layer : 0u;
    (void)slices;
    for (uint32 point = 0; point < 4; ++point) {
        const uint32 px = QuadrantPoints[point][0];
        const uint32 py = QuadrantPoints[point][1];
        // 화면 픽셀 가운데의 uv에서 GPU 표본이 읽는 값이다(sampleAt — bilinear).
        const double u = (px + 0.5) / SceneCaptureWidth;
        const double v = (py + 0.5) / SceneCaptureHeight;
        float value[4];
        if (!sampleAt(slice, z, u, v, value)) {
            continue;
        }

        char label[32];
        snprintf(label, sizeof(label), "quadrant %u", point);
        AddCheck(checks, base + point, slot, px, py, ExpectedInspectorPixel(texture, value),
                 sceneName, label, toleranceAt(slice, z, u, v));
    }
}

void CheckCapturePixel(const Array<uint8>& pixels, uint32 x, uint32 y, const DisplayPixel& expected,
                       int tolerance, const char* device, const char* mode, const char* what,
                       uint32& failures) noexcept {
    int rgb[3];
    if (!PixelAt(pixels.Data(), pixels.Size(), x, y, rgb)) {
        ++failures;
        printf("  [FAIL] %s (%s): %s (no capture)\n", device, mode, what);
        return;
    }

    bool close = true;
    for (int channel = 0; channel < 3; ++channel) {
        const int delta = rgb[channel] - expected.rgb[channel];
        close = close && delta <= tolerance && delta >= -tolerance;
    }

    if (!close) {
        ++failures;
        printf("  [FAIL] %s (%s): %s\n    pixel (%u, %u) is (%d, %d, %d), expected (%d, %d, %d)\n",
               device, mode, what, x, y, rgb[0], rgb[1], rgb[2], expected.rgb[0], expected.rgb[1],
               expected.rgb[2]);
    }
}

void CompareWithReferenceBackend(const char* group, const char* device,
                                 Span<const SceneCheck> checks, Span<const uint8> captures,
                                 uint32 slotCount, uint32& failures) noexcept {
    Reference* reference = nullptr;
    for (Reference& candidate : references) {
        if (candidate.group[0] == '\0' || strcmp(candidate.group, group) == 0) {
            reference = &candidate;
            break;
        }
    }

    if (reference == nullptr || slotCount == 0) {
        return;
    }

    const usize slotBytes = captures.Size() / slotCount;
    const bool first = reference->group[0] == '\0';
    if (first) {
        CopyText(group, reference->group, sizeof(reference->group));
        CopyText(device, reference->device, sizeof(reference->device));
    }

    uint32 compared = 0;
    for (const SceneCheck& check : checks) {
        int rgb[3];
        if (check.key >= MaxReferenceKeys || check.slot >= slotCount ||
            !PixelAt(captures.Data() + check.slot * slotBytes, slotBytes, check.x, check.y, rgb)) {
            continue;
        }

        if (!reference->valid[check.key]) {
            reference->valid[check.key] = true;
            for (int channel = 0; channel < 3; ++channel) {
                reference->rgb[check.key][channel] = rgb[channel];
            }

            continue;
        }

        ++compared;
        bool close = true;
        for (int channel = 0; channel < 3; ++channel) {
            const int delta = rgb[channel] - reference->rgb[check.key][channel];
            close = close && delta <= SceneBackendTolerance && delta >= -SceneBackendTolerance;
        }

        if (!close) {
            ++failures;
            printf("  [FAIL] %s %s: %s differs from %s by more than %d\n", device, group,
                   check.what, reference->device, SceneBackendTolerance);
        }
    }

    if (!first) {
        printf("  %s %s: %u sample points compared with %s\n", device, group, compared,
               reference->device);
    }
}

} // namespace sandbox

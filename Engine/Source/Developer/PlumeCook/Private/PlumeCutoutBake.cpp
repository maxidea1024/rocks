#include <PlumeCook/PlumeCutoutBake.h>

#include <Base/NumericLimits.h>
#include <Core/Math/ConvexHull2D.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <RenderBase/LcgFractionStream.h>
#include <Texture/TextureSource.h>

// Sprite cutout 굽기다(Docs/Design/Plume/10-Renderers/10.13-Pu6bCutoutBake.ko.md 10.13.3절 — UE
// SubUVAnimation.cpp FSubUVDerivedData::Build·FindOptimalPolygon·ComputeOpacityValue). 정밀도는
// UE와 같다: 후보 점·직선은 double, 교점 비율·넓이는 float.
namespace rocks {

namespace {

// 프레임 정점 수(4·8)다.
constexpr int32 CutoutFourVertices = 4;
constexpr int32 CutoutEightVertices = 8;
// 이웃 수와 안쪽 판정 문턱(5 이상이면 안쪽 — 후보가 아니다)이다.
constexpr int32 CutoutNeighborCount = 8;
constexpr int32 CutoutInteriorNeighbors = 5;
// 껍질이 다각형이 되려면 필요한 꼭짓점 수다.
constexpr usize CutoutMinHullVertices = 3;
// 8 정점 무작위 표본 수와 seed다(UE MaxCombinationsForFullSearch·FRandomStream(12345)).
constexpr int32 CutoutEightSampleCount = 100000;
constexpr uint32 CutoutEightSeed = 12345u;
// 평행 판정(UE UE_SMALL_NUMBER)과 교점이 앞쪽으로 인정되는 최소 비율이다.
constexpr float CutoutParallelEpsilon = 1.0e-8f;
constexpr float CutoutMinIntersectRatio = 0.5f;
// 8·16 bit 문턱 배율이다.
constexpr float CutoutUnorm8Scale = 255.0f;
constexpr float CutoutUnorm16Scale = 65535.0f;
// 밝기는 세 채널 평균이다.
constexpr uint32 CutoutBrightnessChannels = 3;
// 반올림 더함값이다(UE RoundToInt = Floor(x + 0.5)).
constexpr float CutoutRoundHalf = 0.5f;

// RGBA 계열 채널 번호다(Plume 정규 픽셀은 R·G·B·A 순서).
constexpr usize CutoutChannelR = 0;
constexpr usize CutoutChannelG = 1;
constexpr usize CutoutChannelB = 2;
constexpr usize CutoutChannelA = 3;

// 이웃 차례다(UE GNeighbors).
struct CutoutOffset {
    int32 x;
    int32 y;
};

constexpr CutoutOffset CutoutNeighbors[CutoutNeighborCount] = {{-1, -1}, {0, -1}, {1, -1}, {1, 0},
                                                               {1, 1},   {0, 1},  {-1, 1}, {-1, 0}};

// UE가 그 파일을 굽는 원본 형식인지다(UE IsSupportedFormat — BGRA8은 Plume RGBA8, UE가 BGRA8·
// RGBA16으로 가져오는 회색+알파 파일은 Plume GA8·GA16).
bool CutoutSupportedFormat(TextureSourceFormat format) noexcept {
    switch (format) {
    case TextureSourceFormat::G8:
    case TextureSourceFormat::GA8:
    case TextureSourceFormat::GA16:
    case TextureSourceFormat::R32F:
    case TextureSourceFormat::RGBA8:
    case TextureSourceFormat::RGBA16:
    case TextureSourceFormat::RGBA16F:
    case TextureSourceFormat::RGBA32F:
        return true;
    default:
        return false;
    }
}

// 회색+알파 형식의 채널 번호다.
constexpr usize CutoutChannelGray = 0;
constexpr usize CutoutChannelGrayAlpha = 1;

// 소스 모드의 RGBA 채널 번호다(ColorBrightness는 쓰지 않는다).
usize CutoutChannelOf(PlumeCutoutOpacitySource source) noexcept {
    switch (source) {
    case PlumeCutoutOpacitySource::RedChannel:
        return CutoutChannelR;
    case PlumeCutoutOpacitySource::GreenChannel:
        return CutoutChannelG;
    case PlumeCutoutOpacitySource::BlueChannel:
        return CutoutChannelB;
    default:
        return CutoutChannelA;
    }
}

// 정수 texel과 비교할 문턱이다: clamp(trunc(t × scale), 0, scale)(UE ComputeOpacityValue).
// 큰 t에서 int32 변환이 넘치지 않도록 float에서 먼저 묶는다(유한한 값에선 결과가 같다).
uint32 CutoutUnormThreshold(float threshold, float scale) noexcept {
    return static_cast<uint32>(math::TruncToInt32(math::Clamp(threshold * scale, 0.0f, scale)));
}

// texel 불투명 판정이다(UE ComputeOpacityValue).
class CutoutOpacity {
public:
    CutoutOpacity(const PlumeCutoutBakeInput& input, uint32 texelBytes) noexcept
        : bytes_(input.mip0.Data()), format_(input.format), source_(input.opacitySource),
          sizeX_(input.sizeX), texelBytes_(texelBytes), threshold_(input.alphaThreshold),
          threshold8_(CutoutUnormThreshold(input.alphaThreshold, CutoutUnorm8Scale)),
          threshold16_(CutoutUnormThreshold(input.alphaThreshold, CutoutUnorm16Scale)) {
    }

    bool Passes(int32 x, int32 y) const noexcept {
        const uint8* texel =
            bytes_ + (static_cast<usize>(y) * sizeX_ + static_cast<usize>(x)) * texelBytes_;
        switch (format_) {
        case TextureSourceFormat::G8:
            return texel[0] > threshold8_;
        case TextureSourceFormat::R32F:
            return ReadFloat(texel, 0) > threshold_;
        case TextureSourceFormat::GA8: {
            // UE BGRA8로 가져온 회색 파일과 같다: 알파 모드는 A, 그 밖(R·G·B·밝기)은 회색.
            const usize channel = source_ == PlumeCutoutOpacitySource::Alpha
                                      ? CutoutChannelGrayAlpha
                                      : CutoutChannelGray;
            return texel[channel] > threshold8_;
        }
        case TextureSourceFormat::GA16: {
            const usize channel = source_ == PlumeCutoutOpacitySource::Alpha
                                      ? CutoutChannelGrayAlpha
                                      : CutoutChannelGray;
            return ReadUint16(texel, channel) > threshold16_;
        }
        case TextureSourceFormat::RGBA8: {
            if (source_ == PlumeCutoutOpacitySource::ColorBrightness) {
                const uint32 sum = static_cast<uint32>(texel[CutoutChannelR]) +
                                   texel[CutoutChannelG] + texel[CutoutChannelB];
                return sum / CutoutBrightnessChannels > threshold8_;
            }

            return texel[CutoutChannelOf(source_)] > threshold8_;
        }
        case TextureSourceFormat::RGBA16: {
            if (source_ == PlumeCutoutOpacitySource::ColorBrightness) {
                const uint32 sum = static_cast<uint32>(ReadUint16(texel, CutoutChannelR)) +
                                   ReadUint16(texel, CutoutChannelG) +
                                   ReadUint16(texel, CutoutChannelB);
                return sum / CutoutBrightnessChannels > threshold16_;
            }

            return ReadUint16(texel, CutoutChannelOf(source_)) > threshold16_;
        }
        case TextureSourceFormat::RGBA16F: {
            if (source_ == PlumeCutoutOpacitySource::ColorBrightness) {
                const float sum = ReadHalf(texel, CutoutChannelR) +
                                  ReadHalf(texel, CutoutChannelG) + ReadHalf(texel, CutoutChannelB);
                return sum / static_cast<float>(CutoutBrightnessChannels) > threshold_;
            }

            return ReadHalf(texel, CutoutChannelOf(source_)) > threshold_;
        }
        case TextureSourceFormat::RGBA32F: {
            if (source_ == PlumeCutoutOpacitySource::ColorBrightness) {
                const float sum = ReadFloat(texel, CutoutChannelR) +
                                  ReadFloat(texel, CutoutChannelG) +
                                  ReadFloat(texel, CutoutChannelB);
                return sum / static_cast<float>(CutoutBrightnessChannels) > threshold_;
            }

            return ReadFloat(texel, CutoutChannelOf(source_)) > threshold_;
        }
        default:
            return true;
        }
    }

private:
    static uint32 ReadUint16(const uint8* texel, usize channel) noexcept {
        uint16 value = 0;
        platform::MemoryCopy(&value, texel + channel * sizeof(uint16), sizeof(uint16));
        return value;
    }

    static float ReadHalf(const uint8* texel, usize channel) noexcept {
        uint16 bits = 0;
        platform::MemoryCopy(&bits, texel + channel * sizeof(uint16), sizeof(uint16));
        return Float16::FromBits(bits).ToFloat();
    }

    static float ReadFloat(const uint8* texel, usize channel) noexcept {
        float value = 0.0f;
        platform::MemoryCopy(&value, texel + channel * sizeof(float), sizeof(float));
        return value;
    }

    const uint8* bytes_;
    TextureSourceFormat format_;
    PlumeCutoutOpacitySource source_;
    usize sizeX_;
    usize texelBytes_;
    float threshold_;
    uint32 threshold8_;
    uint32 threshold16_;
};

// 프레임 격자다(UE SubImageSize·간격 — 세로 간격은 UE가 int32로 선언해 잘린다).
struct CutoutGrid {
    int32 framesX = 1;
    int32 framesY = 1;
    int32 subW = 0;
    int32 subH = 0;
    float stepX = 0.0f;
};

// 프레임의 전역 시작 texel이다(UE RoundToInt(SubImageX × SubImageSizeXFloat), SubImageY × 잘린
// 간격).
int32 CutoutFrameOriginX(const CutoutGrid& grid, int32 frameX) noexcept {
    return math::FloorToInt32(static_cast<float>(frameX) * grid.stepX + CutoutRoundHalf);
}

int32 CutoutFrameOriginY(const CutoutGrid& grid, int32 frameY) noexcept {
    return frameY * grid.subH;
}

// 프레임 안 이웃 가운데 통과 수다(UE ComputeNeighborCount).
int32 CutoutNeighborPasses(const CutoutOpacity& opacity, const CutoutGrid& grid, int32 x, int32 y,
                           int32 globalX, int32 globalY) noexcept {
    int32 passes = 0;
    for (const CutoutOffset& offset : CutoutNeighbors) {
        const int32 nx = x + offset.x;
        const int32 ny = y + offset.y;
        if (nx >= 0 && nx < grid.subW && ny >= 0 && ny < grid.subH &&
            opacity.Passes(globalX + offset.x, globalY + offset.y)) {
            ++passes;
        }
    }

    return passes;
}

// 껍질 변 하나의 직선이다(UE FLine2D).
struct CutoutLine {
    Vec2d position;
    Vec2d direction;
};

// 2D 외적이다(UE CrossProduct2D — double로 계산해 float로 돌려준다).
float CutoutCross(const Vec2d& left, const Vec2d& right) noexcept {
    return static_cast<float>(left.x * right.y - left.y * right.x);
}

// 두 직선의 교점이다(UE ComputePointIntersectionBetweenLines2D + IsValidUV).
bool CutoutIntersect(const CutoutLine& line0, const CutoutLine& line1, Vec2d& out) noexcept {
    const float d = CutoutCross(line0.direction, line1.direction);
    if (math::Abs(d) < CutoutParallelEpsilon) {
        return false;
    }

    const Vec2d between(line0.position.x - line1.position.x, line0.position.y - line1.position.y);
    const float t = CutoutCross(line1.direction, between) / d;
    if (t < CutoutMinIntersectRatio) {
        return false;
    }

    const double ratio = static_cast<double>(t);
    out = Vec2d(line0.position.x + ratio * line0.direction.x,
                line0.position.y + ratio * line0.direction.y);
    return out.x >= 0.0 && out.x <= 1.0 && out.y >= 0.0 && out.y <= 1.0;
}

// V0을 기준으로 한 부채꼴 넓이 합이다(UE 식 — 항마다 (Ui.y × Ui+1.x − Ui.x × Ui+1.y)).
float CutoutFanArea(const Vec2d* vertices, int32 count) noexcept {
    double area = 0.0;
    for (int32 index = 1; index + 1 < count; ++index) {
        const double u0x = vertices[index].x - vertices[0].x;
        const double u0y = vertices[index].y - vertices[0].y;
        const double u1x = vertices[index + 1].x - vertices[0].x;
        const double u1y = vertices[index + 1].y - vertices[0].y;
        area += u0y * u1x - u0x * u1y;
    }

    return static_cast<float>(area);
}

// UE GetRandomLineIndex다.
int32 CutoutRandomLine(int32 start, int32 lineCount, render::LcgFractionStream& random) noexcept {
    const float scaled = random.NextFraction() * static_cast<float>(lineCount - start);
    return math::Min(math::TruncToInt32(scaled) + start, lineCount - 1);
}

// 4 정점: 변 네 조합 전부(UE 무차별 탐색).
bool CutoutBestFour(Span<const CutoutLine> lines, Vec2d (&best)[CutoutFourVertices]) noexcept {
    const int32 count = static_cast<int32>(lines.Size());
    float minArea = NumericLimits<float>::Max();
    bool found = false;
    Vec2d v[CutoutFourVertices];
    for (int32 x = 0; x < count; ++x) {
        for (int32 y = x + 1; y < count; ++y) {
            if (!CutoutIntersect(lines[x], lines[y], v[0])) {
                continue;
            }

            for (int32 z = y + 1; z < count; ++z) {
                if (!CutoutIntersect(lines[y], lines[z], v[1])) {
                    continue;
                }

                for (int32 w = z + 1; w < count; ++w) {
                    if (!CutoutIntersect(lines[z], lines[w], v[2]) ||
                        !CutoutIntersect(lines[w], lines[x], v[3])) {
                        continue;
                    }

                    const float area = CutoutFanArea(v, CutoutFourVertices);
                    if (area < minArea) {
                        minArea = area;
                        found = true;
                        for (int32 index = 0; index < CutoutFourVertices; ++index) {
                            best[index] = v[index];
                        }
                    }
                }
            }
        }
    }

    return found;
}

// 8 정점: 무작위 표본(UE 수열 소비 그대로 — 교점이 없으면 그 표본의 남은 번호는 뽑지 않는다).
bool CutoutBestEight(Span<const CutoutLine> lines, Vec2d (&best)[CutoutEightVertices]) noexcept {
    const int32 count = static_cast<int32>(lines.Size());
    render::LcgFractionStream random(CutoutEightSeed);
    float minArea = NumericLimits<float>::Max();
    bool found = false;
    Vec2d v[CutoutEightVertices];
    int32 picked[CutoutEightVertices];
    for (int32 sample = 0; sample < CutoutEightSampleCount; ++sample) {
        picked[0] = math::TruncToInt32(random.NextFraction() * static_cast<float>(count));
        bool complete = true;
        for (int32 index = 1; index < CutoutEightVertices; ++index) {
            picked[index] = CutoutRandomLine(picked[index - 1] + 1, count, random);
            if (!CutoutIntersect(lines[picked[index - 1]], lines[picked[index]], v[index - 1])) {
                complete = false;
                break;
            }
        }

        if (!complete || !CutoutIntersect(lines[picked[CutoutEightVertices - 1]], lines[picked[0]],
                                          v[CutoutEightVertices - 1])) {
            continue;
        }

        const float area = CutoutFanArea(v, CutoutEightVertices);
        if (area < minArea) {
            minArea = area;
            found = true;
            for (int32 index = 0; index < CutoutEightVertices; ++index) {
                best[index] = v[index];
            }
        }
    }

    return found;
}

// 기본 프레임(사각형)을 n개 정점으로 더한다(UE DefaultFrame).
Result<void> CutoutAppendDefault(int32 vertices, Array<Vec2>& out) noexcept {
    const Vec2 square[CutoutFourVertices] = {Vec2(0.0f, 0.0f), Vec2(0.0f, 1.0f), Vec2(1.0f, 1.0f),
                                             Vec2(1.0f, 0.0f)};
    for (int32 index = 0; index < vertices; ++index) {
        const Vec2& vertex = square[math::Min(index, CutoutFourVertices - 1)];
        if (auto pushed = out.TryPushBack(vertex); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 같은 정점을 n번 더한다.
Result<void> CutoutAppendRepeated(const Vec2& vertex, int32 count, Array<Vec2>& out) noexcept {
    for (int32 index = 0; index < count; ++index) {
        if (auto pushed = out.TryPushBack(vertex); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 한 프레임의 다각형을 out에 더한다(UE Build 프레임 몸통 — 후보·껍질·최소 다각형).
Result<void> CutoutBakeFrame(const CutoutOpacity& opacity, const CutoutGrid& grid, int32 frameX,
                             int32 frameY, int32 vertices, Array<Vec2d>& points, Array<int32>& hull,
                             Array<CutoutLine>& lines, Array<Vec2>& out,
                             int32& degenerateFrames) noexcept {
    const int32 frameCount = grid.framesX * grid.framesY;
    const int32 frame = frameY * grid.framesX + frameX;
    const int32 next = (frame + 1) % frameCount;
    // 다음 프레임 좌표는 가로 수로 나눠 구한다(UE는 프레임 수로 나눔 — PUD207).
    const int32 nextX = next % grid.framesX;
    const int32 nextY = next / grid.framesX;
    const int32 originX = CutoutFrameOriginX(grid, frameX);
    const int32 originY = CutoutFrameOriginY(grid, frameY);
    const int32 nextOriginX = CutoutFrameOriginX(grid, nextX);
    const int32 nextOriginY = CutoutFrameOriginY(grid, nextY);

    points.Clear();
    for (int32 y = 0; y < grid.subH; ++y) {
        for (int32 x = 0; x < grid.subW; ++x) {
            const int32 globalX = originX + x;
            const int32 globalY = originY + y;
            const int32 nextGlobalX = nextOriginX + x;
            const int32 nextGlobalY = nextOriginY + y;
            const bool passes = opacity.Passes(globalX, globalY);
            const bool nextPasses = opacity.Passes(nextGlobalX, nextGlobalY);
            if (!passes && !nextPasses) {
                continue;
            }

            const int32 neighbors =
                passes ? CutoutNeighborPasses(opacity, grid, x, y, globalX, globalY)
                       : CutoutNeighborCount;
            const int32 nextNeighbors =
                nextPasses ? CutoutNeighborPasses(opacity, grid, x, y, nextGlobalX, nextGlobalY)
                           : CutoutNeighborCount;
            // 통과 이웃이 다섯 이상이면 안쪽이라 껍질 후보가 아니다.
            if (neighbors < CutoutInteriorNeighbors || nextNeighbors < CutoutInteriorNeighbors) {
                const Vec2d point(
                    static_cast<double>(static_cast<float>(x) / static_cast<float>(grid.subW)),
                    static_cast<double>(static_cast<float>(y) / static_cast<float>(grid.subH)));
                if (auto pushed = points.TryPushBack(point); !pushed) {
                    return pushed;
                }
            }
        }
    }

    if (points.IsEmpty()) {
        // 보이는 곳이 없다 — 모든 정점이 0이다.
        return CutoutAppendRepeated(Vec2(0.0f, 0.0f), vertices, out);
    }

    auto computed = ComputeConvexHull2D(points.View(), hull);
    if (!computed) {
        if (computed.Error() == ErrorCode::OutOfMemory) {
            return computed;
        }

        // 껍질이 끝나지 않았다(PUD209) — 기본 프레임이고 경고로 센다.
        ++degenerateFrames;
        return CutoutAppendDefault(vertices, out);
    }

    if (hull.Size() < CutoutMinHullVertices) {
        return CutoutAppendDefault(vertices, out);
    }

    // 껍질 변마다 직선이다.
    lines.Clear();
    const usize hullCount = hull.Size();
    for (usize index = 0; index < hullCount; ++index) {
        const Vec2d& start = points[static_cast<usize>(hull[index])];
        const Vec2d& end = points[static_cast<usize>(hull[(index + 1) % hullCount])];
        const CutoutLine line{start, Vec2d(end.x - start.x, end.y - start.y)};
        if (auto pushed = lines.TryPushBack(line); !pushed) {
            return pushed;
        }
    }

    const int32 target = math::Min(vertices, static_cast<int32>(hullCount));
    Vec2d best[CutoutEightVertices];
    int32 found = 0;
    if (target == CutoutFourVertices) {
        Vec2d four[CutoutFourVertices];
        if (CutoutBestFour(lines.View(), four)) {
            for (int32 index = 0; index < CutoutFourVertices; ++index) {
                best[index] = four[index];
            }

            found = CutoutFourVertices;
        }
    } else if (target == CutoutEightVertices) {
        if (CutoutBestEight(lines.View(), best)) {
            found = CutoutEightVertices;
        }
    } else {
        // 껍질 꼭짓점이 목표보다 적다 — 껍질 꼭짓점 그대로다.
        for (int32 index = 0; index < target; ++index) {
            best[index] = points[static_cast<usize>(hull[static_cast<usize>(index)])];
        }

        found = target;
    }

    if (found == 0) {
        return CutoutAppendDefault(vertices, out);
    }

    for (int32 index = 0; index < found; ++index) {
        const Vec2 vertex(static_cast<float>(best[index].x), static_cast<float>(best[index].y));
        if (auto pushed = out.TryPushBack(vertex); !pushed) {
            return pushed;
        }
    }

    // 마지막 정점을 되풀이해 n개로 채운다.
    const Vec2 last = out.Last();
    return CutoutAppendRepeated(last, vertices - found, out);
}

Result<PlumeCutoutBakeResult> CutoutFail(Array<Vec2>& out, ErrorCode error) noexcept {
    out.Clear();
    return Result<PlumeCutoutBakeResult>::Failure(error);
}

} // namespace

Result<PlumeCutoutBakeResult> BakePlumeCutout(const PlumeCutoutBakeInput& input,
                                              Array<Vec2>& out) noexcept {
    out.Clear();
    if (input.subImagesX < 1 || input.subImagesY < 1 ||
        static_cast<int64>(input.subImagesX) * input.subImagesY > PlumeCutoutMaxFrames ||
        !math::IsFinite(input.alphaThreshold) || input.format == TextureSourceFormat::Invalid ||
        input.sizeX == 0 || input.sizeY == 0) {
        return CutoutFail(out, ErrorCode::InvalidArgument);
    }

    const int32 vertices = input.vertexCount == PlumeCutoutVertexCount::Four ? CutoutFourVertices
                                                                             : CutoutEightVertices;
    CutoutGrid grid;
    grid.framesX = input.subImagesX;
    grid.framesY = input.subImagesY;
    const int32 frameCount = grid.framesX * grid.framesY;
    if (auto reserved = out.TryReserve(static_cast<usize>(frameCount) * vertices); !reserved) {
        return CutoutFail(out, reserved.Error());
    }

    PlumeCutoutBakeResult result;
    if (!CutoutSupportedFormat(input.format)) {
        result.unsupportedFormat = true;
        for (int32 frame = 0; frame < frameCount; ++frame) {
            if (auto appended = CutoutAppendDefault(vertices, out); !appended) {
                return CutoutFail(out, appended.Error());
            }
        }

        return Result<PlumeCutoutBakeResult>::Success(result);
    }

    const uint32 texelBytes = TextureSourceTexelBytes(input.format);
    const uint64 needed = static_cast<uint64>(input.sizeX) * input.sizeY * texelBytes;
    if (input.mip0.Size() < needed) {
        return CutoutFail(out, ErrorCode::CorruptData);
    }

    grid.subW = static_cast<int32>(input.sizeX / static_cast<uint32>(grid.framesX));
    grid.subH = static_cast<int32>(input.sizeY / static_cast<uint32>(grid.framesY));
    grid.stepX = static_cast<float>(input.sizeX) / static_cast<float>(grid.framesX);

    const CutoutOpacity opacity(input, texelBytes);
    Allocator& allocator = out.GetAllocator();
    Array<Vec2d> points(allocator);
    Array<int32> hull(allocator);
    Array<CutoutLine> lines(allocator);
    for (int32 frameY = 0; frameY < grid.framesY; ++frameY) {
        for (int32 frameX = 0; frameX < grid.framesX; ++frameX) {
            if (auto baked = CutoutBakeFrame(opacity, grid, frameX, frameY, vertices, points, hull,
                                             lines, out, result.degenerateFrames);
                !baked) {
                return CutoutFail(out, baked.Error());
            }
        }
    }

    return Result<PlumeCutoutBakeResult>::Success(result);
}

Result<void> MakePlumeCutoutDefaultFrames(int32 frames, PlumeCutoutVertexCount vertexCount,
                                          Array<Vec2>& out) noexcept {
    out.Clear();
    if (frames < 1 || frames > PlumeCutoutMaxFrames) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const int32 vertices =
        vertexCount == PlumeCutoutVertexCount::Four ? CutoutFourVertices : CutoutEightVertices;
    if (auto reserved = out.TryReserve(static_cast<usize>(frames) * vertices); !reserved) {
        return reserved;
    }

    for (int32 frame = 0; frame < frames; ++frame) {
        if (auto appended = CutoutAppendDefault(vertices, out); !appended) {
            out.Clear();
            return appended;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

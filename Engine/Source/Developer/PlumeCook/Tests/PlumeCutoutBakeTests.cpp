#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <PlumeCook/PlumeCutoutBake.h>
#include <TestSupport/Test.h>

// PU6b cutout 굽기 시험이다(Docs/Design/Plume/10-Renderers/10.13-Pu6bCutoutBake.ko.md 10.13.7절 —
// UE 실행 golden은 만들 수 없어 손으로 계산한 격자와 기하 성질로 본다): 기본 프레임, 투명·꽉 찬
// 프레임, 원 모양의 4·8 정점 다각형, 껍질 꼭짓점이 적을 때 되풀이, 일직선·반대각선 퇴화, 형식
// 여덟과 소스 모드·문턱 경계, 받지 않는 형식, 다음 프레임 합치기(PUD207), 반올림 원점, 세로 잘림,
// 격자보다 작은 텍스처, 입력 오류, 같은 입력 같은 결과.
using namespace rocks;
namespace plume_cutout_bake_tests_file {

namespace {

// 판정 시험의 2 × 2 텍스처와 그 앞 texel만 값을 갖는다.
constexpr uint32 BakeProbeSize = 2;
// 원 시험 텍스처 한 변·중심·반지름(texel)이다.
constexpr uint32 BakeDiscSize = 16;
constexpr float BakeDiscCenter = 7.5f;
constexpr float BakeDiscRadius = 6.0f;
// 다각형 안 판정 허용 오차다.
constexpr double BakeInsideTolerance = 1.0e-4;
// 기본 문턱(UE 기본 0.1 — 8 bit 25, 16 bit 6553)과 그 위·같은 값이다.
constexpr float BakeThreshold = 0.1f;
// int32 변환 범위를 넘는 문턱 크기다(t × 65535가 int32 밖 — float에서 먼저 묶어야 한다).
constexpr float BakeHugeThreshold = 1.0e10f;
constexpr uint8 BakeAbove8 = 26;
constexpr uint8 BakeAt8 = 25;
constexpr uint16 BakeAbove16 = 6554;
constexpr uint16 BakeAt16 = 6553;
constexpr uint8 BakeFull8 = 255;
constexpr int32 BakeFour = 4;
constexpr int32 BakeEight = 8;
// quiet NaN bit다.
constexpr uint32 BakeQuietNanBits = 0x7fc00000u;

void BakeNeed(bool condition, const char* message) noexcept {
    if (!condition) {
        platform::Fatal(message);
    }
}

Vec2 BakeVertex(const Array<Vec2>& out, int32 frame, int32 vertices, int32 index) noexcept {
    return out[static_cast<usize>(frame * vertices + index)];
}

bool BakeSame(const Vec2& left, float x, float y) noexcept {
    return left.x == x && left.y == y;
}

// frame이 기본 사각형인가(UE DefaultFrame — 8 정점은 뒤 넷이 (1, 0)).
bool BakeIsDefault(const Array<Vec2>& out, int32 frame, int32 vertices) noexcept {
    const float expected[BakeEight][2] = {{0.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f},
                                          {1.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 0.0f}};
    for (int32 index = 0; index < vertices; ++index) {
        if (!BakeSame(BakeVertex(out, frame, vertices, index), expected[index][0],
                      expected[index][1])) {
            return false;
        }
    }

    return true;
}

// frame의 모든 정점이 (0, 0)인가(보이는 곳이 없는 프레임).
bool BakeIsEmpty(const Array<Vec2>& out, int32 frame, int32 vertices) noexcept {
    for (int32 index = 0; index < vertices; ++index) {
        if (!BakeSame(BakeVertex(out, frame, vertices, index), 0.0f, 0.0f)) {
            return false;
        }
    }

    return true;
}

PlumeCutoutBakeInput BakeInput(TextureSourceFormat format, uint32 sizeX, uint32 sizeY,
                               const Array<uint8>& bytes, int32 framesX, int32 framesY,
                               PlumeCutoutVertexCount vertexCount) noexcept {
    PlumeCutoutBakeInput input;
    input.format = format;
    input.sizeX = sizeX;
    input.sizeY = sizeY;
    input.mip0 = bytes.View();
    input.subImagesX = framesX;
    input.subImagesY = framesY;
    input.vertexCount = vertexCount;
    input.alphaThreshold = BakeThreshold;
    return input;
}

// sizeX × sizeY G8 텍스처(모두 0)다.
Array<uint8> BakeG8(Allocator& allocator, uint32 sizeX, uint32 sizeY) noexcept {
    Array<uint8> bytes(allocator);
    BakeNeed(bytes.TryResize(static_cast<usize>(sizeX) * sizeY).IsOk(), "alloc failed");
    for (usize index = 0; index < bytes.Size(); ++index) {
        bytes[index] = 0;
    }

    return bytes;
}

void BakeSetG8(Array<uint8>& bytes, uint32 sizeX, uint32 x, uint32 y, uint8 value) noexcept {
    bytes[static_cast<usize>(y) * sizeX + x] = value;
}

// 2 × 2 텍스처의 앞 texel에 texel byte를 넣고 굽는다 — 그 texel이 통과하면 껍질 점 하나라 기본
// 사각형, 아니면 모두 (0, 0)이다. 통과 여부를 돌려준다.
bool BakeProbe(TextureSourceFormat format, Span<const uint8> texel, PlumeCutoutOpacitySource source,
               float threshold = BakeThreshold) noexcept {
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    const usize total = static_cast<usize>(BakeProbeSize) * BakeProbeSize * texel.Size();
    BakeNeed(bytes.TryResize(total).IsOk(), "alloc failed");
    for (usize index = 0; index < total; ++index) {
        bytes[index] = 0;
    }

    platform::MemoryCopy(bytes.Data(), texel.Data(), texel.Size());
    PlumeCutoutBakeInput input =
        BakeInput(format, BakeProbeSize, BakeProbeSize, bytes, 1, 1, PlumeCutoutVertexCount::Four);
    input.opacitySource = source;
    input.alphaThreshold = threshold;
    Array<Vec2> out(allocator);
    auto baked = BakePlumeCutout(input, out);
    BakeNeed(baked && out.Size() == BakeFour && !baked.Value().unsupportedFormat,
             "probe bake failed");
    const bool passes = BakeIsDefault(out, 0, BakeFour);
    BakeNeed(passes || BakeIsEmpty(out, 0, BakeFour), "probe frame is neither default nor empty");
    return passes;
}

template <class T, usize Count>
Span<const uint8> BakeBytes(const T (&values)[Count]) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(values), sizeof(T) * Count);
}

uint16 BakeHalf(float value) noexcept {
    return Float16::FromFloat(value).bits;
}

// 원 모양 불투명 G8 텍스처다.
Array<uint8> BakeDisc(Allocator& allocator) noexcept {
    Array<uint8> bytes = BakeG8(allocator, BakeDiscSize, BakeDiscSize);
    for (uint32 y = 0; y < BakeDiscSize; ++y) {
        for (uint32 x = 0; x < BakeDiscSize; ++x) {
            const float dx = static_cast<float>(x) - BakeDiscCenter;
            const float dy = static_cast<float>(y) - BakeDiscCenter;
            if (dx * dx + dy * dy <= BakeDiscRadius * BakeDiscRadius) {
                BakeSetG8(bytes, BakeDiscSize, x, y, BakeFull8);
            }
        }
    }

    return bytes;
}

// 다각형(길이 0 변은 건너뜀)의 부호 있는 넓이다.
double BakeArea(const Array<Vec2>& polygon) noexcept {
    double area = 0.0;
    for (usize index = 0; index < polygon.Size(); ++index) {
        const Vec2& a = polygon[index];
        const Vec2& b = polygon[(index + 1) % polygon.Size()];
        area += static_cast<double>(a.x) * b.y - static_cast<double>(b.x) * a.y;
    }

    return area * 0.5;
}

// point가 볼록 다각형 안(경계 허용 오차 포함)인가.
bool BakeInside(const Array<Vec2>& polygon, double orientation, double x, double y) noexcept {
    for (usize index = 0; index < polygon.Size(); ++index) {
        const Vec2& a = polygon[index];
        const Vec2& b = polygon[(index + 1) % polygon.Size()];
        const double ex = static_cast<double>(b.x) - a.x;
        const double ey = static_cast<double>(b.y) - a.y;
        if (ex == 0.0 && ey == 0.0) {
            continue;
        }

        const double cross = ex * (y - a.y) - ey * (x - a.x);
        if (cross * orientation < -BakeInsideTolerance) {
            return false;
        }
    }

    return true;
}

// 원 시험: 다각형이 [0, 1]² 안이고 모든 불투명 texel 자리를 감싸며 넓이가 단위 사각형보다 작다.
void BakeCheckDisc(PlumeCutoutVertexCount vertexCount, int32 vertices) noexcept {
    SystemAllocator allocator;
    const Array<uint8> bytes = BakeDisc(allocator);
    const PlumeCutoutBakeInput input =
        BakeInput(TextureSourceFormat::G8, BakeDiscSize, BakeDiscSize, bytes, 1, 1, vertexCount);
    Array<Vec2> out(allocator);
    auto baked = BakePlumeCutout(input, out);
    REQUIRE(baked);
    CHECK(baked.Value().degenerateFrames == 0);
    REQUIRE(out.Size() == static_cast<usize>(vertices));
    CHECK(!BakeIsDefault(out, 0, vertices));
    for (const Vec2& vertex : out) {
        CHECK(vertex.x >= 0.0f && vertex.x <= 1.0f && vertex.y >= 0.0f && vertex.y <= 1.0f);
    }

    const double area = BakeArea(out);
    CHECK(area != 0.0);
    CHECK(math::Abs(area) < 1.0);
    for (uint32 y = 0; y < BakeDiscSize; ++y) {
        for (uint32 x = 0; x < BakeDiscSize; ++x) {
            if (bytes[static_cast<usize>(y) * BakeDiscSize + x] == 0) {
                continue;
            }

            CHECK(BakeInside(out, area, static_cast<double>(x) / BakeDiscSize,
                             static_cast<double>(y) / BakeDiscSize));
        }
    }
}

} // namespace

TEST(PlumeCutoutBake_DefaultFrames) {
    SystemAllocator allocator;
    Array<Vec2> out(allocator);
    REQUIRE(MakePlumeCutoutDefaultFrames(2, PlumeCutoutVertexCount::Four, out));
    REQUIRE(out.Size() == static_cast<usize>(2 * BakeFour));
    CHECK(BakeIsDefault(out, 0, BakeFour) && BakeIsDefault(out, 1, BakeFour));
    REQUIRE(MakePlumeCutoutDefaultFrames(1, PlumeCutoutVertexCount::Eight, out));
    REQUIRE(out.Size() == static_cast<usize>(BakeEight));
    CHECK(BakeIsDefault(out, 0, BakeEight));
    CHECK(BakeSame(out[BakeEight - 1], 1.0f, 0.0f));

    CHECK(MakePlumeCutoutDefaultFrames(0, PlumeCutoutVertexCount::Four, out).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(out.IsEmpty());
    CHECK(MakePlumeCutoutDefaultFrames(static_cast<int32>(PlumeCutoutMaxFrames) + 1,
                                       PlumeCutoutVertexCount::Four, out)
              .Error() == ErrorCode::InvalidArgument);
}

TEST(PlumeCutoutBake_TransparentAndFullFrames) {
    SystemAllocator allocator;
    constexpr uint32 size = 8;
    // 투명: 모든 정점 (0, 0).
    Array<uint8> clear = BakeG8(allocator, size, size);
    Array<Vec2> out(allocator);
    REQUIRE(BakePlumeCutout(
        BakeInput(TextureSourceFormat::G8, size, size, clear, 1, 1, PlumeCutoutVertexCount::Eight),
        out));
    REQUIRE(out.Size() == static_cast<usize>(BakeEight));
    CHECK(BakeIsEmpty(out, 0, BakeEight));

    // 꽉 참: 가장자리 texel은 프레임 안 이웃이 다섯이라 안쪽이고 후보는 네 귀(0과 7/8)다 — 4
    // 정점은 그 사각형 꼭짓점, 8 정점은 껍질이 넷이라 같은 넷 뒤에 마지막을 되풀이한다.
    Array<uint8> full = BakeG8(allocator, size, size);
    for (usize index = 0; index < full.Size(); ++index) {
        full[index] = BakeFull8;
    }

    constexpr float corner = 7.0f / 8.0f;
    for (const PlumeCutoutVertexCount count :
         {PlumeCutoutVertexCount::Four, PlumeCutoutVertexCount::Eight}) {
        const int32 vertices = count == PlumeCutoutVertexCount::Four ? BakeFour : BakeEight;
        REQUIRE(BakePlumeCutout(BakeInput(TextureSourceFormat::G8, size, size, full, 1, 1, count),
                                out));
        REQUIRE(out.Size() == static_cast<usize>(vertices));
        bool seen[2][2] = {};
        for (int32 index = 0; index < BakeFour; ++index) {
            const Vec2 vertex = out[static_cast<usize>(index)];
            CHECK((vertex.x == 0.0f || vertex.x == corner) &&
                  (vertex.y == 0.0f || vertex.y == corner));
            seen[vertex.x == corner ? 1 : 0][vertex.y == corner ? 1 : 0] = true;
        }

        CHECK(seen[0][0] && seen[0][1] && seen[1][0] && seen[1][1]);
        for (int32 index = BakeFour; index < vertices; ++index) {
            CHECK(
                BakeSame(out[static_cast<usize>(index)], out[BakeFour - 1].x, out[BakeFour - 1].y));
        }
    }
}

TEST(PlumeCutoutBake_DiscPolygons) {
    BakeCheckDisc(PlumeCutoutVertexCount::Four, BakeFour);
    BakeCheckDisc(PlumeCutoutVertexCount::Eight, BakeEight);
}

TEST(PlumeCutoutBake_FewHullVertices) {
    SystemAllocator allocator;
    constexpr uint32 size = 8;
    // 떨어진 texel 셋(이웃 없음 — 모두 후보): 껍질 삼각형이 4 정점보다 적어 꼭짓점 그대로 + 마지막
    // 되풀이.
    Array<uint8> triangle = BakeG8(allocator, size, size);
    BakeSetG8(triangle, size, 0, 0, BakeFull8);
    BakeSetG8(triangle, size, 4, 0, BakeFull8);
    BakeSetG8(triangle, size, 0, 4, BakeFull8);
    Array<Vec2> out(allocator);
    REQUIRE(BakePlumeCutout(BakeInput(TextureSourceFormat::G8, size, size, triangle, 1, 1,
                                      PlumeCutoutVertexCount::Four),
                            out));
    REQUIRE(out.Size() == static_cast<usize>(BakeFour));
    bool seen[3] = {};
    for (int32 index = 0; index < 3; ++index) {
        const Vec2 vertex = out[static_cast<usize>(index)];
        seen[0] = seen[0] || BakeSame(vertex, 0.0f, 0.0f);
        seen[1] = seen[1] || BakeSame(vertex, 0.5f, 0.0f);
        seen[2] = seen[2] || BakeSame(vertex, 0.0f, 0.5f);
    }

    CHECK(seen[0] && seen[1] && seen[2]);
    CHECK(BakeSame(out[3], out[2].x, out[2].y));

    // 8 정점에 껍질 5(4도 8도 아님)는 꼭짓점 다섯 그대로 + 마지막 되풀이(UE FindOptimalPolygon).
    constexpr uint32 pentagon[5][2] = {{2, 0}, {6, 2}, {5, 6}, {1, 6}, {0, 2}};
    Array<uint8> five = BakeG8(allocator, size, size);
    for (const auto& point : pentagon) {
        BakeSetG8(five, size, point[0], point[1], BakeFull8);
    }

    REQUIRE(BakePlumeCutout(
        BakeInput(TextureSourceFormat::G8, size, size, five, 1, 1, PlumeCutoutVertexCount::Eight),
        out));
    REQUIRE(out.Size() == static_cast<usize>(BakeEight));
    for (const auto& point : pentagon) {
        bool found = false;
        for (usize index = 0; index < 5; ++index) {
            found = found || BakeSame(out[index], static_cast<float>(point[0]) / size,
                                      static_cast<float>(point[1]) / size);
        }

        CHECK(found);
    }

    for (usize index = 5; index < static_cast<usize>(BakeEight); ++index) {
        CHECK(BakeSame(out[index], out[4].x, out[4].y));
    }

    // 일직선 후보(껍질 둘)는 기본 프레임이고 퇴화로 세지 않는다.
    Array<uint8> line = BakeG8(allocator, size, size);
    BakeSetG8(line, size, 0, 0, BakeFull8);
    BakeSetG8(line, size, 4, 0, BakeFull8);
    auto baked = BakePlumeCutout(
        BakeInput(TextureSourceFormat::G8, size, size, line, 1, 1, PlumeCutoutVertexCount::Four),
        out);
    REQUIRE(baked);
    CHECK(baked.Value().degenerateFrames == 0);
    CHECK(BakeIsDefault(out, 0, BakeFour));

    // 반대각선 줄무늬(UE Legacy2가 끝나지 않는 배치 — PUD209)는 기본 프레임 + degenerateFrames.
    Array<uint8> anti = BakeG8(allocator, size, size);
    BakeSetG8(anti, size, 4, 0, BakeFull8);
    BakeSetG8(anti, size, 2, 2, BakeFull8);
    BakeSetG8(anti, size, 0, 4, BakeFull8);
    baked = BakePlumeCutout(
        BakeInput(TextureSourceFormat::G8, size, size, anti, 1, 1, PlumeCutoutVertexCount::Eight),
        out);
    REQUIRE(baked);
    CHECK(baked.Value().degenerateFrames == 1);
    CHECK(BakeIsDefault(out, 0, BakeEight));
}

TEST(PlumeCutoutBake_FormatsAndSources) {
    using Source = PlumeCutoutOpacitySource;
    // G8: 값 = 문턱(25)은 불통과, 소스 모드는 무시한다.
    const uint8 g8Above[] = {BakeAbove8};
    const uint8 g8At[] = {BakeAt8};
    CHECK(BakeProbe(TextureSourceFormat::G8, BakeBytes(g8Above), Source::Alpha));
    CHECK(BakeProbe(TextureSourceFormat::G8, BakeBytes(g8Above), Source::RedChannel));
    CHECK(!BakeProbe(TextureSourceFormat::G8, BakeBytes(g8At), Source::Alpha));

    // RGBA8: 채널 고르기와 밝기 평균(정수 나눗셈).
    const uint8 alpha8[] = {0, 0, 0, BakeAbove8};
    const uint8 red8[] = {BakeAbove8, 0, 0, BakeFull8};
    const uint8 green8[] = {0, BakeAbove8, 0, 0};
    const uint8 blue8[] = {0, 0, BakeAbove8, 0};
    const uint8 bright8[] = {30, 30, 18, 0};
    const uint8 dim8[] = {25, 25, 27, BakeFull8};
    CHECK(BakeProbe(TextureSourceFormat::RGBA8, BakeBytes(alpha8), Source::Alpha));
    CHECK(!BakeProbe(TextureSourceFormat::RGBA8, BakeBytes(alpha8), Source::RedChannel));
    CHECK(BakeProbe(TextureSourceFormat::RGBA8, BakeBytes(red8), Source::RedChannel));
    CHECK(BakeProbe(TextureSourceFormat::RGBA8, BakeBytes(green8), Source::GreenChannel));
    CHECK(!BakeProbe(TextureSourceFormat::RGBA8, BakeBytes(green8), Source::BlueChannel));
    CHECK(BakeProbe(TextureSourceFormat::RGBA8, BakeBytes(blue8), Source::BlueChannel));
    CHECK(BakeProbe(TextureSourceFormat::RGBA8, BakeBytes(bright8), Source::ColorBrightness));
    CHECK(!BakeProbe(TextureSourceFormat::RGBA8, BakeBytes(dim8), Source::ColorBrightness));

    // GA8·GA16: 알파 모드는 A, 그 밖은 회색(PUD211).
    const uint8 grayOnly8[] = {BakeAbove8, 0};
    const uint8 alphaOnly8[] = {0, BakeAbove8};
    CHECK(!BakeProbe(TextureSourceFormat::GA8, BakeBytes(grayOnly8), Source::Alpha));
    CHECK(BakeProbe(TextureSourceFormat::GA8, BakeBytes(grayOnly8), Source::GreenChannel));
    CHECK(BakeProbe(TextureSourceFormat::GA8, BakeBytes(grayOnly8), Source::ColorBrightness));
    CHECK(BakeProbe(TextureSourceFormat::GA8, BakeBytes(alphaOnly8), Source::Alpha));
    const uint16 grayOnly16[] = {BakeAbove16, 0};
    const uint16 alphaAt16[] = {0, BakeAt16};
    const uint16 alphaAbove16[] = {0, BakeAbove16};
    CHECK(BakeProbe(TextureSourceFormat::GA16, BakeBytes(grayOnly16), Source::RedChannel));
    CHECK(!BakeProbe(TextureSourceFormat::GA16, BakeBytes(alphaAt16), Source::Alpha));
    CHECK(BakeProbe(TextureSourceFormat::GA16, BakeBytes(alphaAbove16), Source::Alpha));

    // RGBA16: 16 bit 문턱 6553.
    const uint16 alpha16[] = {0, 0, 0, BakeAbove16};
    const uint16 bright16[] = {BakeAbove16, BakeAbove16, BakeAbove16, 0};
    const uint16 dim16[] = {BakeAt16, BakeAt16, BakeAt16, 0};
    CHECK(BakeProbe(TextureSourceFormat::RGBA16, BakeBytes(alpha16), Source::Alpha));
    CHECK(BakeProbe(TextureSourceFormat::RGBA16, BakeBytes(bright16), Source::ColorBrightness));
    CHECK(!BakeProbe(TextureSourceFormat::RGBA16, BakeBytes(dim16), Source::ColorBrightness));
    // RGBA16 채널 순서는 R·G·B·A다(UE RGBA16).
    const uint16 red16[] = {BakeAbove16, 0, 0, 0};
    const uint16 green16[] = {0, BakeAbove16, 0, 0};
    const uint16 blue16[] = {0, 0, BakeAbove16, 0};
    CHECK(BakeProbe(TextureSourceFormat::RGBA16, BakeBytes(red16), Source::RedChannel));
    CHECK(!BakeProbe(TextureSourceFormat::RGBA16, BakeBytes(red16), Source::GreenChannel));
    CHECK(BakeProbe(TextureSourceFormat::RGBA16, BakeBytes(green16), Source::GreenChannel));
    CHECK(!BakeProbe(TextureSourceFormat::RGBA16, BakeBytes(green16), Source::BlueChannel));
    CHECK(BakeProbe(TextureSourceFormat::RGBA16, BakeBytes(blue16), Source::BlueChannel));
    CHECK(!BakeProbe(TextureSourceFormat::RGBA16, BakeBytes(blue16), Source::Alpha));

    // RGBA16F·RGBA32F·R32F: float 비교(값 = 문턱 불통과).
    const uint16 half[] = {0, 0, 0, BakeHalf(0.5f)};
    CHECK(BakeProbe(TextureSourceFormat::RGBA16F, BakeBytes(half), Source::Alpha));
    CHECK(!BakeProbe(TextureSourceFormat::RGBA16F, BakeBytes(half), Source::Alpha, 0.5f));
    CHECK(!BakeProbe(TextureSourceFormat::RGBA16F, BakeBytes(half), Source::RedChannel));
    const float full32[] = {0.2f, 0.2f, 0.2f, 0.5f};
    CHECK(BakeProbe(TextureSourceFormat::RGBA32F, BakeBytes(full32), Source::ColorBrightness));
    CHECK(!BakeProbe(TextureSourceFormat::RGBA32F, BakeBytes(full32), Source::Alpha, 0.5f));
    CHECK(BakeProbe(TextureSourceFormat::RGBA32F, BakeBytes(full32), Source::Alpha, 0.49f));
    const float r32[] = {0.2f};
    CHECK(BakeProbe(TextureSourceFormat::R32F, BakeBytes(r32), Source::Alpha));
    CHECK(!BakeProbe(TextureSourceFormat::R32F, BakeBytes(r32), Source::Alpha, 0.2f));

    // 정수 문턱 clamp: 음수는 0(1이 통과), 1 이상은 255(255도 불통과).
    const uint8 one8[] = {1};
    const uint8 zero8[] = {0};
    const uint8 max8[] = {BakeFull8};
    CHECK(BakeProbe(TextureSourceFormat::G8, BakeBytes(one8), Source::Alpha, -1.0f));
    CHECK(!BakeProbe(TextureSourceFormat::G8, BakeBytes(zero8), Source::Alpha, -1.0f));
    CHECK(!BakeProbe(TextureSourceFormat::G8, BakeBytes(max8), Source::Alpha, 2.0f));

    // 거대 문턱도 같은 clamp다(int32 넘침으로 멈추지 않는다): 8·16 bit 경로 모두.
    CHECK(BakeProbe(TextureSourceFormat::G8, BakeBytes(one8), Source::Alpha, -BakeHugeThreshold));
    CHECK(!BakeProbe(TextureSourceFormat::G8, BakeBytes(max8), Source::Alpha, BakeHugeThreshold));
    CHECK(BakeProbe(TextureSourceFormat::RGBA16, BakeBytes(alpha16), Source::Alpha,
                    -BakeHugeThreshold));
    CHECK(!BakeProbe(TextureSourceFormat::RGBA16, BakeBytes(alpha16), Source::Alpha,
                     BakeHugeThreshold));
}

TEST(PlumeCutoutBake_UnsupportedFormats) {
    SystemAllocator allocator;
    for (const TextureSourceFormat format : {TextureSourceFormat::G16, TextureSourceFormat::R16F}) {
        // 모두 0인 원본이어도 굽지 않고 기본 사각형이다(UE IsSupportedFormat 거짓 갈래).
        Array<uint8> bytes(allocator);
        REQUIRE(bytes.TryResize(BakeProbeSize * BakeProbeSize * sizeof(uint16)));
        for (usize index = 0; index < bytes.Size(); ++index) {
            bytes[index] = 0;
        }

        Array<Vec2> out(allocator);
        auto baked = BakePlumeCutout(BakeInput(format, BakeProbeSize, BakeProbeSize, bytes, 2, 1,
                                               PlumeCutoutVertexCount::Four),
                                     out);
        REQUIRE(baked);
        CHECK(baked.Value().unsupportedFormat);
        REQUIRE(out.Size() == static_cast<usize>(2 * BakeFour));
        CHECK(BakeIsDefault(out, 0, BakeFour) && BakeIsDefault(out, 1, BakeFour));
    }
}

TEST(PlumeCutoutBake_NextFrameMerge) {
    SystemAllocator allocator;
    constexpr uint32 size = 4;
    // 2 × 2 격자(프레임 2 × 2 texel, 차례 0 = (0,0), 1 = (1,0), 2 = (0,1), 3 = (1,1)). 프레임 2에만
    // 불투명 texel — 프레임 1의 다음은 2라(PUD207 — UE식 1 / 4 나눗셈이면 0번) 후보가 생겨 기본
    // 사각형, 프레임 0·3은 비었다.
    Array<uint8> bytes = BakeG8(allocator, size, size);
    BakeSetG8(bytes, size, 0, 2, BakeFull8);
    Array<Vec2> out(allocator);
    REQUIRE(BakePlumeCutout(
        BakeInput(TextureSourceFormat::G8, size, size, bytes, 2, 2, PlumeCutoutVertexCount::Four),
        out));
    REQUIRE(out.Size() == static_cast<usize>(4 * BakeFour));
    CHECK(BakeIsEmpty(out, 0, BakeFour));
    CHECK(BakeIsDefault(out, 1, BakeFour));
    CHECK(BakeIsDefault(out, 2, BakeFour));
    CHECK(BakeIsEmpty(out, 3, BakeFour));

    // 마지막 프레임은 0번과 합친다.
    Array<uint8> first = BakeG8(allocator, size, size);
    BakeSetG8(first, size, 1, 1, BakeFull8);
    REQUIRE(BakePlumeCutout(
        BakeInput(TextureSourceFormat::G8, size, size, first, 2, 2, PlumeCutoutVertexCount::Four),
        out));
    CHECK(BakeIsDefault(out, 0, BakeFour));
    CHECK(BakeIsEmpty(out, 1, BakeFour));
    CHECK(BakeIsEmpty(out, 2, BakeFour));
    CHECK(BakeIsDefault(out, 3, BakeFour));
}

TEST(PlumeCutoutBake_GridRounding) {
    SystemAllocator allocator;
    // 가로 10 / 3: 프레임 폭 3, 시작 0·3·7(반올림 — 버림이면 6). x = 9는 프레임 2(7–9)에만 든다.
    constexpr uint32 width = 10;
    Array<uint8> wide = BakeG8(allocator, width, 1);
    BakeSetG8(wide, width, 9, 0, BakeFull8);
    Array<Vec2> out(allocator);
    REQUIRE(BakePlumeCutout(
        BakeInput(TextureSourceFormat::G8, width, 1, wide, 3, 1, PlumeCutoutVertexCount::Four),
        out));
    REQUIRE(out.Size() == static_cast<usize>(3 * BakeFour));
    CHECK(BakeIsEmpty(out, 0, BakeFour));
    CHECK(BakeIsDefault(out, 1, BakeFour));
    CHECK(BakeIsDefault(out, 2, BakeFour));

    // 세로 5 / 2: 프레임 높이 2(잘림), 시작 0·2 — 행 4는 어느 프레임에도 들지 않는다.
    Array<uint8> tall = BakeG8(allocator, 1, 5);
    BakeSetG8(tall, 1, 0, 4, BakeFull8);
    REQUIRE(BakePlumeCutout(
        BakeInput(TextureSourceFormat::G8, 1, 5, tall, 1, 2, PlumeCutoutVertexCount::Four), out));
    CHECK(BakeIsEmpty(out, 0, BakeFour) && BakeIsEmpty(out, 1, BakeFour));

    // 텍스처가 격자보다 작다(프레임 폭 0): 꽉 차도 모두 (0, 0).
    Array<uint8> narrow = BakeG8(allocator, 2, 2);
    for (usize index = 0; index < narrow.Size(); ++index) {
        narrow[index] = BakeFull8;
    }

    REQUIRE(BakePlumeCutout(
        BakeInput(TextureSourceFormat::G8, 2, 2, narrow, 4, 1, PlumeCutoutVertexCount::Four), out));
    REQUIRE(out.Size() == static_cast<usize>(4 * BakeFour));
    for (int32 frame = 0; frame < 4; ++frame) {
        CHECK(BakeIsEmpty(out, frame, BakeFour));
    }
}

TEST(PlumeCutoutBake_InputErrors) {
    SystemAllocator allocator;
    Array<uint8> bytes = BakeG8(allocator, 4, 4);
    const PlumeCutoutBakeInput valid =
        BakeInput(TextureSourceFormat::G8, 4, 4, bytes, 1, 1, PlumeCutoutVertexCount::Four);
    Array<Vec2> out(allocator);
    const auto expect = [&](PlumeCutoutBakeInput input, ErrorCode error) noexcept {
        REQUIRE(out.TryPushBack(Vec2(1.0f, 1.0f)));
        auto baked = BakePlumeCutout(input, out);
        CHECK(!baked && baked.Error() == error);
        CHECK(out.IsEmpty());
    };

    PlumeCutoutBakeInput input = valid;
    input.subImagesX = 0;
    expect(input, ErrorCode::InvalidArgument);
    input = valid;
    input.subImagesY = -1;
    expect(input, ErrorCode::InvalidArgument);
    input = valid;
    input.subImagesX = 65;
    input.subImagesY = 64;
    expect(input, ErrorCode::InvalidArgument);
    input = valid;
    input.alphaThreshold = platform::BitCast<float>(BakeQuietNanBits);
    expect(input, ErrorCode::InvalidArgument);
    input = valid;
    input.format = TextureSourceFormat::Invalid;
    expect(input, ErrorCode::InvalidArgument);
    input = valid;
    input.sizeX = 0;
    expect(input, ErrorCode::InvalidArgument);
    input = valid;
    input.mip0 = bytes.View().Slice(0, bytes.Size() - 1);
    expect(input, ErrorCode::CorruptData);
    input = valid;
    input.sizeY = 5;
    expect(input, ErrorCode::CorruptData);

    // 상한 그대로(64 × 64)는 받는다.
    input = valid;
    input.subImagesX = 64;
    input.subImagesY = 64;
    REQUIRE(BakePlumeCutout(input, out));
    CHECK(out.Size() == static_cast<usize>(PlumeCutoutMaxFrames * BakeFour));
}

TEST(PlumeCutoutBake_Deterministic) {
    SystemAllocator allocator;
    const Array<uint8> bytes = BakeDisc(allocator);
    const PlumeCutoutBakeInput input =
        BakeInput(TextureSourceFormat::G8, BakeDiscSize, BakeDiscSize, bytes, 1, 1,
                  PlumeCutoutVertexCount::Eight);
    Array<Vec2> first(allocator);
    Array<Vec2> second(allocator);
    REQUIRE(BakePlumeCutout(input, first));
    REQUIRE(BakePlumeCutout(input, second));
    REQUIRE(first.Size() == second.Size());
    CHECK(platform::MemoryCompare(first.Data(), second.Data(), first.Size() * sizeof(Vec2)) == 0);
}

} // namespace plume_cutout_bake_tests_file

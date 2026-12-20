#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/HeterogeneousVolumeAvsm.h>
#include <Renderer/HeterogeneousVolumeShadow.h>
#include <TestSupport/Test.h>

// HV6b AVSM CPU 참조 시험이다(Docs/Design/Renderer 47.5e절): linked list 쌓기(넘침 — 압축 켬·끔,
// j == prev), 합치기(X 순서·τ 곱), 압축(단일 노드 0, 위·아래 단, 아래 단 1 밀림, 채움), 표본(begin
// 앞 1, end 뒤 마지막 τ, 지수 보간, binary == vectorized), 묶기·풀기(구간 0, 개수 64 → 0), 맵
// 표본(4 탭 bilinear).
namespace rocks::test {

namespace heterogeneous_volume_avsm_tests_file {

using platform::PlatformMath;
using render::HeterogeneousVolumeAvsmIndirection;
using render::HeterogeneousVolumeAvsmList;
using render::HeterogeneousVolumeAvsmNull;
using render::HeterogeneousVolumeAvsmSample;

// half τ·16 bit 고정 소수 X 양자화를 덮는 허용치다.
constexpr double QuantizedTolerance = 2.0e-3;

bool AvsmNear(double actual, double expected, double tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

// 표본 count개(X = x0 + i·dx, τ = exp(−σ·i·dx))를 AddSample로 쌓고 마지막을 Finish로 닫은 list다.
HeterogeneousVolumeAvsmList BuildList(uint32 maxSampleCount, uint32 count, float x0, float dx,
                                      float sigma) noexcept {
    HeterogeneousVolumeAvsmList list;
    list.maxSampleCount = maxSampleCount;
    uint32 prev = HeterogeneousVolumeAvsmNull;
    uint32 index = 0;
    for (uint32 i = 0; i + 1 < count; ++i) {
        const float x = x0 + dx * static_cast<float>(i);
        const float tau =
            static_cast<float>(PlatformMath::Exp(-sigma * dx * static_cast<float>(i)));
        render::HeterogeneousVolumeAvsmAddSample(list, {x, tau}, prev, index);
    }

    const float last = dx * static_cast<float>(count - 1);
    render::HeterogeneousVolumeAvsmFinish(
        list, {x0 + last, static_cast<float>(PlatformMath::Exp(-sigma * last))}, prev, index);
    return list;
}

// 노드 0부터 next를 따라 걸은 X 목록이다(개수를 돌려준다).
uint32 WalkX(const HeterogeneousVolumeAvsmList& list, float* xs, uint32 capacity) noexcept {
    uint32 count = 0;
    uint32 at = 0;
    while (at != HeterogeneousVolumeAvsmNull && count < capacity) {
        xs[count++] = render::HeterogeneousVolumeAvsmNodeSample(list, at).x;
        at = render::HeterogeneousVolumeAvsmNodeNext(list, at);
    }

    return count;
}

} // namespace heterogeneous_volume_avsm_tests_file

using namespace heterogeneous_volume_avsm_tests_file;

// 쌓기: 넘치지 않으면 순서대로 잇고, 넘치면 압축 끔은 마지막 자리를 덮고 압축 켬은 오차가 가장 작은
// 노드를 빼 새 표본을 끝에 잇는다(j == prev면 그 자리를 덮는다 — UE 그대로).
TEST(Renderer_HeterogeneousVolumeAvsmList) {
    const HeterogeneousVolumeAvsmList plain = BuildList(8, 6, 0.0f, 1.0f, 0.1f);
    float xs[16] = {};
    REQUIRE(WalkX(plain, xs, 16) == 6);
    for (uint32 i = 0; i < 6; ++i) {
        CHECK(xs[i] == static_cast<float>(i));
        CHECK(AvsmNear(render::HeterogeneousVolumeAvsmNodeSample(plain, i).tau,
                       PlatformMath::Exp(-0.1 * i), QuantizedTolerance));
    }

    CHECK(render::HeterogeneousVolumeAvsmNodePrev(plain, 0) == HeterogeneousVolumeAvsmNull);
    CHECK(render::HeterogeneousVolumeAvsmNodePrev(plain, 3) == 2);
    CHECK(render::HeterogeneousVolumeAvsmNodeNext(plain, 5) == HeterogeneousVolumeAvsmNull);
    // list 밖 번호는 읽기 기본값·Null이다.
    CHECK(render::HeterogeneousVolumeAvsmNodeNext(plain, 8) == HeterogeneousVolumeAvsmNull);
    CHECK(render::HeterogeneousVolumeAvsmNodeSample(plain, 9).tau == 1.0f);

    const auto addAll = [](HeterogeneousVolumeAvsmList& list,
                           const HeterogeneousVolumeAvsmSample* s, uint32 count, bool compression,
                           HeterogeneousVolumeAvsmSample last) {
        uint32 prev = HeterogeneousVolumeAvsmNull;
        uint32 index = 0;
        for (uint32 i = 0; i < count; ++i) {
            render::HeterogeneousVolumeAvsmAddOrReplaceSample(list, s[i], compression, prev, index);
        }

        render::HeterogeneousVolumeAvsmFinish(list, last, prev, index);
    };

    // 압축 끔(M 4): 0·1·2 뒤 마지막 자리(3)를 덮다가 Finish가 닫는다.
    const HeterogeneousVolumeAvsmSample overflow[6] = {{0.0f, 1.0f}, {1.0f, 0.9f}, {2.0f, 0.8f},
                                                       {3.0f, 0.7f}, {4.0f, 0.6f}, {5.0f, 0.5f}};
    HeterogeneousVolumeAvsmList replaced;
    replaced.maxSampleCount = 4;
    addAll(replaced, overflow, 6, false, {9.0f, 0.1f});
    REQUIRE(WalkX(replaced, xs, 16) == 4);
    CHECK(xs[0] == 0.0f && xs[1] == 1.0f && xs[2] == 2.0f && xs[3] == 9.0f);

    // 압축 켬(M 4): (1, 0.9)는 (0, 1)–(2, 0.8) 직선 위라 오차 0으로 빠지고 새 표본 (3, 0.2)가 그
    // 자리에 들어가 2 뒤로 이어진다.
    const HeterogeneousVolumeAvsmSample linear[4] = {
        {0.0f, 1.0f}, {1.0f, 0.9f}, {2.0f, 0.8f}, {3.0f, 0.2f}};
    HeterogeneousVolumeAvsmList compressed;
    compressed.maxSampleCount = 4;
    addAll(compressed, linear, 4, true, {4.0f, 0.1f});
    REQUIRE(WalkX(compressed, xs, 16) == 4);
    CHECK(xs[0] == 0.0f && xs[1] == 2.0f && xs[2] == 3.0f && xs[3] == 4.0f);
    CHECK(render::HeterogeneousVolumeAvsmNodeNext(compressed, 2) == 1);
    CHECK(AvsmNear(render::HeterogeneousVolumeAvsmNodeSample(compressed, 1).tau, 0.2,
                   QuantizedTolerance));

    // j == prev: (2, 0.45)가 (1, 0.5)–(3, 0.4) 직선 위라 prev 자리를 새 표본으로 덮는다.
    const HeterogeneousVolumeAvsmSample bend[4] = {
        {0.0f, 1.0f}, {1.0f, 0.5f}, {2.0f, 0.45f}, {3.0f, 0.4f}};
    HeterogeneousVolumeAvsmList same;
    same.maxSampleCount = 4;
    addAll(same, bend, 4, true, {4.0f, 0.3f});
    REQUIRE(WalkX(same, xs, 16) == 4);
    CHECK(xs[0] == 0.0f && xs[1] == 1.0f && xs[2] == 3.0f && xs[3] == 4.0f);

    // 빈 list는 노드 0 = (0, 1) 하나다.
    HeterogeneousVolumeAvsmList empty;
    empty.maxSampleCount = 8;
    render::HeterogeneousVolumeAvsmEmpty(empty);
    REQUIRE(WalkX(empty, xs, 16) == 1);
    CHECK(xs[0] == 0.0f && render::HeterogeneousVolumeAvsmNodeSample(empty, 0).tau == 1.0f);
}

// 합치기: X 순서로 섞고 τ에 상대 list의 직전 τ를 곱한다.
TEST(Renderer_HeterogeneousVolumeAvsmCombine) {
    HeterogeneousVolumeAvsmList a;
    a.maxSampleCount = 8;
    HeterogeneousVolumeAvsmList b;
    b.maxSampleCount = 8;
    uint32 prev = HeterogeneousVolumeAvsmNull;
    uint32 index = 0;
    render::HeterogeneousVolumeAvsmAddSample(a, {1.0f, 1.0f}, prev, index);
    render::HeterogeneousVolumeAvsmFinish(a, {2.0f, 0.5f}, prev, index);
    prev = HeterogeneousVolumeAvsmNull;
    index = 0;
    render::HeterogeneousVolumeAvsmAddSample(b, {1.5f, 1.0f}, prev, index);
    render::HeterogeneousVolumeAvsmFinish(b, {3.0f, 0.6f}, prev, index);

    HeterogeneousVolumeAvsmList out;
    render::HeterogeneousVolumeAvsmCombine(a, b, true, out);
    CHECK(out.maxSampleCount == 8);
    float xs[16] = {};
    REQUIRE(WalkX(out, xs, 16) == 4);
    CHECK(xs[0] == 1.0f && xs[1] == 1.5f && xs[2] == 2.0f && xs[3] == 3.0f);
    const double expected[4] = {1.0, 1.0, 0.5, 0.3};
    uint32 at = 0;
    for (uint32 i = 0; i < 4; ++i) {
        CHECK(AvsmNear(render::HeterogeneousVolumeAvsmNodeSample(out, at).tau, expected[i],
                       QuantizedTolerance));
        at = render::HeterogeneousVolumeAvsmNodeNext(out, at);
    }
}

// 묶기·풀기: indirection 왕복(개수 6 bit — 64는 0, UE 그대로), 표본 X 고정 소수(구간 0은 begin,
// 구간 밖은 clamp)다.
TEST(Renderer_HeterogeneousVolumeAvsmPacking) {
    HeterogeneousVolumeAvsmIndirection indirection;
    indirection.pixelOffset = (1u << 26) - 1u;
    indirection.sampleCount = 63;
    indirection.beginX = -5.5f;
    indirection.endX = 7.25f;
    uint32 packed[4] = {};
    render::PackHeterogeneousVolumeAvsmIndirection(indirection, packed);
    HeterogeneousVolumeAvsmIndirection back =
        render::UnpackHeterogeneousVolumeAvsmIndirection(packed);
    CHECK(back.pixelOffset == indirection.pixelOffset && back.sampleCount == 63 &&
          back.beginX == -5.5f && back.endX == 7.25f && packed[3] == 0);
    indirection.sampleCount = 64;
    render::PackHeterogeneousVolumeAvsmIndirection(indirection, packed);
    CHECK(render::UnpackHeterogeneousVolumeAvsmIndirection(packed).sampleCount == 0);

    const uint32 sample = render::PackHeterogeneousVolumeAvsmSample({1.0f, 0.5f}, back);
    const HeterogeneousVolumeAvsmSample unpacked =
        render::UnpackHeterogeneousVolumeAvsmSample(sample, back);
    CHECK(AvsmNear(unpacked.x, 1.0, 12.75 / 65504.0) && unpacked.tau == 0.5f);
    CHECK(render::UnpackHeterogeneousVolumeAvsmSample(
              render::PackHeterogeneousVolumeAvsmSample({-9.0f, 1.0f}, back), back)
              .x == -5.5f);
    CHECK(render::UnpackHeterogeneousVolumeAvsmSample(
              render::PackHeterogeneousVolumeAvsmSample({9.0f, 1.0f}, back), back)
              .x == 7.25f);

    HeterogeneousVolumeAvsmIndirection flat;
    flat.beginX = 3.0f;
    flat.endX = 3.0f;
    const uint32 flatSample = render::PackHeterogeneousVolumeAvsmSample({8.0f, 0.25f}, flat);
    CHECK((flatSample & 0xFFFFu) == 0);
    CHECK(render::UnpackHeterogeneousVolumeAvsmSample(flatSample, flat).x == 3.0f);

    CHECK(render::HeterogeneousVolumeAvsmSampleStride(8) == 12);
    CHECK(render::HeterogeneousVolumeAvsmSampleStride(16) == 20);
    CHECK(render::HeterogeneousVolumeAvsmSampleStride(64) == 80);
    CHECK(render::HeterogeneousVolumeAvsmSampleStride(2) == 8);
}

// 보간: τ_a 0이면 0, ΔX 0이면 τ_a, τ_b 0이면 지나서 0, 그 밖은 지수 맞춤이다.
TEST(Renderer_HeterogeneousVolumeAvsmInterpolate) {
    CHECK(render::HeterogeneousVolumeAvsmInterpolate({0.0f, 0.0f}, {1.0f, 0.5f}, 0.5f) == 0.0f);
    CHECK(render::HeterogeneousVolumeAvsmInterpolate({1.0f, 0.7f}, {1.0f, 0.5f}, 2.0f) == 0.7f);
    CHECK(render::HeterogeneousVolumeAvsmInterpolate({1.0f, 0.7f}, {2.0f, 0.0f}, 1.5f) == 0.0f);
    CHECK(render::HeterogeneousVolumeAvsmInterpolate({1.0f, 0.7f}, {2.0f, 0.0f}, 1.0f) == 0.7f);
    CHECK(AvsmNear(render::HeterogeneousVolumeAvsmInterpolate({1.0f, 0.8f}, {3.0f, 0.2f}, 2.0f),
                   0.8 * PlatformMath::Sqrt(0.25), 1.0e-5));
    // 구간 밖은 끝값이다.
    CHECK(AvsmNear(render::HeterogeneousVolumeAvsmInterpolate({1.0f, 0.8f}, {3.0f, 0.2f}, 5.0f),
                   0.2, 1.0e-5));
}

// 압축 배치와 표본이다: 위 단 = 노드 0·4·8…, 아래 단 k = 노드 k + 1(UE 1 밀림), 남은 칸은 마지막
// 노드.
TEST(Renderer_HeterogeneousVolumeAvsmCompress) {
    // 노드 6개(X 10·12·…·20), 픽셀 자리 12(둘째 픽셀, S 12)다.
    const HeterogeneousVolumeAvsmList list = BuildList(8, 6, 10.0f, 2.0f, 0.15f);
    uint32 samples[24] = {};
    uint32 indirection[4] = {};
    render::HeterogeneousVolumeAvsmCompress(list, 12, indirection, Span<uint32>(samples, 24));
    const HeterogeneousVolumeAvsmIndirection unpacked =
        render::UnpackHeterogeneousVolumeAvsmIndirection(indirection);
    CHECK(unpacked.pixelOffset == 12 && unpacked.sampleCount == 6 && unpacked.beginX == 10.0f &&
          unpacked.endX == 20.0f);
    CHECK(samples[0] == 0 && samples[11] == 0);
    const auto xAt = [&](usize at) noexcept {
        return render::UnpackHeterogeneousVolumeAvsmSample(samples[at], unpacked).x;
    };
    const double xTolerance = 10.0 / 65504.0;
    CHECK(AvsmNear(xAt(12), 10.0, xTolerance) && AvsmNear(xAt(13), 18.0, xTolerance) &&
          AvsmNear(xAt(14), 20.0, xTolerance) && AvsmNear(xAt(15), 20.0, xTolerance));
    for (usize k = 0; k < 8; ++k) {
        const double expected = k < 5 ? 12.0 + 2.0 * static_cast<double>(k) : 20.0;
        CHECK(AvsmNear(xAt(16 + k), expected, xTolerance));
    }

    const Span<const uint32> view(samples, 24);
    CHECK(render::HeterogeneousVolumeAvsmSampleBinary(indirection, view, 9.0f) == 1.0f);
    CHECK(render::HeterogeneousVolumeAvsmSampleVectorized(indirection, view, 9.0f) == 1.0f);
    CHECK(AvsmNear(render::HeterogeneousVolumeAvsmSampleBinary(indirection, view, 25.0f),
                   PlatformMath::Exp(-0.15 * 10.0), QuantizedTolerance));
    // 지수 τ라 구간 안 보간이 해석값과 같다.
    for (float z = 10.25f; z < 20.0f; z += 0.5f) {
        const double expected = PlatformMath::Exp(-0.15 * (z - 10.0));
        const float binary = render::HeterogeneousVolumeAvsmSampleBinary(indirection, view, z);
        CHECK(AvsmNear(binary, expected, QuantizedTolerance));
        CHECK(AvsmNear(render::HeterogeneousVolumeAvsmSampleVectorized(indirection, view, z),
                       binary, 1.0e-6));
    }

    // 위 단 셋(노드 11개, M 16)에서도 binary와 vectorized가 같다.
    const HeterogeneousVolumeAvsmList longer = BuildList(16, 11, 0.0f, 1.0f, 0.2f);
    uint32 longSamples[20] = {};
    uint32 longIndirection[4] = {};
    render::HeterogeneousVolumeAvsmCompress(longer, 0, longIndirection,
                                            Span<uint32>(longSamples, 20));
    const Span<const uint32> longView(longSamples, 20);
    for (float z = 0.0f; z < 10.5f; z += 0.3f) {
        const float binary =
            render::HeterogeneousVolumeAvsmSampleBinary(longIndirection, longView, z);
        CHECK(AvsmNear(binary, PlatformMath::Exp(-0.2 * math::Min(z, 10.0f)), QuantizedTolerance));
        CHECK(
            AvsmNear(render::HeterogeneousVolumeAvsmSampleVectorized(longIndirection, longView, z),
                     binary, 1.0e-6));
    }

    // 노드 하나(빈 list)는 개수 0이고 어디서나 1이다(UE 그대로).
    HeterogeneousVolumeAvsmList empty;
    empty.maxSampleCount = 8;
    render::HeterogeneousVolumeAvsmEmpty(empty);
    uint32 emptySamples[12] = {};
    uint32 emptyIndirection[4] = {};
    render::HeterogeneousVolumeAvsmCompress(empty, 0, emptyIndirection,
                                            Span<uint32>(emptySamples, 12));
    CHECK(render::UnpackHeterogeneousVolumeAvsmIndirection(emptyIndirection).sampleCount == 0);
    const Span<const uint32> emptyView(emptySamples, 12);
    CHECK(render::HeterogeneousVolumeAvsmSampleBinary(emptyIndirection, emptyView, 5.0f) == 1.0f);
    CHECK(render::HeterogeneousVolumeAvsmSampleVectorized(emptyIndirection, emptyView, 5.0f) ==
          1.0f);
}

// 맵 표본: 면 하나(r 2)의 네 픽셀 중앙(가중 ½)을 bilinear로 섞는다(end 뒤라 픽셀마다 마지막 τ).
TEST(Renderer_HeterogeneousVolumeAvsmReference) {
    render::HeterogeneousVolumeShadowMapSetup spot;
    CHECK(render::SampleHeterogeneousVolumeAvsmReference(spot, {}, {}, Vec3d(1.0, 0.0, 0.0)) ==
          1.0f);
    spot.faceCount = 1;
    spot.resolution = 2;
    spot.faces[0].translatedWorldToShadow =
        Mat4d::FromRows(Vec4d(0.0, 0.0, 0.0, 0.0), Vec4d(0.0, 0.0, 0.0, 0.0),
                        Vec4d(0.0, 0.0, 0.0, 0.0), Vec4d(0.5, 0.5, 0.5, 1.0));
    const uint32 stride = render::HeterogeneousVolumeAvsmSampleStride(8);
    uint32 indirection[4 * 4] = {};
    uint32 samples[4 * 12] = {};
    const float values[4] = {0.25f, 0.5f, 0.75f, 1.0f};
    for (uint32 pixel = 0; pixel < 4; ++pixel) {
        HeterogeneousVolumeAvsmList list;
        list.maxSampleCount = 8;
        uint32 prev = HeterogeneousVolumeAvsmNull;
        uint32 index = 0;
        render::HeterogeneousVolumeAvsmAddSample(list, {0.0f, 1.0f}, prev, index);
        render::HeterogeneousVolumeAvsmFinish(list, {100.0f, values[pixel]}, prev, index);
        uint32 packed[4] = {};
        render::HeterogeneousVolumeAvsmCompress(list, pixel * stride, packed,
                                                Span<uint32>(samples, 4 * 12));
        for (uint32 lane = 0; lane < 4; ++lane) {
            indirection[pixel * 4 + lane] = packed[lane];
        }
    }

    const Span<const uint32> indirectionView(indirection, 16);
    const Span<const uint32> samplesView(samples, 48);
    CHECK(AvsmNear(render::SampleHeterogeneousVolumeAvsmReference(
                       spot, indirectionView, samplesView, Vec3d(200.0, 0.0, 0.0)),
                   0.625, 1.0e-6));
    // 원점에서 50이면 픽셀마다 지수 보간(√v)이다.
    const double half =
        (PlatformMath::Sqrt(0.25) + PlatformMath::Sqrt(0.5) + PlatformMath::Sqrt(0.75) + 1.0) / 4.0;
    CHECK(AvsmNear(render::SampleHeterogeneousVolumeAvsmReference(
                       spot, indirectionView, samplesView, Vec3d(0.0, 50.0, 0.0)),
                   half, QuantizedTolerance));
}

// 반투명 합성 카메라 맵(47.5e절 HV6c1)이다: Beer 텍셀 → AVSM 픽셀 변환(수 2, 시작·끝 X, 위 t[0] =
// (T₀, τ₀), 나머지 칸 (T₁, τ₁) — 다른 픽셀 자리는 그대로), 두 표본 방식의 값(T₀ 앞 1, 사이 지수
// 맞춤, T₁ 뒤 τ₁), 지운 값(무효 — 어디서나 1)과 안개 위 합성 가중(0·1·SafeRcp·saturate)이다.
TEST(Renderer_HeterogeneousVolumeAvsmCameraMap) {
    CHECK(render::HeterogeneousVolumeAvsmSampleStride(
              render::HeterogeneousVolumeBeerCameraSampleCount) == 8);
    uint32 samples[16] = {};
    uint32 indirection[4] = {};
    render::ConvertHeterogeneousVolumeBeerToAvsm(
        render::HeterogeneousVolumeBeerTexel{100.0f, 300.0f, 0.8f, 0.2f}, 8, indirection,
        Span<uint32>(samples, 16));
    const HeterogeneousVolumeAvsmIndirection unpacked =
        render::UnpackHeterogeneousVolumeAvsmIndirection(indirection);
    CHECK(unpacked.pixelOffset == 8 && unpacked.sampleCount == 2 && unpacked.beginX == 100.0f &&
          unpacked.endX == 300.0f);
    for (usize at = 0; at < 8; ++at) {
        CHECK(samples[at] == 0);
    }

    const double xTolerance = 200.0 / 65504.0;
    const HeterogeneousVolumeAvsmSample first =
        render::UnpackHeterogeneousVolumeAvsmSample(samples[8], unpacked);
    CHECK(AvsmNear(first.x, 100.0, xTolerance) && AvsmNear(first.tau, 0.8, QuantizedTolerance));
    for (usize at = 9; at < 16; ++at) {
        const HeterogeneousVolumeAvsmSample rest =
            render::UnpackHeterogeneousVolumeAvsmSample(samples[at], unpacked);
        CHECK(AvsmNear(rest.x, 300.0, xTolerance) && AvsmNear(rest.tau, 0.2, QuantizedTolerance));
    }

    const Span<const uint32> view(samples, 16);
    const auto both = [&](const uint32(&packed)[4], Span<const uint32> data, float z,
                          double expected) noexcept {
        CHECK(AvsmNear(render::HeterogeneousVolumeAvsmSampleBinary(packed, data, z), expected,
                       QuantizedTolerance));
        CHECK(AvsmNear(render::HeterogeneousVolumeAvsmSampleVectorized(packed, data, z), expected,
                       QuantizedTolerance));
    };
    both(indirection, view, 50.0f, 1.0);
    both(indirection, view, 400.0f, 0.2);
    // 사이는 지수 맞춤 τ₀·(τ₁/τ₀)^((z − T₀)/(T₁ − T₀))다.
    both(indirection, view, 200.0f, 0.4);
    both(indirection, view, 150.0f, 0.8 * PlatformMath::Pow(0.25, 0.25));

    // 지운 값(최대 추적 거리, 0, 1, 1 — 산란이 없는 픽셀)은 어디서나 1이다.
    uint32 clearedSamples[8] = {};
    uint32 clearedIndirection[4] = {};
    render::ConvertHeterogeneousVolumeBeerToAvsm(
        render::HeterogeneousVolumeBeerTexel{1.0e6f, 0.0f, 1.0f, 1.0f}, 0, clearedIndirection,
        Span<uint32>(clearedSamples, 8));
    const Span<const uint32> clearedView(clearedSamples, 8);
    both(clearedIndirection, clearedView, 50.0f, 1.0);
    both(clearedIndirection, clearedView, 2.0e6f, 1.0);

    // 안개 위 합성: T = 1이면 안개 그대로, T = a(볼륨 전체가 앞)면 가중 1, a = 1(볼륨 없음)이면
    // SafeRcp 0, T < a는 가중 saturate 1, 사이는 (1 − T)/(1 − a)다.
    const Vector4<double> fog(0.1, 0.2, 0.3, 0.5);
    const Vec3d radiance(2.0, 4.0, 6.0);
    const Vector4<double> none = render::HeterogeneousVolumeTranslucentFog(fog, radiance, 0.2, 1.0);
    CHECK(AvsmNear(none.x, 0.1, 1.0e-12) && AvsmNear(none.z, 0.3, 1.0e-12) &&
          AvsmNear(none.w, 0.5, 1.0e-12));
    const Vector4<double> full = render::HeterogeneousVolumeTranslucentFog(fog, radiance, 0.2, 0.2);
    CHECK(AvsmNear(full.x, 2.0 + 0.02, 1.0e-12) && AvsmNear(full.y, 4.0 + 0.04, 1.0e-12) &&
          AvsmNear(full.w, 0.1, 1.0e-12));
    const Vector4<double> empty =
        render::HeterogeneousVolumeTranslucentFog(fog, radiance, 1.0, 0.5);
    CHECK(AvsmNear(empty.x, 0.05, 1.0e-12) && AvsmNear(empty.w, 0.25, 1.0e-12));
    const Vector4<double> over = render::HeterogeneousVolumeTranslucentFog(fog, radiance, 0.6, 0.2);
    CHECK(AvsmNear(over.x, 2.0 + 0.02, 1.0e-12));
    const Vector4<double> partial =
        render::HeterogeneousVolumeTranslucentFog(fog, radiance, 0.2, 0.6);
    CHECK(AvsmNear(partial.x, 1.0 + 0.06, 1.0e-12) && AvsmNear(partial.z, 3.0 + 0.18, 1.0e-12) &&
          AvsmNear(partial.w, 0.3, 1.0e-12));
}

} // namespace rocks::test

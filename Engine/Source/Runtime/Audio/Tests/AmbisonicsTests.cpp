#include <Audio/Ambisonics.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// AU10d1 앰비소닉 순수 함수 시험이다(Docs/Design/AudioSystem 3.55.3·3.55.6절): 1차 계수(UE 식 값),
// 회전 행렬(항등·yaw 90°·UE 식 대조), 가상 decode 이득(정면 L = R, 뒤 → BL·BR, 0.707f 접기),
// 인코드 → 회전 없는 decode 왕복의 방향 보존, 장 회전이 decode 회전과 같음, 입력 오류.
using namespace rocks;
namespace ambisonics_tests_file {

using namespace rocks::audio;

namespace {

constexpr float Tolerance = 1.0e-5f;
constexpr float Sqrt3 = 1.7320508075688772f;
constexpr float HalfPi = 1.5707963267948966f;

bool Near(float left, float right, float tolerance = Tolerance) noexcept {
    return math::Abs(left - right) <= tolerance;
}

// 장 a(FOA)를 decode 이득으로 낸 출력 칸 값이다.
float Response(const FoaDecodeMatrix& decode, const float (&field)[FoaChannelCount],
               uint32 output) noexcept {
    float sum = 0.0f;
    for (uint32 channel = 0; channel < FoaChannelCount; ++channel) {
        sum += decode.gains[channel][output] * field[channel];
    }

    return sum;
}

// yaw만 있는 회전이다(UE 왼손 규약 — +yaw는 앞 → 오른쪽).
Quat Yaw(float degrees) noexcept {
    auto made = Quat::TryFromAxisAngle(Vec3(0.0f, 0.0f, 1.0f), math::DegreesToRadians(degrees));
    return made ? made.Value() : Quat::Identity();
}

} // namespace

// UE 1차 계수: 정면은 X = −√3, 왼쪽(UE SH 방위각 +90°)은 Y = −√3, 위는 Z = √3, W는 늘 1.
TEST(Audio_AmbisonicsCoefficients) {
    float front[FoaChannelCount] = {};
    REQUIRE(ComputeFoaCoefficients(0.0f, 0.0f, Span<float>(front, FoaChannelCount)));
    CHECK(Near(front[FoaW], 1.0f));
    CHECK(Near(front[FoaY], 0.0f));
    CHECK(Near(front[FoaZ], 0.0f));
    CHECK(Near(front[FoaX], -Sqrt3));

    float side[FoaChannelCount] = {};
    REQUIRE(ComputeFoaCoefficients(HalfPi, 0.0f, Span<float>(side, FoaChannelCount)));
    CHECK(Near(side[FoaY], -Sqrt3));
    CHECK(Near(side[FoaX], 0.0f, 1.0e-4f));

    float up[FoaChannelCount] = {};
    REQUIRE(ComputeFoaCoefficients(0.0f, HalfPi, Span<float>(up, FoaChannelCount)));
    CHECK(Near(up[FoaZ], Sqrt3));
    CHECK(Near(up[FoaX], 0.0f, 1.0e-4f));
    CHECK(Near(up[FoaW], 1.0f));
}

// 회전 행렬: (0, 0, 0)은 항등, Z 90°는 UE 식(1행 = (0, 0, 0, 1), 3행 = (0, −1, 0, 0)), X 180°는
// Y·Z 부호를 뒤집는다(항등 quaternion의 decode 회전).
TEST(Audio_AmbisonicsRotationMatrix) {
    auto identity = MakeFoaRotationMatrix(0.0f, 0.0f, 0.0f);
    REQUIRE(identity);
    for (uint32 row = 0; row < FoaChannelCount; ++row) {
        for (uint32 column = 0; column < FoaChannelCount; ++column) {
            CHECK(Near(identity.Value().m[row][column], row == column ? 1.0f : 0.0f));
        }
    }

    auto yaw = MakeFoaRotationMatrix(0.0f, 0.0f, 90.0f);
    REQUIRE(yaw);
    CHECK(Near(yaw.Value().m[1][1], 0.0f));
    CHECK(Near(yaw.Value().m[1][3], 1.0f));
    CHECK(Near(yaw.Value().m[3][1], -1.0f));
    CHECK(Near(yaw.Value().m[3][3], 0.0f));
    CHECK(Near(yaw.Value().m[2][2], 1.0f));

    // 일반 각은 SHC 723–748 식과 같다.
    const float x = math::DegreesToRadians(20.0f);
    const float y = math::DegreesToRadians(-35.0f);
    const float z = math::DegreesToRadians(70.0f);
    auto general = MakeFoaRotationMatrix(20.0f, -35.0f, 70.0f);
    REQUIRE(general);
    const FoaMatrix& m = general.Value();
    CHECK(
        Near(m.m[1][1], math::Cos(x) * math::Cos(z) + math::Sin(x) * math::Sin(y) * math::Sin(z)));
    CHECK(Near(m.m[1][2], -math::Sin(x) * math::Cos(y)));
    CHECK(
        Near(m.m[2][3], math::Cos(x) * math::Sin(y) * math::Cos(z) + math::Sin(x) * math::Sin(z)));
    CHECK(Near(m.m[3][2], -math::Sin(y)));
    CHECK(Near(m.m[0][0], 1.0f));
    CHECK(Near(m.m[0][1], 0.0f));

    auto decode = MakeFoaDecodeRotation(Quat::Identity());
    REQUIRE(decode);
    CHECK(Near(decode.Value().m[1][1], -1.0f));
    CHECK(Near(decode.Value().m[2][2], -1.0f));
    CHECK(Near(decode.Value().m[3][3], 1.0f));
}

// 가상 decode 이득(7.1): FC·LFE 칸은 0, FL의 W 이득은 √(1/7) × (1 + 0.707f)(center 접기), 정면 장은
// FL = FR, 뒤 장은 BL·BR이 FL·FR보다 크다.
TEST(Audio_AmbisonicsDecodeGains) {
    FoaDecodeMatrix decode;
    REQUIRE(ComputeFoaDecodeGains(Quat::Identity(), ChannelLayout::Surround71, decode));
    constexpr uint32 FrontLeft = 0;
    constexpr uint32 FrontRight = 1;
    constexpr uint32 Center = 2;
    constexpr uint32 Lfe = 3;
    constexpr uint32 BackLeft = 6;
    constexpr uint32 BackRight = 7;
    for (uint32 channel = 0; channel < FoaChannelCount; ++channel) {
        CHECK(decode.gains[channel][Center] == 0.0f);
        CHECK(decode.gains[channel][Lfe] == 0.0f);
    }

    const float normalization = math::Sqrt(1.0f / 7.0f);
    CHECK(Near(decode.gains[FoaW][FrontLeft], normalization * (1.0f + FoaCenterFoldGain)));
    CHECK(Near(decode.gains[FoaW][BackLeft], normalization * (1.0f + FoaCenterFoldGain)));

    float front[FoaChannelCount] = {};
    REQUIRE(ComputeFoaEncodeGains(0.0f, 0.0f, Span<float>(front, FoaChannelCount)));
    CHECK(Near(Response(decode, front, FrontLeft), Response(decode, front, FrontRight)));
    CHECK(Response(decode, front, FrontLeft) > Response(decode, front, BackLeft));

    float back[FoaChannelCount] = {};
    REQUIRE(ComputeFoaEncodeGains(180.0f, 0.0f, Span<float>(back, FoaChannelCount)));
    CHECK(Near(Response(decode, back, BackLeft), Response(decode, back, BackRight)));
    CHECK(Response(decode, back, BackLeft) > Response(decode, back, FrontLeft));

    // stereo 접기: 정면은 L = R.
    FoaDecodeMatrix stereo;
    REQUIRE(ComputeFoaDecodeGains(Quat::Identity(), ChannelLayout::Stereo, stereo));
    CHECK(Near(Response(stereo, front, 0), Response(stereo, front, 1)));
}

// 인코드 → 회전 없는 decode 왕복: 7.1 스피커 방위의 원천은 같은 쪽(좌·우)과 같은 앞·뒤 칸 합이
// 크고, 앞·뒤 방위(330°·30°·210°·150°)는 그 칸이 가장 크다(측면은 back center를 BL·BR에 접어 SL·SR
// 보다 BL·BR이 클 수 있다 — UE decode와 같다). stereo 출력에서 왼쪽(270°) 원천은 L > R, 오른쪽(90°)
// 원천은 R > L이다.
TEST(Audio_AmbisonicsEncodeDecodeRoundTrip) {
    FoaDecodeMatrix decode;
    REQUIRE(ComputeFoaDecodeGains(Quat::Identity(), ChannelLayout::Surround71, decode));
    struct Speaker {
        float azimuth;
        uint32 output;
        bool leftSide;
        // 앞(1)·뒤(−1)·측면(0)이다.
        int32 frontBack;
    };

    // 7.1 칸: FL 0, FR 1, SL 4, SR 5, BL 6, BR 7.
    const Speaker speakers[] = {{330.0f, 0, true, 1},  {30.0f, 1, false, 1},
                                {250.0f, 4, true, 0},  {110.0f, 5, false, 0},
                                {210.0f, 6, true, -1}, {150.0f, 7, false, -1}};
    for (const Speaker& speaker : speakers) {
        float field[FoaChannelCount] = {};
        REQUIRE(ComputeFoaEncodeGains(speaker.azimuth, 0.0f, Span<float>(field, FoaChannelCount)));
        const float leftSum =
            Response(decode, field, 0) + Response(decode, field, 4) + Response(decode, field, 6);
        const float rightSum =
            Response(decode, field, 1) + Response(decode, field, 5) + Response(decode, field, 7);
        CHECK(speaker.leftSide ? leftSum > rightSum : rightSum > leftSum);
        const float front = Response(decode, field, 0) + Response(decode, field, 1);
        const float back = Response(decode, field, 6) + Response(decode, field, 7);
        if (speaker.frontBack != 0) {
            CHECK(speaker.frontBack > 0 ? front > back : back > front);
            uint32 loudest = 0;
            for (uint32 output = 1; output < 8; ++output) {
                if (Response(decode, field, output) > Response(decode, field, loudest)) {
                    loudest = output;
                }
            }

            CHECK(loudest == speaker.output);
        }
    }

    FoaDecodeMatrix stereo;
    REQUIRE(ComputeFoaDecodeGains(Quat::Identity(), ChannelLayout::Stereo, stereo));
    float left[FoaChannelCount] = {};
    float right[FoaChannelCount] = {};
    REQUIRE(ComputeFoaEncodeGains(270.0f, 0.0f, Span<float>(left, FoaChannelCount)));
    REQUIRE(ComputeFoaEncodeGains(90.0f, 0.0f, Span<float>(right, FoaChannelCount)));
    CHECK(Response(stereo, left, 0) > Response(stereo, left, 1));
    CHECK(Response(stereo, right, 1) > Response(stereo, right, 0));

    // 인코드 이득은 W = 0.5(UE √(1/4)), 위 원천은 Z = 0.5 × √3.
    float up[FoaChannelCount] = {};
    REQUIRE(ComputeFoaEncodeGains(0.0f, 90.0f, Span<float>(up, FoaChannelCount)));
    CHECK(Near(up[FoaW], FoaEncodeGain));
    CHECK(Near(up[FoaZ], FoaEncodeGain * Sqrt3));
}

// 장 회전: 회전 q의 원천을 장으로 옮겨 회전 없이 decode하면 q로 decode한 것과 같다. 항등은 항등
// 행렬이고, yaw ±90°는 정면 원천을 서로 반대쪽으로 옮긴다.
TEST(Audio_AmbisonicsFieldRotation) {
    auto identity = MakeFoaFieldRotation(Quat::Identity());
    REQUIRE(identity);
    for (uint32 row = 0; row < FoaChannelCount; ++row) {
        for (uint32 column = 0; column < FoaChannelCount; ++column) {
            CHECK(Near(identity.Value().m[row][column], row == column ? 1.0f : 0.0f, 1.0e-4f));
        }
    }

    auto turned = Quat::TryFromAxisAngle(Vec3(0.3f, -0.5f, 0.8f), 1.1f);
    REQUIRE(turned);
    auto field = MakeFoaFieldRotation(turned.Value());
    REQUIRE(field);
    FoaDecodeMatrix plain;
    FoaDecodeMatrix rotated;
    REQUIRE(ComputeFoaDecodeGains(Quat::Identity(), ChannelLayout::Surround51, plain));
    REQUIRE(ComputeFoaDecodeGains(turned.Value(), ChannelLayout::Surround51, rotated));
    for (uint32 source = 0; source < FoaChannelCount; ++source) {
        for (uint32 output = 0; output < 6; ++output) {
            float sum = 0.0f;
            for (uint32 channel = 0; channel < FoaChannelCount; ++channel) {
                sum += plain.gains[channel][output] * field.Value().m[channel][source];
            }

            CHECK(Near(sum, rotated.gains[source][output], 1.0e-4f));
        }
    }

    FoaDecodeMatrix right;
    FoaDecodeMatrix left;
    REQUIRE(ComputeFoaDecodeGains(Yaw(90.0f), ChannelLayout::Stereo, right));
    REQUIRE(ComputeFoaDecodeGains(Yaw(-90.0f), ChannelLayout::Stereo, left));
    float front[FoaChannelCount] = {};
    REQUIRE(ComputeFoaEncodeGains(0.0f, 0.0f, Span<float>(front, FoaChannelCount)));
    const float rightBalance = Response(right, front, 1) - Response(right, front, 0);
    const float leftBalance = Response(left, front, 1) - Response(left, front, 0);
    CHECK(math::Abs(rightBalance) > 0.05f);
    CHECK(rightBalance * leftBalance < 0.0f);
}

// 입력 오류: 영 quaternion·비유한 각·작은 out은 InvalidArgument다.
TEST(Audio_AmbisonicsInvalidInputs) {
    FoaDecodeMatrix decode;
    CHECK(ComputeFoaDecodeGains(Quat(0.0f, 0.0f, 0.0f, 0.0f), ChannelLayout::Stereo, decode)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(!MakeFoaFieldRotation(Quat(0.0f, 0.0f, 0.0f, 0.0f)));
    CHECK(!MakeFoaRotationMatrix(platform::PlatformMath::Infinity<float>(), 0.0f, 0.0f));
    float small[2] = {};
    CHECK(ComputeFoaEncodeGains(0.0f, 0.0f, Span<float>(small, 2)).Error() ==
          ErrorCode::InvalidArgument);
    float out[FoaChannelCount] = {};
    CHECK(!ComputeFoaCoefficients(platform::PlatformMath::QuietNaN<float>(), 0.0f,
                                  Span<float>(out, FoaChannelCount)));
}

} // namespace ambisonics_tests_file

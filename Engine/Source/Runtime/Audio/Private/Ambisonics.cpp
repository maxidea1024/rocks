#include <Audio/Ambisonics.h>

#include <Audio/ChannelMap.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Platform/PlatformMath.h>

namespace rocks::audio {

namespace {

// 1차 계수 크기(N3D √3)다.
constexpr float FoaFirstOrderScale = 1.7320508075688772f;

// 가상 스피커 이득 정규화의 수평 스피커 수(LFE를 뺀 7 — UE √(1/7))다.
constexpr float FoaVirtualSpeakerCount = 7.0f;

// UE decode 회전이 roll에 더하는 각(도)이다(SFR FoaRotationInPlace −X + 180).
constexpr float FoaDecodeRollOffsetDegrees = 180.0f;

// 가상 7.1 스피커 수와 방위각(도 — Rocks 7.1 칸 순서 FL·FR·FC·LFE·SL·SR·BL·BR, UE
// VirtualSpeakerLocationsHorzOnly를 위치로 옮긴 것)이다. LFE 칸은 쓰지 않는다.
constexpr uint32 FoaVirtualSpeakers = 8;
constexpr float FoaVirtualAzimuths[FoaVirtualSpeakers] = {330.0f, 30.0f,  0.0f,   0.0f,
                                                          250.0f, 110.0f, 210.0f, 150.0f};
constexpr uint32 FoaVirtualFrontLeft = 0;
constexpr uint32 FoaVirtualFrontRight = 1;
constexpr uint32 FoaVirtualFrontCenter = 2;
constexpr uint32 FoaVirtualLowFrequency = 3;
constexpr uint32 FoaVirtualBackLeft = 6;
constexpr uint32 FoaVirtualBackRight = 7;

// back center(UE 가상 스피커 BC)의 방위각이다.
constexpr float FoaVirtualBackCenterAzimuth = 180.0f;

bool IsUsableFoaRotation(const Quat& rotation, Quat& unit) noexcept {
    auto normalized = rotation.TryNormalize();
    if (!normalized) {
        return false;
    }

    unit = normalized.Value();
    return true;
}

// 수평 스피커 하나의 1차 계수다(UE는 스피커 방위각을 그대로 SH 방위각에 넣는다).
void FoaSpeakerCoefficients(float azimuthDegrees, float out[FoaChannelCount]) noexcept {
    const bool computed = ComputeFoaCoefficients(math::DegreesToRadians(azimuthDegrees), 0.0f,
                                                 Span<float>(out, FoaChannelCount))
                              .IsOk();
    (void)computed;
}

} // namespace

Result<void> ComputeFoaCoefficients(float azimuthRadians, float elevationRadians,
                                    Span<float> out) noexcept {
    if (out.Size() < FoaChannelCount || !math::IsFinite(azimuthRadians) ||
        !math::IsFinite(elevationRadians)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const float cosElevation = platform::PlatformMath::Cos(elevationRadians);
    const float sinElevation = platform::PlatformMath::Sin(elevationRadians);
    const float cosAzimuth = platform::PlatformMath::Cos(azimuthRadians);
    const float sinAzimuth = platform::PlatformMath::Sin(azimuthRadians);
    out[FoaW] = 1.0f;
    out[FoaY] = -FoaFirstOrderScale * cosElevation * sinAzimuth;
    out[FoaZ] = FoaFirstOrderScale * sinElevation;
    out[FoaX] = -FoaFirstOrderScale * cosElevation * cosAzimuth;
    return Result<void>::Success();
}

Result<FoaMatrix> MakeFoaRotationMatrix(float xDegrees, float yDegrees, float zDegrees) noexcept {
    if (!math::IsFinite(xDegrees) || !math::IsFinite(yDegrees) || !math::IsFinite(zDegrees)) {
        return Result<FoaMatrix>::Failure(ErrorCode::InvalidArgument);
    }

    const float x = math::DegreesToRadians(xDegrees);
    const float y = math::DegreesToRadians(yDegrees);
    const float z = math::DegreesToRadians(zDegrees);
    const float sinX = platform::PlatformMath::Sin(x);
    const float sinY = platform::PlatformMath::Sin(y);
    const float sinZ = platform::PlatformMath::Sin(z);
    const float cosX = platform::PlatformMath::Cos(x);
    const float cosY = platform::PlatformMath::Cos(y);
    const float cosZ = platform::PlatformMath::Cos(z);
    FoaMatrix matrix;
    matrix.m[FoaW][FoaW] = 1.0f;
    matrix.m[1][1] = cosX * cosZ + sinX * sinY * sinZ;
    matrix.m[1][2] = -sinX * cosY;
    matrix.m[1][3] = cosX * sinZ - sinX * sinY * cosZ;
    matrix.m[2][1] = sinX * cosZ - cosX * sinY * sinZ;
    matrix.m[2][2] = cosX * cosY;
    matrix.m[2][3] = cosX * sinY * cosZ + sinX * sinZ;
    matrix.m[3][1] = -cosY * sinZ;
    matrix.m[3][2] = -sinY;
    matrix.m[3][3] = cosY * cosZ;
    return Result<FoaMatrix>::Success(matrix);
}

Result<FoaMatrix> MakeFoaDecodeRotation(const Quat& rotation) noexcept {
    Quat unit;
    if (!IsUsableFoaRotation(rotation, unit)) {
        return Result<FoaMatrix>::Failure(ErrorCode::InvalidArgument);
    }

    // UE FQuat::Euler() = (roll, pitch, yaw)다.
    auto euler = Rotator<float>::TryFromQuaternion(unit);
    if (!euler) {
        return Result<FoaMatrix>::Failure(ErrorCode::InvalidArgument);
    }

    return MakeFoaRotationMatrix(-euler.Value().roll + FoaDecodeRollOffsetDegrees,
                                 -euler.Value().pitch, euler.Value().yaw);
}

Result<void> ComputeFoaDecodeGains(const Quat& rotation, ChannelLayout layout,
                                   FoaDecodeMatrix& out) noexcept {
    auto turned = MakeFoaDecodeRotation(rotation);
    if (!turned) {
        return Result<void>::Failure(turned.Error());
    }

    // 가상 7.1 이득 [스피커][FOA]를 만들고 center·back center를 접는다(UE 생성자).
    const float normalization = platform::PlatformMath::Sqrt(1.0f / FoaVirtualSpeakerCount);
    float speakers[FoaVirtualSpeakers][FoaChannelCount] = {};
    for (uint32 speaker = 0; speaker < FoaVirtualSpeakers; ++speaker) {
        if (speaker == FoaVirtualLowFrequency) {
            continue;
        }

        FoaSpeakerCoefficients(FoaVirtualAzimuths[speaker], speakers[speaker]);
        for (uint32 channel = 0; channel < FoaChannelCount; ++channel) {
            speakers[speaker][channel] *= normalization;
        }
    }

    float backCenter[FoaChannelCount] = {};
    FoaSpeakerCoefficients(FoaVirtualBackCenterAzimuth, backCenter);
    for (uint32 channel = 0; channel < FoaChannelCount; ++channel) {
        const float center = speakers[FoaVirtualFrontCenter][channel];
        const float back = backCenter[channel] * normalization;
        speakers[FoaVirtualFrontLeft][channel] += FoaCenterFoldGain * center;
        speakers[FoaVirtualFrontRight][channel] += FoaCenterFoldGain * center;
        speakers[FoaVirtualBackLeft][channel] += FoaCenterFoldGain * back;
        speakers[FoaVirtualBackRight][channel] += FoaCenterFoldGain * back;
        speakers[FoaVirtualFrontCenter][channel] = 0.0f;
    }

    // 회전: 스피커마다 g' = M·g(UE FoaRotationInPlace는 이득 4개 묶음을 frame처럼 돌린다).
    const FoaMatrix& matrix = turned.Value();
    float rotated[FoaVirtualSpeakers][FoaChannelCount] = {};
    for (uint32 speaker = 0; speaker < FoaVirtualSpeakers; ++speaker) {
        for (uint32 row = 0; row < FoaChannelCount; ++row) {
            float sum = 0.0f;
            for (uint32 column = 0; column < FoaChannelCount; ++column) {
                sum += matrix.m[row][column] * speakers[speaker][column];
            }

            rotated[speaker][row] = sum;
        }
    }

    // 7.1 → layout(2D 채널 맵 — 7.1이면 그대로).
    ChannelMapMatrix map;
    if (auto made = Make2DChannelMap(FoaVirtualSpeakers, layout, false, map); !made) {
        return made;
    }

    out = FoaDecodeMatrix{};
    const uint32 outputs = ChannelCount(layout);
    for (uint32 channel = 0; channel < FoaChannelCount; ++channel) {
        for (uint32 output = 0; output < outputs; ++output) {
            float sum = 0.0f;
            for (uint32 speaker = 0; speaker < FoaVirtualSpeakers; ++speaker) {
                sum += map.gains[speaker][output] * rotated[speaker][channel];
            }

            out.gains[channel][output] = sum;
        }
    }

    return Result<void>::Success();
}

Result<void> ComputeFoaEncodeGains(float azimuthDegrees, float elevationDegrees,
                                   Span<float> out) noexcept {
    if (out.Size() < FoaChannelCount || !math::IsFinite(azimuthDegrees) ||
        !math::IsFinite(elevationDegrees)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 회전 없는 decode(항등의 X 180° 행렬이 Y·Z 부호를 뒤집는다)가 같은 방위의 가상 스피커에서
    // 가장 크도록 −방위각을 넣는다.
    const bool computed = ComputeFoaCoefficients(math::DegreesToRadians(-azimuthDegrees),
                                                 math::DegreesToRadians(elevationDegrees), out)
                              .IsOk();
    (void)computed;
    for (uint32 channel = 0; channel < FoaChannelCount; ++channel) {
        out[channel] *= FoaEncodeGain;
    }

    return Result<void>::Success();
}

Result<FoaMatrix> MakeFoaFieldRotation(const Quat& rotation) noexcept {
    auto source = MakeFoaDecodeRotation(rotation);
    if (!source) {
        return source;
    }

    auto identity = MakeFoaDecodeRotation(Quat::Identity());
    if (!identity) {
        return identity;
    }

    // T = D(I)·D(q)ᵀ.
    FoaMatrix field;
    for (uint32 row = 0; row < FoaChannelCount; ++row) {
        for (uint32 column = 0; column < FoaChannelCount; ++column) {
            float sum = 0.0f;
            for (uint32 inner = 0; inner < FoaChannelCount; ++inner) {
                sum += identity.Value().m[row][inner] * source.Value().m[column][inner];
            }

            field.m[row][column] = sum;
        }
    }

    return Result<FoaMatrix>::Success(field);
}

} // namespace rocks::audio

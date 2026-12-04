#pragma once

#include <Audio/AudioFormat.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Result.h>

// 1차 앰비소닉(FOA) 순수 함수다(Docs/Design/AudioSystem 3.55.3절 — UE SphericalHarmonicCalculator·
// FSoundFieldDecoder 대응). 채널 순서는 ACN(W·Y·Z·X)이고 계수는 UE와 같은 N3D 크기·Y·X 부호
// 반전이다. decode(가상 7.1 → 출력 레이아웃)와 회전은 UE 식 그대로이고, 점 원천 인코드는 자체
// 정의다(인코드 → 회전 없는 decode의 왕복이 방위를 보존한다 — 07장).
//
// 회전 없는 decode는 항등 quaternion의 decode다(UE는 항등에도 X 축 180° 행렬을 건다 — 그 결과가
// "회전 없음"이다). 앰비소닉 버스의 장은 이 decode로 내는 청자 기준 장이다.
//
// 사용 예:
//   FoaDecodeMatrix decode;
//   (void)ComputeFoaDecodeGains(Quat::Identity(), ChannelLayout::Stereo, decode);
//   float encode[FoaChannelCount];
//   (void)ComputeFoaEncodeGains(90.0f, 0.0f, Span<float>(encode, FoaChannelCount)); // 오른쪽
namespace rocks::audio {

// FOA 채널 수와 ACN 채널 색인이다.
inline constexpr uint32 FoaChannelCount = 4;
inline constexpr uint32 FoaW = 0;
inline constexpr uint32 FoaY = 1;
inline constexpr uint32 FoaZ = 2;
inline constexpr uint32 FoaX = 3;

// 점 원천 인코드 이득이다(UE FSoundFieldEncoder √(1/4)).
inline constexpr float FoaEncodeGain = 0.5f;

// 가상 7.1 decode에서 center·back center를 L·R에 접는 이득이다(UE Sqrt2Over2Vec 리터럴 0.707f —
// √2/2가 아니다).
inline constexpr float FoaCenterFoldGain = 0.707f;

// FOA 4 × 4 행렬이다(m[행][열] — UE FMatrix.M과 같은 배치). 벡터 a에 대해 (M·a)[i] = Σ
// m[i][j]·a[j].
struct FoaMatrix {
    float m[FoaChannelCount][FoaChannelCount] = {};
};

// [FOA 채널][출력 칸] decode 이득이다(쓰지 않는 칸은 0).
struct FoaDecodeMatrix {
    float gains[FoaChannelCount][MaxOutputChannels] = {};
};

// UE 1차 구면 조화 계수(SHC 78–91)를 out에 쓴다: W = 1, Y = −√3·cos(el)·sin(az), Z = √3·sin(el),
// X = −√3·cos(el)·cos(az). 각은 라디안이고 UE 함수와 같은 뜻으로 받는다(방위각 방향 해석은 호출자
// 몫). out 크기가 FoaChannelCount보다 작거나 각이 유한하지 않으면 InvalidArgument.
ROCKS_AUDIO_API Result<void> ComputeFoaCoefficients(float azimuthRadians, float elevationRadians,
                                                    Span<float> out) noexcept;

// UE GenerateFirstOrderRotationMatrixGivenDegrees(SHC 723–748)와 같은 행렬이다(오일러 X·Y·Z 도).
// 0행·0열은 W 항등이다. 각이 유한하지 않으면 InvalidArgument.
ROCKS_AUDIO_API Result<FoaMatrix> MakeFoaRotationMatrix(float xDegrees, float yDegrees,
                                                        float zDegrees) noexcept;

// decode 회전 행렬이다(UE FoaRotationInPlace — rotation의 오일러(roll, pitch, yaw)로 (−roll + 180,
// −pitch, yaw) 행렬, SFR 546–571). decode 이득 g를 M·g로 돌린다. rotation을 정규화할 수 없으면
// InvalidArgument.
ROCKS_AUDIO_API Result<FoaMatrix> MakeFoaDecodeRotation(const Quat& rotation) noexcept;

// rotation으로 돌린 가상 7.1 decode를 layout으로 접은 이득이다(UE DecodeAudioToSevenOneAndDownmix
// ToDevice — 가상 스피커 FL 330°·FR 30°·C 0°·BL 210°·BR 150°·SL 250°·SR 110°·BC 180°, 1차 계수
// × √(1/7), C·BC는 FoaCenterFoldGain배로 L·R에 접고 0, LFE 0. 7.1 → layout은 2D 채널 맵).
// 출력 칸 o = Σ_j out.gains[j][o]·a[j]다. rotation을 정규화할 수 없으면 InvalidArgument.
ROCKS_AUDIO_API Result<void> ComputeFoaDecodeGains(const Quat& rotation, ChannelLayout layout,
                                                   FoaDecodeMatrix& out) noexcept;

// 점 원천 하나의 인코드 이득(FoaEncodeGain 포함)을 out에 쓴다. azimuthDegrees는 패너와 같은 청자
// 기준 방위각(앞 0°, 오른쪽 90°, 시계 방향), elevationDegrees는 위가 +다. 이 이득으로 만든 장을
// 회전 없이 decode하면 그 방위의 가상 스피커가 가장 크다(3.55.3절 자체 정의 — UE SH 함수에 −방위각
// 을 넣은 것). out 크기가 모자라거나 각이 유한하지 않으면 InvalidArgument.
ROCKS_AUDIO_API Result<void> ComputeFoaEncodeGains(float azimuthDegrees, float elevationDegrees,
                                                   Span<float> out) noexcept;

// 앰비소닉 원천(decode 회전 rotation)을 청자 기준 장으로 옮기는 행렬이다: 장 f = T·a를 회전 없이
// decode한 결과가 a를 rotation으로 decode한 결과와 같다(T = D(I)·D(q)ᵀ, D = MakeFoaDecodeRotation).
// rotation을 정규화할 수 없으면 InvalidArgument.
ROCKS_AUDIO_API Result<FoaMatrix> MakeFoaFieldRotation(const Quat& rotation) noexcept;

} // namespace rocks::audio

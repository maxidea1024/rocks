#pragma once

#include <Base/Types.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <NetBase/NetBitReader.h>
#include <NetBase/NetBitWriter.h>

// 복제 값의 양자화다(Docs/Design/GameNetworking 6.3절). 값을 정수로 바꾸는 함수(Quantize…)와
// 되돌리는 함수(Dequantize…), 그 정수를 싣고 읽는 함수(Write…·Read…)로 나뉜다. 변경 비교는 정수끼리
// 한다.
//
// 정수 격자는 0과 축 방향을 정확히 담는다. 그래서 항등 회전, 멈춘 속도, 축을 향한 방향은 왕복해도
// 그대로다.
//
// Quantize…는 담을 수 없는 값(범위 밖, 유한하지 않은 값)을 가장 가까운 값으로 자르고 clamped를
// 참으로 만든다. clamped는 참으로만 바꾸므로 여러 값에 이어 쓸 수 있다. Read…는 상대가 보낸 bit를
// 읽으므로 격자 밖 bit 패턴이면 reader를 실패로 만들고 0을 돌려준다.
//
// 되돌린 값을 다시 양자화하면 같은 정수다. 그래서 멈춘 값은 바뀐 것으로 잡히지 않는다.
//
// 사용 예:
//   bool clamped = false;
//   const NetSteps3 steps = QuantizeVector(position, 1.0, clamped);
//   WriteSteps(writer, steps);
//   ...
//   const Vec3d received = DequantizeVector(ReadSteps(reader), 1.0);
//   if (reader.HasFailed()) { return ReportViolation(); }
namespace rocks::net {

// 고정 소수 범위의 최대 칸 수다(32 bit).
inline constexpr uint64 NetMaxFixedSteps = 0xFFFF'FFFF;

// 격자 단위 정수 하나의 최대 절댓값이다. double이 정확히 담는 정수의 끝이다.
inline constexpr int64 NetMaxStep = int64{1} << 53;

// 회전 성분과 방향 성분에 쓸 수 있는 bit 수다.
inline constexpr uint32 NetMinComponentBits = 4;
inline constexpr uint32 NetMaxComponentBits = 20;
inline constexpr uint32 NetDefaultRotationBits = 10;
inline constexpr uint32 NetDefaultDirectionBits = 12;

// [minimum, maximum]을 precision 간격으로 나눈 범위다(NetRange + NetPrecision).
struct NetFixedRange {
    double minimum = 0.0;
    double maximum = 0.0;
    double precision = 0.0;

    // 두 끝이 유한하고 minimum < maximum이며 precision이 양수이고 칸 수가 NetMaxFixedSteps
    // 이하인지다. 아래 함수는 이 조건을 전제한다.
    ROCKS_NETREPLICATION_API bool IsValid() const noexcept;

    // 가장 큰 격자 번호다(칸 수). 범위가 precision으로 나누어떨어지지 않으면 마지막 칸이 짧다.
    // 0.3 같은 단위의 표현 오차는 칸 수를 늘리지 않는다.
    ROCKS_NETREPLICATION_API uint64 LastStep() const noexcept;
};

ROCKS_NETREPLICATION_API uint64 QuantizeFixed(double value, const NetFixedRange& range,
                                              bool& clamped) noexcept;
ROCKS_NETREPLICATION_API double DequantizeFixed(uint64 step, const NetFixedRange& range) noexcept;

// 범위가 없는 실수를 precision 간격의 정수로 바꾼다. precision은 양수여야 한다.
ROCKS_NETREPLICATION_API int64 QuantizeStep(double value, double precision, bool& clamped) noexcept;

inline double DequantizeStep(int64 step, double precision) noexcept {
    return static_cast<double>(step) * precision;
}

struct NetSteps3 {
    int64 x = 0;
    int64 y = 0;
    int64 z = 0;

    friend constexpr bool operator==(const NetSteps3&, const NetSteps3&) noexcept = default;
};

ROCKS_NETREPLICATION_API NetSteps3 QuantizeVector(const Vec3d& value, double precision,
                                                  bool& clamped) noexcept;
ROCKS_NETREPLICATION_API Vec3d DequantizeVector(const NetSteps3& steps, double precision) noexcept;
ROCKS_NETREPLICATION_API void WriteSteps(NetBitWriter& writer, const NetSteps3& steps) noexcept;
ROCKS_NETREPLICATION_API NetSteps3 ReadSteps(NetBitReader& reader) noexcept;

// 단위 방향을 정팔면체에 편 두 좌표다(octahedral). 좌표마다 bitCount bit이고 하위가 u다. 값은
// 길이와 무관하게 방향만 담는다. 0 벡터는 방향이 없으므로 +X로 바꾸고 clamped다.
ROCKS_NETREPLICATION_API uint64 QuantizeDirection(const Vec3d& value, uint32 bitCount,
                                                  bool& clamped) noexcept;
ROCKS_NETREPLICATION_API Vec3d DequantizeDirection(uint64 packed, uint32 bitCount) noexcept;
ROCKS_NETREPLICATION_API void WriteDirection(NetBitWriter& writer, uint64 packed,
                                             uint32 bitCount) noexcept;
ROCKS_NETREPLICATION_API uint64 ReadDirection(NetBitReader& reader, uint32 bitCount) noexcept;

// 회전을 가장 큰 성분의 번호(2 bit)와 나머지 세 성분으로 줄인 값이다(smallest-three). q와 -q는 같은
// 값이 된다. 단위가 아니면 정규화하고, 정규화할 수 없으면 항등 회전으로 바꾸고 clamped다. single은
// 되돌린 값을 float로 담는지다(같은 정수로 돌아오게 하는 데 쓴다).
ROCKS_NETREPLICATION_API uint64 QuantizeRotation(const Quaternion<double>& value, uint32 bitCount,
                                                 bool single, bool& clamped) noexcept;
ROCKS_NETREPLICATION_API Quaternion<double> DequantizeRotation(uint64 packed,
                                                               uint32 bitCount) noexcept;
// 수직축(Z)으로만 도는 회전은 bitCount + 2 bit, 나머지는 3 * bitCount + 3 bit다. 짧게 실을 수 있는
// 값이 길게 오면 읽기가 실패한다.
ROCKS_NETREPLICATION_API void WriteRotation(NetBitWriter& writer, uint64 packed,
                                            uint32 bitCount) noexcept;
ROCKS_NETREPLICATION_API uint64 ReadRotation(NetBitReader& reader, uint32 bitCount,
                                             bool single) noexcept;

} // namespace rocks::net

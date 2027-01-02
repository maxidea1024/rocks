#pragma once

#include <Plume/PlumePortCookCheckFunction.h>

namespace rocks {

// 채널 쓰기·읽기 포트의 쿠킹 검사 종류 번호다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.9절 — 쿠킹 진단 PlumePortCookWarning의 setting).
namespace channel_port_check {

inline constexpr uint32 NoChannel = 1;
inline constexpr uint32 NotChannel = 2;
inline constexpr uint32 MissingVariables = 3;
inline constexpr uint32 PreviousFrameNotKept = 4;
inline constexpr uint32 DynamicAllocation = 5;
inline constexpr uint32 ZeroAllocation = 6;
inline constexpr uint32 NotPublished = 7;
inline constexpr uint32 EnforcedReadWrite = 8;
inline constexpr uint32 LocalSpacePosition = 9;
inline constexpr uint32 InvalidChannel = 10;

} // namespace channel_port_check

// 채널 쓰기·읽기 포트 서술의 cookCheck다(PUD600). 포트 객체 class로 쓰기·읽기를 가른다.
Result<void> ChannelPortCookCheck(const PlumePortCookCheckContext& context,
                                  Array<PlumePortCookWarning>& out) noexcept;

} // namespace rocks

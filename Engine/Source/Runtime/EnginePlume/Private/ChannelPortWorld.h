#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <EnginePlume/PlumeChannelPortTarget.h>
#include <Object/AssetId.h>
#include <Plume/PlumeChannelWritePhase.h>

namespace rocks {

class PlumeChannelSubsystem;
class PlumeSystemInstance;

// 효과 채널 포트가 같이 쓰는 World 쪽 도구다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.4·12.15.8절).

// 포트가 채널을 찾을 문맥이다. ownerOnly면 owner(효과 컴포넌트)만 채운 문맥이다(읽기 포트
// autoLinkToSpawningChannel).
struct ChannelPortLookup {
    AssetId channel{};
    Vec3d location;
    bool overrideLocation = false;
    bool ownerOnly = false;
    // 참이면 Game·Tryout·미리보기 World에서만 찾는다(읽기 포트 — PUD595).
    bool tickingWorldsOnly = false;
};

// instance가 도는 World의 채널 subsystem이다(효과가 World 밖이거나 없으면 null).
PlumeChannelSubsystem* ChannelPortSubsystem(const PlumeSystemInstance& instance,
                                            bool tickingWorldsOnly) noexcept;

// 채널 자료 자리를 찾는다(PlumeChannelSubsystem::FindForPort — Warning은 찾기가 낸다). 오류: 빈
// 채널 InvalidArgument, subsystem 없음 NotFound, 그 밖에는 FindForPort의 오류.
Result<PlumeChannelPortTarget> ChannelPortFind(const PlumeSystemInstance& instance,
                                               const ChannelPortLookup& lookup) noexcept;

// target이 아직 살아 있는가(처리기가 다시 만들어지지 않았다).
bool ChannelPortAlive(const PlumeSystemInstance& instance, const PlumeChannelPortTarget& target,
                      bool tickingWorldsOnly) noexcept;

// 효과 좌표의 World 원점이다(인스턴스 LWC tile × 크기).
Vec3d ChannelPortOrigin(const PlumeSystemInstance& instance) noexcept;

// 강제 채널 읽기의 첫 Plume phase다(finalWritePhase 다음 — 12.15.8절). PreRender면 PreRender다
// (쿠킹 Error인 설정).
uint32 ChannelReadFirstPhase(PlumeChannelWritePhase finalPhase) noexcept;

// 강제 채널 쓰기의 마지막 Plume phase다(finalWritePhase와 같거나 앞선 가장 늦은 phase).
uint32 ChannelWriteLastPhase(PlumeChannelWritePhase finalPhase) noexcept;

} // namespace rocks

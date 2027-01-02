#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeChannelHandlerKind.h>
#include <Plume/PlumeChannelVariable.h>
#include <Plume/PlumeChannelWritePhase.h>

namespace rocks {

// 효과 채널 자산이다(Docs/Design/Plume/12-GameplayIntegration.ko.md 12.4절, 세부는
// 12-GameplayIntegration/12.14-Pu11b1ChannelCore.ko.md 12.14.4절 — UE UNiagaraDataChannel). 게임
// 코드·Sparks·효과가 이름 있는 채널에 원소를 쓰고, 게임 코드와 효과가 읽는다. 변수 목록이 원소
// 하나의 모양이다. 가시성(Game·CPU·GPU)은 쓰기마다 정한다(채널 단위 기본값과 원소 수 상한은 UE에
// 없어 두지 않는다 — PUD522).
//
// 사용 예(자산을 만드는 도구·시험):
//   channel.variables.PushBack({Name("Position"), Name("position")});
//   channel.handler = PlumeChannelHandlerKind::Global;
//
// 스레드: 자산 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(ScriptType)
class ROCKS_PLUME_API PlumeChannel final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeChannel(Allocator& allocator) noexcept : variables(allocator) {
    }

    // 원소 하나의 변수 목록이다(이름은 ASCII 대소문자를 무시해 서로 달라야 한다).
    ROCKS_PROPERTY() Array<PlumeChannelVariable> variables;
    // 처리기 종류다(PUD569 — UE instanced 채널 subclass 자리).
    ROCKS_PROPERTY() PlumeChannelHandlerKind handler = PlumeChannelHandlerKind::Global;
    // 이전 프레임 자료를 남긴다(UE bKeepPreviousFrameData 기본 참). 거짓이면 이전 프레임 읽기는
    // Unsupported다(PUD579).
    ROCKS_PROPERTY() bool keepPreviousFrameData = true;
    // 참이면 finalWritePhase보다 늦은 쓰기에 Warning을 낸다(UE bEnforceTickGroupReadWriteOrder 기본
    // 거짓 — PUD576). 효과 읽기 포트의 현재 프레임 읽기 gate도 이 값을 쓴다(PU11c1).
    ROCKS_PROPERTY() bool enforceTickGroupReadWriteOrder = false;
    // 마지막 쓰기 단계다(UE FinalWriteTickGroup 기본 TG_EndPhysics → Physics — PUD523).
    ROCKS_PROPERTY() PlumeChannelWritePhase finalWritePhase = PlumeChannelWritePhase::Physics;
};

} // namespace rocks

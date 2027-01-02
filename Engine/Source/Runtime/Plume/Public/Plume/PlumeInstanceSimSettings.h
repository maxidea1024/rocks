#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>
#include <Object/AssetId.h>
#include <Plume/PlumeSimUserParameter.h>

namespace rocks {

class IPlumeInstanceOwner;
class PlumeCollectionStore;
class PlumePortRuntime;

// 시스템 인스턴스 하나의 실행 설정이다(Docs/Design/Plume/08-Simulation/
// 08.16-Pu5bSimulationCore.ko.md 8.16.4·8.16.6절, 08.20-Pu5fTimeAndDeterminism.ko.md 8.20.3절).
// - randomSeedOffset: 시드 offset(UE RandomSeedOffset — 컴포넌트 randomSeedOffset, 12장).
//   Engine.System.RandomSeed와 이미터 시드에 더한다(int32 wrap).
// - warmupTickCount·warmupTickDelta: warmup override(UE SetWarmupSettings). 수가 −1이면 시스템 값을
//   쓴다. 수는 −1 이상, 간격은 유한이어야 한다(아니면 AddInstance가 InvalidArgument).
// - transform·userValues: AddInstance가 활성 전에 두는 처음 변환과 User 값(PUD153 — UE Init이
//   컴포넌트 값을 묶은 뒤 Reset(ReInit)하는 것과 같다. 첫 warmup이 이 값으로 돈다). transform은
//   유한해야 하고, userValues의 이름은 시스템 User 선언에 있고 형식·크기가 같아야 한다(아니면
//   InvalidArgument). position User 값은 Vec3d byte다. Object 타입 값은 object 칸이고 값 byte가
//   있으면 InvalidArgument다. DataPort 처음 값은 PU15 전까지 InvalidArgument다(PU7d3a — 10.17.4절).
// - ownerVelocity: 처음 소유자 속도(cm/s). 시스템 initialOwnerVelocityFromActor면 이전 위치가 없는
//   첫 tick(첫 warmup tick 포함)이 Engine.Owner.Velocity로 쓴다(UE 첫 tick이 OwnerActor->
//   GetVelocity를 읽는 것과 같다 — 8.19.1절). 유한해야 한다(아니면 InvalidArgument).
// - userPorts: User 포트 근원마다 실행 객체다(User 근원만 센 차례 — Docs/Design/Plume/09-DataPorts/
//   09.10-Pu8dPortRuntime.ko.md 9.10.3절, 실행 설정 기본 객체나 컴포넌트 override). 수가 다르거나
//   null이 있으면 InvalidArgument다. 바꾸기는 PlumeSystemInstance::SetUserPorts다.
// - systemAsset: 효과의 시스템 자산이다(UE SystemInstance->GetSystem() — Docs/Design/Plume/
//   09-DataPorts/09.15-Pu8f4ExportPort.ko.md 9.15.5절). Export 포트가 handler에 넘긴다(비면
//   전달이 Warning 뒤 건너뛴다). 효과 컴포넌트는 자기 시스템 참조의 asset을 넣는다.
// - owner·ownerTag: 인스턴스를 가진 바깥과 그 바깥이 정한 값이다(Docs/Design/Plume/09-DataPorts/
//   09.17-Pu8gEngineObjectPorts.ko.md 9.17.2절). 엔진 객체 포트가 World·소유 컴포넌트에 닿는
//   길이다. 인스턴스 수명 동안 바뀌지 않는다(묶음을 옮기거나 ReInit해도 그대로). 바깥이 없으면
//   null·0이다(PlumeSimulationHost 시험·도구). World 효과는 PlumeWorldSubsystem::AddEffect가
//   채운다.
// - collections: 형식 컬렉션 표(PlumeCompiledSystemData::collections) 차례의 값
// 저장소다(Docs/Design/
//   Plume/12-GameplayIntegration/12.12-Pu11a2CollectionRuntime.ko.md 12.12.6절 — 해석 순서는
//   효과 쪽이 정한다). 형식에 컬렉션 표가 있는데 수가 다르거나(빔 포함) null이 있으면
//   InvalidArgument다(조용한 0 금지). 저장소 레이아웃 asset이 형식 표와 다르면 InvalidArgument,
//   형식이 읽는 이름이 저장소에 없거나 타입이 다르면 CorruptData다. 바꾸기는
//   PlumeSystemInstance::SetCollections다.
//
// 사용 예:
//   PlumeInstanceSimSettings instanceSettings;
//   instanceSettings.transform.translation = Vec3d(100.0, 0.0, 0.0);
//   instanceSettings.warmupTickCount = 30;
//   instanceSettings.warmupTickDelta = 1.0f / 30.0f;
//   auto instance = batch->AddInstance(instanceSettings);
//
// 수명: userValues는 AddInstance 동안만 유효하면 된다(인스턴스 User 저장소에 복사한다). userPorts
// 배열은 복사하고, 가리키는 실행 객체는 인스턴스가 제거되거나 다른 객체로 바뀔 때까지 살아야 한다.
// collections의 저장소는 인스턴스가 SharedPtr로 함께 쥔다(배열은 AddInstance 동안만 유효하면 된다).
// owner는 인스턴스보다 오래 살아야 한다.
struct PlumeInstanceSimSettings {
    int32 randomSeedOffset = 0;
    int32 warmupTickCount = -1;
    float warmupTickDelta = 0.0f;
    Transform transform;
    Span<const PlumeSimUserParameter> userValues;
    Vec3d ownerVelocity = Vec3d::Zero();
    Span<const PlumePortRuntime* const> userPorts;
    AssetId systemAsset{};
    const IPlumeInstanceOwner* owner = nullptr;
    uint64 ownerTag = 0;
    Span<const SharedPtr<PlumeCollectionStore>> collections;
};

} // namespace rocks

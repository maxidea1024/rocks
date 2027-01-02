#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/TypeKey.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EnginePlume/PlumeRendererDrawSlot.h>
#include <EnginePlume/PlumeRuntimeLightRenderer.h>
#include <EnginePlume/PlumeRuntimeMeshRenderer.h>
#include <EnginePlume/PlumeRuntimeRibbonRenderer.h>
#include <EnginePlume/PlumeRuntimeSpriteRenderer.h>
#include <EnginePlume/PlumeSystemRuntimeInput.h>
#include <Object/AssetId.h>
#include <Plume/PlumeBoundsCalculator.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEmitterSimSettings.h>
#include <Plume/PlumePortRuntime.h>
#include <Plume/PlumeRenderOverrides.h>
#include <Plume/PlumeRendererBoundsNames.h>
#include <Plume/PlumeSimUserParameter.h>
#include <Plume/PlumeSystemSimSettings.h>

namespace rocks {

// 한 PlumeSystem 자산 판의 공유 실행 데이터다(Docs/Design/Plume/08-Simulation/
// 08.22-Pu5hWorldAndComponent.ko.md 8.22.4·8.22.11절 — UE에서는 컴포넌트들이 UNiagaraSystem 하나를
// 함께 쓰는 자리). 같은 자산 판의 모든 효과 컴포넌트가 하나를 나눠 쓰고, PlumeWorldSubsystem
// 묶음 표의 키다. 넣은 뒤 바꾸지 않는다(ComponentAssetShared 계약).
// - compiled: 읽은 컴파일 결과다.
// - settings: 묶음 설정 틀이다. compiled·userParameters·emitters·name이 이 값 안을 가리킨다.
//   묶음마다 복사해 tickGroup과 이미터 estimate만 바꾼다(estimate는 실행 중 바뀌므로 World
//   subsystem 기록에 둔다 — 여기서는 비어 있다).
// - emitters: 이미터 설정(slot 차례).
// - userParameters: User 매개변수마다 선언과 기본값(Object는 기본 객체 object — 에셋 Registry
//   handle, DataPort는 선언만이다 — 기본 객체는 userPortRuntimes의 실행 객체가 된다).
// - portRuntimes·portTable: 포트 근원 차례의 실행 객체와 settings.ports가 가리키는 포인터
//   테이블이다(Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md 9.10.7절 — Object 근원은
//   쿠킹 portObjects로 만들고 User 근원 자리는 null).
// - userPortRuntimes·userPorts: User 근원 차례의 기본 실행 객체(같은 이름 DataPort User 매개변수의
//   기본 객체로 만든다)와 그 포인터 테이블이다(효과 컴포넌트 override가 없을 때 인스턴스
//   userPorts).
// - requireCurrentFrameData: 실효 phase 계산에 쓴다(거짓이면 ForceFirst — 8.22.6절).
// - renderOverrides: 시스템 자산의 렌더 덮어쓰기 사본이다(효과 컴포넌트가 준비 통지에서 자기
//   필드에 쓴다 — 10.18.4절, PUD433).
// - boundsCalculators·boundsNames: 렌더러에서 푼 경계 서술과 그 열 이름(slot마다 같은 차례 —
//   서술의 이름 view가 boundsNames 문자열을 가리킨다, 10.14.6절).
// - spriteRenderers·ribbonRenderers·meshRenderers·lightRenderers: 켜진 이미터의 켜진 렌더러
//   layout(10.12.5·10.14.5절 — 이미터·렌더러 차례).
//
// 사용 예(통지 안 — 보통은 ReadPlumeSystemRuntimeData가 한다):
//   auto made = MakePlumeSystemRuntimeData(Move(compiled), input, allocator);
//   if (!made) { /* 컴포넌트를 활성하지 않는다 */ }
//
// 수명: SharedPtr로 나눠 쥔다. 옮기거나 복사할 수 없다(settings가 자기 안을 가리킨다). World
// subsystem은 묶음이 남아 있는 동안 참조를 쥐어 compiled가 묶음보다 오래 살게 한다(8.16절 계약).
// 스레드: 넣은 뒤에는 읽기만 하므로 어느 스레드에서든 읽을 수 있다.
struct ROCKS_ENGINEPLUME_API PlumeSystemRuntimeData final : ComponentAssetShared {
    explicit PlumeSystemRuntimeData(Allocator& allocator) noexcept;
    ~PlumeSystemRuntimeData() override;

    PlumeSystemRuntimeData(const PlumeSystemRuntimeData&) = delete;
    PlumeSystemRuntimeData& operator=(const PlumeSystemRuntimeData&) = delete;

    String name;
    PlumeCompiledSystemData compiled;
    PlumeSystemSimSettings settings;
    Array<PlumeEmitterSimSettings> emitters;
    Array<PlumeSimUserParameter> userParameters;
    bool requireCurrentFrameData = true;
    PlumeRenderOverrides renderOverrides;

    // userParameters의 이름·값 원본이다(userParameters가 가리킨다).
    Array<String> userNames;
    Array<uint8> userBytes;
    // 이미터마다 켜진 렌더러의 경계 계산 서술이다(Dynamic 경계 이미터만 — emitters[i].
    // boundsCalculators가 가리킨다, 10.12.5절).
    Array<Array<PlumeBoundsCalculator>> boundsCalculators;
    // boundsCalculators와 같은 모양의 열 이름 원본이다(Light 서술의 이름 view가 가리킨다
    // — 10.14.6절).
    Array<Array<PlumeRendererBoundsNames>> boundsNames;
    // 켜진 이미터의 켜진 렌더러 layout이다(종류별, 이미터 slot → renderers 차례
    // — 10.12.5·10.14.5절).
    Array<PlumeRuntimeSpriteRenderer> spriteRenderers;
    Array<PlumeRuntimeRibbonRenderer> ribbonRenderers;
    Array<PlumeRuntimeMeshRenderer> meshRenderers;
    Array<PlumeRuntimeLightRenderer> lightRenderers;
    // 시스템 그리기 순서다(위 넷의 렌더러 전부를 sortOrderHint·emitter·renderer 순 — 10.18.5절,
    // PUD425). 원소의 kind·index가 종류별 목록 안 자리, Sprite 원소의 drawOrder가 이 목록 안
    // 자리다(장면 표현의 렌더러 상태가 이 차례 — 10.21.2절).
    Array<PlumeRendererDrawSlot> rendererDrawOrder;
    // 포트 근원 차례의 실행 객체(User 자리 null)와 settings.ports가 가리키는 테이블이다(9.10.7절).
    Array<UniquePtr<PlumePortRuntime>> portRuntimes;
    Array<const PlumePortRuntime*> portTable;
    // User 근원 차례의 기본 실행 객체와 인스턴스 userPorts 기본값 테이블이다(9.10.7절).
    Array<UniquePtr<PlumePortRuntime>> userPortRuntimes;
    Array<const PlumePortRuntime*> userPorts;
    // 형식 컬렉션 표 차례의 시스템 override 인스턴스 id다(Docs/Design/Plume/
    // 12-GameplayIntegration/12.12-Pu11a2CollectionRuntime.ko.md 12.12.5절 — 없는 자리는 빈 id,
    // PlumeCheckCollectionOverrides가 고른다). 레이아웃·값은 World subsystem이 갖는다.
    Array<AssetId> collectionOverrides;
};

// 읽은 컴파일 결과와 자산 필드로 공유 실행 데이터를 만든다(8.22.4절 변환 테이블). 자산 관리자 없이
// 부를 수 있는 순수 변환이다(포트 근원이 있으면 input.registry로 포트 객체를 읽어 실행 객체를
// 만든다 — 9.10.7절). 경고(켜진 렌더러가 경계 서술을 내지 않는 Dynamic 경계 이미터, Sprite binding
// 타입 불일치)는 여기서 한 번 낸다.
//
// 사용 예:
//   auto made = MakePlumeSystemRuntimeData(Move(compiled), input, allocator);
//   SharedPtr<const PlumeSystemRuntimeData> data = Move(made.Value());
//
// 오류(Error 로그 하나와 함께 — compiled는 소비된다): system·names 없음 InvalidArgument, 이미터 판
// 수(= slot 수)와 compiled 이미터 수가 다름·찾지 못한 판(nullptr) CorruptData, 시스템
// 또는 이미터 fixedBounds가 min > max·비유한 InvalidArgument, fixedTick 비유한·warmup 수 음수·
// warmup 간격 비유한 InvalidArgument, Sprite SubUV 수 비유한·int32 밖 InvalidArgument·cutout 정점
// 수가 프레임마다 0·4·8로 나뉘지 않음 CorruptData(PUD434), User 매개변수 저장 형식
// 오류(LoadPlumeParameters와 같은 코드 — 모르는 타입 NotFound, 크기·값 CorruptData, 중복
// AlreadyExists 등), emitterRenderers가 비었는데 판에 렌더러가 있음·수가 slot 수와 다름·null 렌더러
// InvalidArgument, 포트 근원이 있는데 registry·access 없음 InvalidArgument, portObjects 수가 근원
// 수와 다름·Object 근원 자리 null·User 근원 자리에 객체·User 근원 이름의 DataPort 매개변수나 기본
// 객체 없음·포트 객체 class가 근원 타입과 다름 CorruptData, 포트 객체
// 읽기(AcquireType·Resolve)·MakeRuntime 오류, 쿠킹한 parameterCollections의 수·id가 형식 컬렉션
// 표와 다름 CorruptData, override가 있는데 registry·access 없음·override 규칙 오류
// InvalidArgument(PlumeCheckCollectionOverrides), 할당 실패 OutOfMemory.
ROCKS_ENGINEPLUME_API Result<SharedPtr<PlumeSystemRuntimeData>>
MakePlumeSystemRuntimeData(PlumeCompiledSystemData&& compiled, const PlumeSystemRuntimeInput& input,
                           Allocator& allocator) noexcept;

// 준비 통지 안에서 공유 실행 데이터를 얻는다(8.22.4절). 같은 대표 객체에 이미 있으면 그것을
// 돌려주고, 없으면 대표 객체(PlumeSystem)를 열어 compiled bulk를 읽고(ReadPlumeCompiledSystemData)
// 이미터 판을 찾아 MakePlumeSystemRuntimeData로 만든 뒤 공유 값으로 넣는다. 넣기에 실패하면
// Warning을 남기고 만든 값을 돌려준다(그 통지만 나누지 못한다).
//
// 사용 예(컴포넌트 통지 함수 안):
//   auto data = ReadPlumeSystemRuntimeData(ready);
//   if (!data) { /* Error 로그는 이미 났다 — 활성하지 않는다 */ }
//
// 오류: 실패 통지면 그 error, 대표 객체 열기·bulk 읽기(스트리밍 bulk Unsupported 포함) 오류,
// compiled 형식 오류(ReadPlumeCompiledSystemData), 변환 오류(MakePlumeSystemRuntimeData).
ROCKS_ENGINEPLUME_API Result<SharedPtr<const PlumeSystemRuntimeData>>
ReadPlumeSystemRuntimeData(const ComponentAssetReady& ready) noexcept;

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::PlumeSystemRuntimeData, ROCKS_ENGINEPLUME_API)

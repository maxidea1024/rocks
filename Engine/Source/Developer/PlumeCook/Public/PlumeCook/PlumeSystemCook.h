#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>

// PlumeSystem 쿠킹 처리기다(Docs/Design/Plume/08-Simulation/08.22-Pu5hWorldAndComponent.ko.md
// 8.22.12절 PU5h3b2 — UE UNiagaraSystem::BeginCacheForCookedPlatformData·PreSave의 컴파일 저장).
// 시스템을 쿠킹용으로 컴파일해 결과 형식 byte를 PlumeSystem.compiled bulk로 쿠킹 패키지에 싣는다
// (쿠킹 값은 지역에 만든 뒤 교환·쓰기·교환). 그래프가 부르는 스크립트는 의존 열기
// (CookContext.dependencies — 호출 대상은 Build 의존, PUD181)로 찾는다. 컴파일 결과는 너겟
// bucket plume에 둔다(context.nuggets가 있을 때).
//
// 진단: 대표 에셋이 시스템이 아님 TypeMismatch, 이미터 참조 없음·이미터 아님·고른 버전 없음
// MissingDependency(related = 이미터 id), 컴파일 Error PlumeSystemCompileFailed(detail = 첫 Error
// 메시지 code 번호, 오류 InvalidArgument), 컴파일 Warning마다 처리기 경고 PlumeSystemCompileWarning
// (setting = 메시지 code 번호), verify 불일치 NuggetMismatch, required 너겟 실패는 그 오류다.
// 포트 객체(9.9.6절): 실행이 쓰는 기본값 표 원소의 규칙 위반 PlumePortDefaultInvalid(detail =
// PlumePortDefaultIssueKind 값, related = 주인 에셋 — 이미터 사본이면 slot id), User 포트 매개변수
// 객체 없음·class 다름 PlumeUserPortParameterInvalid(detail 1·2), 쓰지 않는 시스템·이미터 원소의
// 규칙 위반은 처리기 경고 PlumePortDefaultUnused(setting = 진단 종류 값)다. 렌더러 정보 포트가
// 시스템 활성 slot 고른 판 밖 렌더러를 가리키면 PlumePortRendererOutsideSystem(detail = 근원 번호,
// related = 시스템 — 09.14절 9.14.6)이다. 포트 로드 의존(PlumeDataPort::CollectLoadDependencies —
// 09.20절 9.20.4)은 OpenForReference로 열어 Hard 의존 portLoadDependencies에 적는다: 열지 못하면
// 그 진단(related = 그 에셋), 경로의 객체가 없으면 MissingDependency(related = 그 에셋)다.
// 렌더러 쿠킹 제외(10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.4절 PU6d2): 색인 항목에 표지
// PlumeCookOutVersion이 있으면 꺼진 렌더러와(프로파일 plumeCookOutStaticDisabledRenderers가 참이면)
// 저장 칸 resolvedStaticEnabled가 거짓인 렌더러를 쿠킹 패키지에서 뺀다(Info 로그 한 줄씩). 저장
// 칸이 렌더러를 빼는데 컴파일 값이 거짓으로 풀리지 않으면 PlumeRendererStaticValueStale(detail =
// slot << 32 | 렌더러 번호), 그 밖의 어긋남은 처리기 경고 PlumeRendererStaticValueOutdated(setting
// = slot << 16 | 렌더러 번호), 저장 태그가 뺀다고 한 의존이 남으면 PlumeCookOutTagStale(related =
// 그 의존), 쓰기가 뺀 객체 참조를 null로 쓰면 처리기 경고 PlumeRendererExcludedReferences(setting =
// 수)다. 남은 Sprite 렌더러의 static bool binding은 파생 instance(PlumeStaticSwitchMaterial —
// 10.19.5절)로 material을 바꾼다: 변수 모드 저장 칸이 컴파일 값과 다르면
// PlumeRendererStaticValueStale(detail = slot << 32 | 렌더러 번호), 저장 태그가 선언하지 않은
// 레시피면 MissingDependency(related = 파생 id)다. 메시지 문구는 영어 로그로 남는다.
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   PlumeSystemCookProcessor plumeCook(allocator);
//   context.cookProcessors = {&RegisterPlumeSystemCookProcessor, &plumeCook};
//
// 수명: allocator는 처리기보다 오래 산다. 스레드: 쿠킹 실행기 스레드(Registry 소유 스레드)
// 전용이다.
namespace rocks {

// 처리기 정체성이다(버전 1: PU5h3b2 첫 판, 2: PU6b cutout 교환, 3: PU8c2 포트 객체 사본
// portObjects — Docs/Design/Plume/09-DataPorts/09.9-Pu8cPortCook.ko.md 9.9.6절, 4: PU8d2 포트
// 이미터 의존으로 다시 컴파일 — 09.10-Pu8dPortRuntime.ko.md 9.10.8절, 5: PU8f5 포트 속성 읽기로
// 다듬기를 막아 다시 컴파일 — 09.16-Pu8f5ParticleRead.ko.md 9.16.6절, 6: PU8g3a 포트 로드 의존
// portLoadDependencies — 09.20-Pu8g3StaticMeshPort.ko.md 9.20.4절, 7: PU6d2 렌더러 쿠킹 제외 —
// 10.19-Pu6dMaterialContract.ko.md 10.19.4절, 8: PU6d3 static bool 머티리얼 교체 — 같은 파일
// 10.19.5절, 9: PU7e5a Ribbon static bool 머티리얼 교체 — 10.21-Pu7eRenderConnection.ko.md
// 10.21.6절, 10: PU7e5b Mesh static bool 머티리얼 바꿈 목록 — 같은 절). 출력 배치가 바뀌면 버전을
// 올린다(컴파일러·형식 버전은 설정 키가 담는다 — PlumeSystemCookVersions).
inline constexpr NuggetProcessorId PlumeSystemCookProcessorId{
    Guid{0x524f434b504c5359ull, 0x0000000000000001ull},
    Guid{0x524f434b504c5356ull, 0x000000000000000Aull}};

class ROCKS_PLUMECOOK_API PlumeSystemCookProcessor final : public CookProcessor {
public:
    // allocator는 Cook 동안 노드 등록표·해석기가 쓴다.
    explicit PlumeSystemCookProcessor(Allocator& allocator) noexcept : allocator_(&allocator) {
    }

    NuggetProcessorId Identity() const noexcept override {
        return PlumeSystemCookProcessorId;
    }

    // 버전 묶음(CurrentPlumeSystemCookVersions)을 쓴다.
    void WriteSettingsKey(NuggetKeyWriter& writer,
                          const AssetIndexEntry& entry) const noexcept override;

    // 저장 태그(PlumeCookOutStatic — 설정이 거짓이면 PlumeCookOutDisabled)가 가리키는 Hard 의존은
    // Skip이다(10.19.4.2절 — 쿠킹에서 빠지는 렌더러만 쓰던 에셋). 표지 PlumeCookOutVersion이 없는
    // 옛 에셋은 Default다. 할당하지 않는다(태그를 그 자리에서 훑는다).
    CookDependencyRule
    ClassifyCookDependency(const AssetIndexEntry& entry, const TargetProfile& profile,
                           const PackageDependencyEntry& dependency) const noexcept override;

    // 색인 따라가기(entry와 Build로 닿는 PlumeScript의 PlumeCollectionRead 태그)가 모은
    // namespace마다 색인 태그 PlumeCollectionNamespace로 찾은 컬렉션 id를 더한다(Docs/Design/Plume/
    // 12-GameplayIntegration/12.11-Pu11a1CollectionCompile.ko.md 12.11.9절 — 겹친 namespace면
    // 모두).
    Result<void> AppendIndexedCookDependencies(const AssetIndexEntry& entry,
                                               const AssetIndex& index,
                                               Array<AssetId>& out) const noexcept override;

    Result<void> Cook(CookContext& context) const noexcept override;

    // 시스템을 쿠킹과 같은 길(이미터 검사·해석기·컴파일·메시지 로그)로 컴파일해 결과 형식 byte를
    // format에 둔다(이전 내용은 지운다). 쓰기·교환은 하지 않는다. context는 Cook과 같은 문맥이되
    // allocator·registry·access·package·dependencies가 있어야 하고(없으면 InvalidArgument), entry·
    // index·nuggets·failure·warnings는 있으면 쓴다. 저장 칸 다시 고치기(명령
    // plume-refresh-static-values — 10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.4.4절)가
    // 부른다. 진단은 Cook과 같다.
    //
    // 사용 예:
    //   Array<uint8> format(allocator);
    //   if (auto compiled = processor.Compile(context, format); !compiled) { return compiled; }
    //   PlumeCompiledSystemData data;
    //   ReadPlumeCompiledSystemData(format.View(), data);
    Result<void> Compile(CookContext& context, Array<uint8>& format) const noexcept;

private:
    Allocator* allocator_;
};

// 쿠킹 처리기 등록이다(state = PlumeSystemCookProcessor*, 명령 동안 산다). 오류: null state
// InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_PLUMECOOK_API Result<void>
RegisterPlumeSystemCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks

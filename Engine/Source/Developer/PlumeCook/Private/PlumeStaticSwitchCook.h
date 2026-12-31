#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeCompiledSystemData.h>

#include "PlumeStaticSwitchCookJob.h"

namespace rocks {

struct PlumeSystemRendererEntry;

// 시스템 쿠킹의 static bool 머티리얼 교체다(Docs/Design/Plume/10-Renderers/
// 10.19-Pu6dMaterialContract.ko.md 10.19.5절 "쿠킹 처리기"). 렌더러 쿠킹 제외 판정(10.19.4절) 뒤,
// 칸 빼기 전에 모은다(진단의 렌더러 번호는 편집 목록 번호다).
//
// 1. Collect: 쿠킹에 남는 Sprite·Ribbon·Mesh 렌더러(excluded에 없는 것 — 레시피 정점 입력은
// 종류마다)마다 static bool binding의 값을 정한다.
//    - 상수 모드는 staticValue다. staticVariableName도 있으면 Warning 로그다.
//    - 변수 모드는 저장 칸 resolvedStaticValue를 컴파일 값과 견준다. 다르거나 한쪽만 비면, 그
//      렌더러를 실제로 바꾸는 쿠킹(그 종류의 레시피를 선언한 표지 판 — Ribbon은 2 — 과 머티리얼
//      있음, Mesh는 색인 항목이 PlumeMesh 레시피를 하나라도 선언함)에서는 Error
//      PlumeRendererStaticValueStale(detail = slot << 32 | 렌더러 번호 — 고치는 법은
//      plume-refresh-static-values --apply)이고, 바꾸지 않는 쿠킹에서는 Warning 로그다. 쓸 수 없는
//      매개변수 이름도 같다(바꾸면 InvalidArgument, 아니면 Warning). 둘 다 비면 Warning 로그 뒤
//      건너뛴다.
//    - 렌더러를 slot 둘이 함께 쓰고 변수 값이 slot마다 다르면 그 binding만 값 없음이다(Warning).
//      저장 태그 hook은 같은 레시피를 선언했으므로 나머지 binding으로 바꾼다.
//    - 값이 없거나 머티리얼 매개변수 이름이 없는 binding은 Warning 로그 뒤 건너뛴다.
//    - User binding(materialUserParamBinding) 렌더러는 바꾸지 않고, static bool binding이 있으면
//      Warning 로그다. 표지가 없거나 그 종류의 레시피를 선언하기 전 판(Ribbon에 판 1)인 에셋도
//      바꾸지 않고 Warning 로그다.
//    - Mesh(10.21-Pu7eRenderConnection.ko.md 10.21.6절 PU7e5b)는 레시피를 다시 계산하지 않고, 색인
//      항목 태그에서 값이 그 렌더러의 PlumeMesh 레시피 글과 같은 선언을 읽어 derivedAssets에 든
//      것마다 {원본, 파생 instance} 쌍을 만든다(원본·파생 모두 OpenForReference — 선언된 것은 모두
//      참조된다). 렌더러 메시를 열어 지금 원본 머티리얼 가운데 선언이 없는 것마다 Warning(다시
//      저장), User 메시가 있으면 Warning이다. 프로파일 설정이 거짓이라 남은 static 거짓 렌더러는
//      Sprite와 같이 Error·MissingDependency다.
//    - 목록이 비지 않으면 저장 태그 hook과 같은 레시피의 파생 id를 CookContext::derivedAssets에서
//      찾아 OpenForReference로 연다. 없으면 MissingDependency(related = 파생 id)다. 프로파일 설정이
//      거짓이라 남은 static 거짓 렌더러면 그 까닭을 로그에 적는다(PUD449).
// 2. Exchange: 모은 렌더러의 material을 파생 instance로 바꾸고(Mesh는 staticSwitchMaterials에 쌍을
//    더하고 — 편집 값이 비어 있지 않으면 InvalidArgument), 적용한 static bool binding을 쿠킹
//    값에서 비운다(실행 중 "적용되지 않음" 경고가 바꾸지 못한 렌더러에만 나오게 — 10.21.6절). 중간
//    실패면 바꾼 만큼 되돌린다.
// 3. Restore: 원래 머티리얼로 되돌린다. 한 job이 실패해도 나머지를 되돌리고 첫 오류를 돌려준다.
//    되돌리지 못한 job은 소멸자가 다시 되돌린다. Exchange 뒤 Restore 없이 소멸해도 소멸자가
//    되돌린다.
//
// 사용 예(처리기 Cook — 실패하면 context.failure가 채워져 있다):
//   PlumeStaticSwitchCook switches(allocator);
//   if (auto collected = switches.Collect(context, system, compiled, exclusion.Excluded());
//       !collected) { return collected; }
//   if (auto exchanged = switches.Exchange(context); !exchanged) { return exchanged; }
//   ... 쓰기 ...
//   auto restored = switches.Restore(context);
//
// 수명: 쿠킹 문맥보다 짧게 산다. 스레드: 쿠킹 실행기 스레드(Registry 소유 스레드)다.
class PlumeStaticSwitchCook {
public:
    explicit PlumeStaticSwitchCook(Allocator& allocator) noexcept
        : jobs_(allocator), allocator_(&allocator) {
    }

    PlumeStaticSwitchCook(const PlumeStaticSwitchCook&) = delete;
    PlumeStaticSwitchCook& operator=(const PlumeStaticSwitchCook&) = delete;
    ~PlumeStaticSwitchCook() noexcept;

    Result<void> Collect(const CookContext& context, ObjectHandle system,
                         const PlumeCompiledSystemData& compiled,
                         Span<const ObjectHandle> excluded) noexcept;
    Result<void> Exchange(const CookContext& context) noexcept;
    Result<void> Restore(const CookContext& context) noexcept;

    // 모은 교체 수다(시험·진단용).
    usize Count() const noexcept {
        return jobs_.Size();
    }

private:
    // Mesh 렌더러 하나의 job을 만든다(10.21.6절 PU7e5b — 선언된 레시피에서 쌍, 지금 메시와 어긋난
    // 머티리얼은 Warning). recipe는 그 렌더러의 PlumeMesh 레시피 값이다.
    Result<void> CollectMesh(const CookContext& context, const PlumeSystemRendererEntry& entry,
                             StringView emitterName, StringView recipe) noexcept;
    // job 하나의 렌더러 쿠킹 값과 편집 값을 서로 바꾸고 exchanged를 뒤집는다.
    Result<void> SwapOne(PlumeStaticSwitchCookJob& job) noexcept;
    Result<void> SwapMesh(PlumeStaticSwitchCookJob& job) noexcept;
    // 쿠킹 값을 쥔 job을 모두 되돌린다(실패해도 계속, 첫 오류를 돌려줌). exchanged_를 남은 것으로
    // 둔다.
    Result<void> RestoreExchanged() noexcept;

    Array<PlumeStaticSwitchCookJob> jobs_;
    Allocator* allocator_;
    ObjectRegistry* registry_ = nullptr;
    ObjectAccessContext access_{};
    // 쿠킹 값을 쥔 job이 남았는가다(소멸자가 되돌린다).
    bool exchanged_ = false;
};

} // namespace rocks

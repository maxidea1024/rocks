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

// 시스템 쿠킹의 static bool 머티리얼 교체다(Docs/Design/Plume/10-Renderers/
// 10.19-Pu6dMaterialContract.ko.md 10.19.5절 "쿠킹 처리기"). 렌더러 쿠킹 제외(10.19.4절) 뒤에 돈다.
//
// 1. Collect: 쿠킹에 남는 Sprite 렌더러(excluded에 없는 것)마다 static bool binding의 값을 정한다.
//    - 상수 모드는 staticValue다. staticVariableName도 있으면 Warning 로그다.
//    - 변수 모드는 저장 칸 resolvedStaticValue를 컴파일 값과 견준다. 다르거나 한쪽만 비면 Error
//      PlumeRendererStaticValueStale(detail = slot << 32 | 렌더러 번호 — 고치는 법은
//      plume-refresh-static-values --apply)이고, 둘 다 비면 Warning 로그 뒤 건너뛴다.
//    - 값이 없거나 머티리얼 매개변수 이름이 없는 binding은 Warning 로그 뒤 건너뛴다.
//    - User binding(materialUserParamBinding) 렌더러는 바꾸지 않고, static bool binding이 있으면
//      Warning 로그다. 표지 태그가 없는 옛 에셋도 바꾸지 않고 Warning 로그다.
//    - 목록이 비지 않으면 저장 태그 hook과 같은 레시피의 파생 id를 CookContext::derivedAssets에서
//      찾아 OpenForReference로 연다. 없으면 MissingDependency(related = 파생 id)다. 프로파일 설정이
//      거짓이라 남은 static 거짓 렌더러면 그 까닭을 로그에 적는다(PUD449).
// 2. Exchange: 모은 렌더러의 material을 파생 instance로 바꾼다(중간 실패면 바꾼 만큼 되돌린다).
// 3. Restore: 원래 머티리얼로 되돌린다. Exchange 뒤 Restore 없이 소멸하면 소멸자가 되돌린다.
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
    // 앞 count개를 바꾼다(material을 서로 바꾼다). swapped에 바꾼 수를 둔다.
    Result<void> SwapRange(usize count, usize& swapped) noexcept;

    Array<PlumeStaticSwitchCookJob> jobs_;
    Allocator* allocator_;
    ObjectRegistry* registry_ = nullptr;
    ObjectAccessContext access_{};
    // 교환된 상태인가다(소멸자가 되돌린다).
    bool exchanged_ = false;
};

} // namespace rocks

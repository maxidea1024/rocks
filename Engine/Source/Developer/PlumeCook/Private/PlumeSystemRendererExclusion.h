#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeSystemRendererEntry.h>

namespace rocks {

// 시스템 쿠킹의 렌더러 제외다(Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md
// 10.19.4절 PU6d2 — UE UNiagaraRendererProperties::NeedsLoadForTargetPlatform). 범위는
// CollectPlumeSystemRenderers(저장 태그 hook과 같다).
// 1. Plan: 렌더러마다 저장 칸 resolvedStaticEnabled를 컴파일 값과 견주고(어긋나면 Error·Warning —
//    10.19.4.4절), 뺄 렌더러를 정한다. 뺄 렌더러는 쿠킹 대상의 색인 항목에 표지 태그
//    PlumeCookOutVersion이 있을 때만 정한다(옛 에셋은 빼지 않는다). enabled가 거짓이면 늘,
//    프로파일 plumeCookOutStaticDisabledRenderers가 참이고 enabledBinding이 묶였고 저장 칸이
//    거짓이면 뺀다. 뺄 렌더러마다 Info 로그 한 줄을 남긴다.
// 2. CheckTags: 저장 태그가 쿠킹에서 뺀다고 한 의존(설정에 따라 PlumeCookOutStatic 또는
//    PlumeCookOutDisabled)이 실제 제외 뒤에도 Hard로 남으면 PlumeCookOutTagStale 오류다(매니페스트
//    검증보다 먼저 원인을 알린다 — 에디터 소스 쿠킹에서도 돈다). 처리기는 모든 교환 뒤·쓰기 바로
//    앞에 부른다(포트 로드 의존까지 쓰기와 같은 Hard 의존을 본다). 쿠킹이 Soft 참조를 Hard로
//    올린 의존은 낡음이 아니다: 색인 항목이 같은 에셋을 Soft로도 적었거나(분류가 빼지 않는다)
//    loadDependencies(포트 로드 의존 객체) 가운데 그 에셋의 객체가 있으면 건너뛴다.
// 3. Remove: 뺄 렌더러의 칸을 판 renderers 목록에서 뺀다(빈 칸을 남기지 않는다). cutout·LOD 굽기는
//    그 뒤에 모아 빠진 렌더러를 굽지 않는다.
// 4. Restore: 뺀 칸을 원래 자리에 되돌린다(용량이 남아 있어 할당하지 않는다). Remove 뒤 Restore를
//    부르지 않고 소멸하면 소멸자가 되돌린다(실패 길 — 오류는 버린다).
//
// 사용 예(처리기 Cook):
//   PlumeSystemRendererExclusion exclusion(allocator);
//   if (auto planned = exclusion.Plan(context, system, compiled); !planned) { return planned; }
//   if (auto removed = exclusion.Remove(context); !removed) { return removed; }
//   ... 굽기·교환 ...
//   write.excludedObjects = exclusion.Excluded();
//   Result<void> cooked = exclusion.CheckTags(context, heldLoads.View());
//   if (cooked) { cooked = WriteCookedPackage(write, 0); }
//   auto restored = exclusion.Restore(context);
//
// 진단: PlumeRendererStaticValueStale(오류)·PlumeRendererStaticValueOutdated(경고)·
// PlumeCookOutTagStale(오류) — AssetDiagnosticCode 설명. 문구는 영어 로그다.
// 수명: 쿠킹 문맥(Registry·handle)보다 짧게 산다. 스레드: 쿠킹 실행기 스레드(Registry 소유
// 스레드)다.
class PlumeSystemRendererExclusion {
public:
    explicit PlumeSystemRendererExclusion(Allocator& allocator) noexcept
        : excluded_(allocator), entries_(allocator), allocator_(&allocator) {
    }

    ~PlumeSystemRendererExclusion() noexcept;

    PlumeSystemRendererExclusion(const PlumeSystemRendererExclusion&) = delete;
    PlumeSystemRendererExclusion& operator=(const PlumeSystemRendererExclusion&) = delete;

    Result<void> Plan(const CookContext& context, ObjectHandle system,
                      const PlumeCompiledSystemData& compiled) noexcept;
    Result<void> CheckTags(const CookContext& context,
                           Span<const ObjectHandle> loadDependencies) noexcept;
    Result<void> Remove(const CookContext& context) noexcept;
    Result<void> Restore(const CookContext& context) noexcept;

    // 뺄 렌더러 객체다(CookContext::excludedObjects로 쓰기에 준다).
    Span<const ObjectHandle> Excluded() const noexcept {
        return excluded_.View();
    }

private:
    // 뺀 칸 수만큼 되돌린다(앞에서부터).
    Result<void> RestoreRemoved() noexcept;

    Array<ObjectHandle> excluded_;
    // 뺄 렌더러 칸이다(slot·렌더러 순 — 같은 판 안에서 번호 오름차순).
    Array<PlumeSystemRendererEntry> entries_;
    Allocator* allocator_;
    ObjectRegistry* registry_ = nullptr;
    ObjectAccessContext access_{};
    // 지금 목록에서 빠져 있는 칸 수다(entries_ 끝에서부터 뺐다).
    usize removed_ = 0;
};

} // namespace rocks

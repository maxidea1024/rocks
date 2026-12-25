#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeRendererBindingContext.h>
#include <Plume/PlumeRendererColumn.h>
#include <Plume/PlumeRendererParameterBinding.h>
#include <Plume/PlumeRibbonIdKind.h>
#include <Plume/PlumeRibbonLayoutSlot.h>
#include <Plume/PlumeRibbonLinkOrderKind.h>

namespace rocks {

class PlumeDataSetLayout;
class PlumeRibbonRendererProperties;

// Ribbon 렌더러 하나를 컴파일 결과 입자 layout으로 푼 결과다(UE CacheFromCompiledData —
// Docs/Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.5절). 실행 설정이 렌더러마다
// 하나씩 복사해 가진다.
//
// 사용 예:
//   PlumeRibbonLayout layout(allocator);
//   if (auto built = layout.Build(ribbon, emitter.particleLayout, context, label); !built) { ... }
//   if (layout.LinkOrderKind() == PlumeRibbonLinkOrderKind::Int) { SortByInt(layout.LinkOrder()); }
//
// 수명: 문자열은 allocator에서 빌린다.
class ROCKS_PLUME_API PlumeRibbonLayout {
public:
    explicit PlumeRibbonLayout(Allocator& allocator) noexcept;

    // ribbon의 binding을 layout에서 찾는다. 규칙은 Sprite layout과 같다(열 없음은 PlumeNoColumn,
    // 허용 타입이 아니면 경고 한 번 — PUD200). Facing은 facingMode가 Custom·CustomSideVector일
    // 때만, 이전 자리는 정밀 motion vector일 때만 채운다(PrevRibbonFacing은 facingMode와 무관).
    // 잇기 순서· 리본 번호 열도 푼다(PUD219). 다시 부르면 앞 결과를 지운다.
    //
    // 오류: OutOfMemory, 엔진 타입 등록 오류(binding 타입 찾기 — PlumeTypeRegistry::Find). 오류면
    // 모든 자리가 비고 목록이 빈 상태로 돌아간다.
    Result<void> Build(const PlumeRibbonRendererProperties& ribbon,
                       const PlumeDataSetLayout& particles,
                       const PlumeRendererBindingContext& context, StringView label) noexcept;

    const PlumeRendererColumn& Column(PlumeRibbonLayoutSlot slot) const noexcept;

    // 잇기 순서 열이다(Float면 float·half 열, Int면 int32 열).
    const PlumeRendererColumn& LinkOrder() const noexcept {
        return linkOrder_;
    }

    PlumeRibbonLinkOrderKind LinkOrderKind() const noexcept {
        return linkOrderKind_;
    }

    // 리본 번호 int32 첫 열이다(FullId면 둘, Int면 하나 — None이면 PlumeNoColumn).
    uint32 RibbonIdColumn() const noexcept {
        return ribbonIdColumn_;
    }

    PlumeRibbonIdKind RibbonIdKind() const noexcept {
        return ribbonIdKind_;
    }

    // 해당 자리가 열을 찾았는가(UE DistanceFromStartIsBound·U0OverrideIsBound·U1OverrideIsBound).
    bool DistanceFromStartBound() const noexcept {
        return Column(PlumeRibbonLayoutSlot::DistanceFromStart).Found();
    }

    bool U0OverrideBound() const noexcept {
        return Column(PlumeRibbonLayoutSlot::U0Override).Found();
    }

    bool U1OverrideBound() const noexcept {
        return Column(PlumeRibbonLayoutSlot::U1Override).Found();
    }

    // 열을 찾은 dynamic parameter 자리마다 네 성분 bit다(번호 × 4 + 성분 — PUD201).
    uint32 MaterialParamValidMask() const noexcept {
        return materialParamValidMask_;
    }

    bool PreciseMotionVectors() const noexcept {
        return preciseMotionVectors_;
    }

    // 입자가 아닌 값에 묶인 자리다(slot은 PlumeRibbonLayoutSlot 값). 다음 Build나 이동 전까지만
    // 유효하다.
    Span<const PlumeRendererParameterBinding> ParameterBindings() const noexcept {
        return parameterBindings_.View();
    }

    // 렌더러 enabled binding이 입자가 아닌 값이면 그 이름·타입이다(slot 0, 이름이 비었으면 없음 —
    // 입자 binding은 무시, Docs/Design/Plume/10-Renderers/10.16-Pu7cLightGather.ko.md 10.16.5절).
    // 다음 Build나 이동 전까지만 유효하다.
    const PlumeRendererParameterBinding& EnabledBinding() const noexcept {
        return enabledBinding_;
    }

private:
    void Reset() noexcept;
    Result<void> BuildColumns(const PlumeRibbonRendererProperties& ribbon,
                              const PlumeDataSetLayout& particles,
                              const PlumeRendererBindingContext& context,
                              StringView label) noexcept;
    Result<void> BuildLinkOrder(const PlumeRibbonRendererProperties& ribbon,
                                const PlumeDataSetLayout& particles,
                                const PlumeRendererBindingContext& context,
                                StringView label) noexcept;
    Result<void> BuildRibbonId(const PlumeRibbonRendererProperties& ribbon,
                               const PlumeDataSetLayout& particles,
                               const PlumeRendererBindingContext& context,
                               StringView label) noexcept;

    PlumeRendererColumn columns_[PlumeRibbonLayoutSlotCount];
    PlumeRendererColumn linkOrder_;
    PlumeRibbonLinkOrderKind linkOrderKind_ = PlumeRibbonLinkOrderKind::None;
    uint32 ribbonIdColumn_ = PlumeNoColumn;
    PlumeRibbonIdKind ribbonIdKind_ = PlumeRibbonIdKind::None;
    uint32 materialParamValidMask_ = 0;
    bool preciseMotionVectors_ = false;
    Array<PlumeRendererParameterBinding> parameterBindings_;
    PlumeRendererParameterBinding enabledBinding_;
};

} // namespace rocks

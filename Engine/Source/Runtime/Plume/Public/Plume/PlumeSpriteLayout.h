#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeRendererBindingContext.h>
#include <Plume/PlumeRendererColumn.h>
#include <Plume/PlumeRendererParameterBinding.h>
#include <Plume/PlumeSpriteLayoutSlot.h>

namespace rocks {

class PlumeDataSetLayout;
class PlumeSpriteRendererProperties;

// Sprite 렌더러 하나를 컴파일 결과 입자 layout으로 푼 결과다(UE RendererLayout·
// CacheFromCompiledData — Docs/Design/Plume/10-Renderers/10.12-Pu6SpriteRenderer.ko.md 10.12.5절).
// 실행 설정이 렌더러마다 하나씩 복사해 가진다(렌더러 객체를 프레임 사이에 빌리지 않는다).
//
// 사용 예:
//   PlumeSpriteLayout layout(allocator);
//   if (auto built = layout.Build(sprite, emitter.particleLayout, context, label); !built) { ... }
//   const PlumeRendererColumn& size = layout.Column(PlumeSpriteLayoutSlot::Size);
//
// 수명: 문자열은 allocator에서 빌린다.
class ROCKS_PLUME_API PlumeSpriteLayout {
public:
    explicit PlumeSpriteLayout(Allocator& allocator) noexcept;

    // sprite의 binding을 layout에서 찾는다. 묶인 입자 binding의 열이 없으면 그 자리는
    // PlumeNoColumn(기본값)이고, 열 타입이 자리의 허용 타입이 아니면 PlumeNoColumn에 경고 한 번이다
    // (PUD200 — label은 경고에 쓰는 렌더러 이름). 이전 자리는 정밀 motion vector일 때만 채운다.
    // 다시 부르면 앞 결과를 지운다.
    //
    // 오류: OutOfMemory, 엔진 타입 등록 오류(binding 타입 찾기 — PlumeTypeRegistry::Find). 오류면
    // 모든 자리가 PlumeNoColumn이고 매개변수 목록이 빈 상태로 돌아간다.
    Result<void> Build(const PlumeSpriteRendererProperties& sprite,
                       const PlumeDataSetLayout& particles,
                       const PlumeRendererBindingContext& context, StringView label) noexcept;

    const PlumeRendererColumn& Column(PlumeSpriteLayoutSlot slot) const noexcept;

    // 보이기 tag int32 열이다(없으면 PlumeNoColumn).
    uint32 VisibilityTagColumn() const noexcept {
        return visibilityTagColumn_;
    }

    // 보이기 tag binding이 입자가 아닌 값이면 그 이름·타입이다(slot 0, 이름이 비었으면 없음 — 그
    // 값이 rendererVisibility와 다르면 렌더러 전체를 그리지 않는다, UE NRS:277–288 · Docs/Design/
    // Plume/10-Renderers/10.18-Pu6cRenderData.ko.md 10.18.5절). 다음 Build나 이동 전까지만
    // 유효하다.
    const PlumeRendererParameterBinding& VisibilityTagBinding() const noexcept {
        return visibilityTagBinding_;
    }

    // 열을 찾은 dynamic parameter 자리마다 네 성분 bit다(번호 × 4 + 성분 — PUD201).
    uint32 MaterialParamValidMask() const noexcept {
        return materialParamValidMask_;
    }

    // 이전 자리를 채웠는가(정밀 motion vector).
    bool PreciseMotionVectors() const noexcept {
        return preciseMotionVectors_;
    }

    // 입자가 아닌 값에 묶인 자리다(slot은 PlumeSpriteLayoutSlot 값). 돌려준 Span은 다음 Build나
    // 이동 전까지만 유효하다.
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
    Result<void> BuildColumns(const PlumeSpriteRendererProperties& sprite,
                              const PlumeDataSetLayout& particles,
                              const PlumeRendererBindingContext& context,
                              StringView label) noexcept;

    PlumeRendererColumn columns_[PlumeSpriteLayoutSlotCount];
    uint32 visibilityTagColumn_ = PlumeNoColumn;
    uint32 materialParamValidMask_ = 0;
    bool preciseMotionVectors_ = false;
    Array<PlumeRendererParameterBinding> parameterBindings_;
    PlumeRendererParameterBinding enabledBinding_;
    PlumeRendererParameterBinding visibilityTagBinding_;
};

} // namespace rocks

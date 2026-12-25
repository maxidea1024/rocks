#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeLightLayoutSlot.h>
#include <Plume/PlumeRendererBindingContext.h>
#include <Plume/PlumeRendererColumn.h>
#include <Plume/PlumeRendererParameterBinding.h>

namespace rocks {

class PlumeDataSetLayout;
class PlumeLightRendererProperties;

// Light 렌더러 하나를 컴파일 결과 입자 layout으로 푼 결과다(UE CacheFromCompiledData — Docs/Design/
// Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.5절). Emitter 소스 모드면 binding이 모두
// 입자가 아니어서 매개변수 목록에 가고 LightId 열은 없다(값 읽기는 PU7c).
//
// 사용 예:
//   PlumeLightLayout layout(allocator);
//   if (auto built = layout.Build(light, emitter.particleLayout, context, label); !built) { ... }
//   const PlumeRendererColumn& radius = layout.Column(PlumeLightLayoutSlot::Radius);
//
// 수명: 문자열은 allocator에서 빌린다.
class ROCKS_PLUME_API PlumeLightLayout {
public:
    explicit PlumeLightLayout(Allocator& allocator) noexcept;

    // light의 binding을 layout에서 찾는다. 규칙은 Sprite layout과 같다(PUD200). LightId는
    // Particles.UniqueID 고정이다(Particles 소스 모드만). 다시 부르면 앞 결과를 지운다.
    //
    // 오류: OutOfMemory, 엔진 타입 등록 오류(binding 타입 찾기 — PlumeTypeRegistry::Find). 오류면
    // 모든 자리가 비고 목록이 빈 상태로 돌아간다.
    Result<void> Build(const PlumeLightRendererProperties& light,
                       const PlumeDataSetLayout& particles,
                       const PlumeRendererBindingContext& context, StringView label) noexcept;

    // 자리의 열이다. Enabled·VisibilityTag·LightId는 int32 열 번호다.
    const PlumeRendererColumn& Column(PlumeLightLayoutSlot slot) const noexcept;

    // 입자가 아닌 값에 묶인 자리다(slot은 PlumeLightLayoutSlot 값). 다음 Build나 이동 전까지만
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
    Result<void> BuildColumns(const PlumeLightRendererProperties& light,
                              const PlumeDataSetLayout& particles,
                              const PlumeRendererBindingContext& context,
                              StringView label) noexcept;

    PlumeRendererColumn columns_[PlumeLightLayoutSlotCount];
    Array<PlumeRendererParameterBinding> parameterBindings_;
    PlumeRendererParameterBinding enabledBinding_;
};

} // namespace rocks

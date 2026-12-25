#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeMeshLayoutSlot.h>
#include <Plume/PlumeRendererBindingContext.h>
#include <Plume/PlumeRendererColumn.h>
#include <Plume/PlumeRendererParameterBinding.h>

namespace rocks {

class PlumeDataSetLayout;
class PlumeMeshRendererProperties;

// Mesh 렌더러 하나를 컴파일 결과 입자 layout으로 푼 결과다(UE CacheFromCompiledData — Docs/Design/
// Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.5절). UE의 CustomSorting 있음·없음 두
// layout은 GPU 정렬 차이라 CPU에는 하나다.
//
// 사용 예:
//   PlumeMeshLayout layout(allocator);
//   if (auto built = layout.Build(mesh, emitter.particleLayout, context, label); !built) { ... }
//   const uint32 meshIndex = layout.MeshIndexColumn(); // FU13c meshIndexAttribute
//
// 수명: 문자열은 allocator에서 빌린다.
class ROCKS_PLUME_API PlumeMeshLayout {
public:
    explicit PlumeMeshLayout(Allocator& allocator) noexcept;

    // mesh의 binding을 layout에서 찾는다. 규칙은 Sprite layout과 같다(PUD200). 이전 자리는 정밀
    // motion vector일 때만 채운다. 다시 부르면 앞 결과를 지운다.
    //
    // 오류: OutOfMemory, 엔진 타입 등록 오류(binding 타입 찾기 — PlumeTypeRegistry::Find). 오류면
    // 모든 자리가 비고 목록이 빈 상태로 돌아간다.
    Result<void> Build(const PlumeMeshRendererProperties& mesh, const PlumeDataSetLayout& particles,
                       const PlumeRendererBindingContext& context, StringView label) noexcept;

    const PlumeRendererColumn& Column(PlumeMeshLayoutSlot slot) const noexcept;

    // 보이기 tag int32 열이다(없으면 PlumeNoColumn).
    uint32 VisibilityTagColumn() const noexcept {
        return visibilityTagColumn_;
    }

    // 메시 번호 int32 열이다(없으면 PlumeNoColumn — FU13c meshIndexAttribute).
    uint32 MeshIndexColumn() const noexcept {
        return meshIndexColumn_;
    }

    // 열을 찾은 dynamic parameter 자리마다 네 성분 bit다(PUD201).
    uint32 MaterialParamValidMask() const noexcept {
        return materialParamValidMask_;
    }

    bool PreciseMotionVectors() const noexcept {
        return preciseMotionVectors_;
    }

    // 입자가 아닌 값에 묶인 자리다(slot은 PlumeMeshLayoutSlot 값, 보이기 tag·메시 번호는
    // PlumeMeshLayoutSlotCount·+1). 다음 Build나 이동 전까지만 유효하다.
    Span<const PlumeRendererParameterBinding> ParameterBindings() const noexcept {
        return parameterBindings_.View();
    }

    // 렌더러 enabled binding이 입자가 아닌 값이면 그 이름·타입이다(slot 0, 이름이 비었으면 없음 —
    // 입자 binding은 무시, Docs/Design/Plume/10-Renderers/10.16-Pu7cLightGather.ko.md 10.16.5절).
    // 다음 Build나 이동 전까지만 유효하다.
    const PlumeRendererParameterBinding& EnabledBinding() const noexcept {
        return enabledBinding_;
    }

    // 매개변수 목록에서 보이기 tag·메시 번호 binding을 가리키는 slot 값이다.
    static constexpr uint32 VisibilityTagParameterSlot = PlumeMeshLayoutSlotCount;
    static constexpr uint32 MeshIndexParameterSlot = PlumeMeshLayoutSlotCount + 1;

private:
    void Reset() noexcept;
    Result<void> BuildColumns(const PlumeMeshRendererProperties& mesh,
                              const PlumeDataSetLayout& particles,
                              const PlumeRendererBindingContext& context,
                              StringView label) noexcept;

    PlumeRendererColumn columns_[PlumeMeshLayoutSlotCount];
    uint32 visibilityTagColumn_ = PlumeNoColumn;
    uint32 meshIndexColumn_ = PlumeNoColumn;
    uint32 materialParamValidMask_ = 0;
    bool preciseMotionVectors_ = false;
    Array<PlumeRendererParameterBinding> parameterBindings_;
    PlumeRendererParameterBinding enabledBinding_;
};

} // namespace rocks

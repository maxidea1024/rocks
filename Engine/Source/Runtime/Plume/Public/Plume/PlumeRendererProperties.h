#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Plume/PlumeAttributeBinding.h>
#include <Plume/PlumeBoundsCalculator.h>
#include <Plume/PlumeRendererBindingContext.h>
#include <Plume/PlumeRendererMotionVectorSetting.h>
#include <Plume/PlumeRendererSourceMode.h>

namespace rocks {

class PlumeLightRendererProperties;
struct PlumeRendererBoundsInput;
struct PlumeRendererBoundsNames;
class PlumeMeshRendererProperties;
class PlumeRibbonRendererProperties;
class PlumeSpriteRendererProperties;

// 이미터 렌더러 설정의 추상 기반이다(Docs/Design/Plume/10-Renderers.ko.md 10.2절, 10-Renderers/
// 10.12-Pu6SpriteRenderer.ko.md 10.12.2절, 10.14-Pu7RibbonMeshLight.ko.md 10.14.2절, UE
// UNiagaraRendererProperties). 이미터 버전의 하위 객체로 산다. 구체 렌더러는 sprite(PU6)·ribbon·
// mesh·light(PU7)·나머지(PU15)이고 platforms는 PU12다.
//
// 가상 함수는 컴파일 요청(binding 이름 — 10.12.4절)과 실행 설정(경계 서술 — 10.12.5절)이 부른다.
//
// 사용 예(Collect 함수):
//   Array<String> names(allocator);
//   PlumeRendererBindingContext context{"Fire", renderDefaults};
//   if (renderer.enabled) {
//       if (auto bound = renderer.CollectBoundAttributes(context, names); !bound) { return bound; }
//   }
//   // names에 "Particles.Position"·"User.Tint" 같은 풀린 이름이 더해진다(겹침은 거르지 않음).
//
// 스레드: 자산 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_PLUME_API PlumeRendererProperties : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeRendererProperties(Allocator& allocator) noexcept;

    virtual ~PlumeRendererProperties() noexcept = default;

    // 렌더러가 무엇을 그리는가다(UE GetCurrentSourceMode). 기반은 Particles다.
    virtual PlumeRendererSourceMode SourceMode() const noexcept;

    // 경계 계산 서술을 out에 쓴다. 값은 서술을 냈는가다(거짓이면 UE CreateBoundsCalculator가 null
    // — 10.14.6절). 열 이름이 필요한 서술(Light)은 이름을 names에 두고 out이 그것을
    // 가리킨다(names를 옮기면 PlumeRendererBoundsNames::Apply로 다시 가리킨다). 기반은 거짓이다.
    // enabled는 보지 않는다(부르는 쪽이 켜진 렌더러만 부른다). 오류: InvalidArgument(Mesh — 메시
    // 원소가 있는데 input.meshBounds가 null), OutOfMemory.
    virtual Result<bool> MakeBoundsCalculator(const PlumeRendererBoundsInput& input,
                                              PlumeBoundsCalculator& out,
                                              PlumeRendererBoundsNames& names) const noexcept;

    // 묶은 이름을 out 끝에 더한다(UE GetBoundAttributes — 풀린 완전한 이름, 겹침은 부르는 쪽이
    // 거른다). 기반은 enabledBinding만 본다. 오류: OutOfMemory.
    virtual Result<void> CollectBoundAttributes(const PlumeRendererBindingContext& context,
                                                Array<String>& out) const noexcept;

    // 정밀 motion vector가 필요로 하는 이전 값 이름을 out 끝에 더한다(UE GetAdditionalVariables).
    // 기반은 없다. 오류: OutOfMemory.
    virtual Result<void> CollectPreviousAttributes(const PlumeRendererBindingContext& context,
                                                   Array<String>& out) const noexcept;

    // Sprite 렌더러면 그 객체다(RTTI 없는 UE Cast 대응 — 실행 설정이 렌더러 종류별 layout을 만들 때
    // 쓴다). 기반은 nullptr이다.
    virtual const PlumeSpriteRendererProperties* AsSprite() const noexcept;
    // Ribbon·Mesh·Light 렌더러면 그 객체다(AsSprite와 같다). 기반은 nullptr이다.
    virtual const PlumeRibbonRendererProperties* AsRibbon() const noexcept;
    virtual const PlumeMeshRendererProperties* AsMesh() const noexcept;
    virtual const PlumeLightRendererProperties* AsLight() const noexcept;

    // 정밀 motion vector가 필요한가(UE NeedsPreciseMotionVectors — AutoDetect는 프로젝트 기본값).
    bool NeedsPreciseMotionVectors(const PlumeRendererBindingContext& context) const noexcept;

    // 끈 렌더러는 장면 표현을 만들지 않고 다듬기 씨앗·경계에도 빠진다(UE bIsEnabled).
    ROCKS_PROPERTY() bool enabled = true;
    // 시스템 전체 렌더러 그리기 순서 힌트다(작은 값이 먼저 — UE SortOrderHint).
    ROCKS_PROPERTY() int32 sortOrderHint = 0;
    ROCKS_PROPERTY()
    PlumeRendererMotionVectorSetting motionVectorSetting =
        PlumeRendererMotionVectorSetting::AutoDetect;
    // cull proxy가 이 렌더러를 쓰는가(UE bAllowInCullProxies — PU12).
    ROCKS_PROPERTY() bool allowInCullProxies = true;
    // 렌더러를 켜고 끄는 bool 값 binding이다(UE RendererEnabledBinding — 실행 중 읽기 PU6c).
    ROCKS_PROPERTY() PlumeAttributeBinding enabledBinding;
#if ROCKS_WITH_EDITOR_DATA
    // 편집기 디버그 그리기(UE bDebugDrawEnabled — PU17).
    ROCKS_PROPERTY(EditorOnly) bool debugDrawEnabled = false;
    // enabledBinding의 풀린 static 값 사본이다(Docs/Design/Plume/10-Renderers/
    // 10.19-Pu6dMaterialContract.ko.md 10.19.4.4절 — UE에는 없는 칸). 저장 태그 hook과 쿠킹
    // 처리기가 렌더러 쿠킹 제외를 이 칸으로 판정하고, 처리기가 컴파일 값과 견준다. 풀리지 않으면
    // 비어 있다. 채우는 길은 PlumeRefreshRendererStaticValues(PlumeCook)다.
    ROCKS_PROPERTY(EditorOnly) Optional<bool> resolvedStaticEnabled;
#endif
};

} // namespace rocks

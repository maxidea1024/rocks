#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Curves/TangentCurve.h>
#include <Meta/Annotations.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <WorldIntegration/Components/MaterialBillboardElement.h>

namespace rocks {

struct ComponentAssetReady;

// 카메라를 보는 사각형 여러 장을 머티리얼로 그리는 컴포넌트다(UE UMaterialBillboardComponent —
// Docs/Design/EngineRuntime 48장). 빛 번짐, 먼 불빛, 표시판에 쓴다. 그림은 컴포넌트의 회전과
// scale을 따르지 않는다. 겹친 반투명 사각형은 목록의 뒤가 위에 온다. 기본은 충돌이 없고 그림자를
// 던지지 않는다.
//
// 아직 그려지지 않는다(48.6절 MB2가 렌더 장면에 잇는다). 그때까지 편집기의 더하기 목록에서 숨긴다.
//
// 사용 예:
//   auto lamp = world.AddComponent<MaterialBillboardComponent>(actor);
//   world.With<MaterialBillboardComponent>(lamp.Value(), [&](auto& value) noexcept {
//       MaterialBillboardElement glow(allocator);
//       (void)glow.material.TryAssign(glowMaterial, {});
//       (void)value.AddElement(glow);
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Material Billboard", Category = "Rendering", HiddenInPicker)
class ROCKS_WORLDINTEGRATION_API MaterialBillboardComponent : public PrimitiveComponent {
    ROCKS_GENERATED_BODY()

public:
    // 요소 수의 상한이다(렌더러의 물체 하나가 받는 머티리얼 수). elements_의 MaxElements와 같다.
    static constexpr usize MaxElementCount = 64;
    static constexpr const char* BillboardCollisionProfileName = "NoCollision";

    explicit MaterialBillboardComponent(Allocator& allocator) noexcept;

    StringView DefaultCollisionProfileName() const noexcept override {
        return StringView(BillboardCollisionProfileName);
    }

    // 그리는 순서의 요소다.
    Span<const MaterialBillboardElement> Elements() const noexcept {
        return elements_.View();
    }

    // 요소를 모두 바꾼다(UE SetElements). 오류(값은 그대로다): 요소의 CheckValues,
    // MaxElementCount를 넘으면 CapacityExceeded, 할당 실패.
    Result<void> SetElements(Span<const MaterialBillboardElement> elements) noexcept;

    // 요소를 끝에 더한다(UE AddElement). 오류는 SetElements와 같다.
    Result<void> AddElement(const MaterialBillboardElement& element) noexcept;

    // 요소 index의 머티리얼이다(UE GetMaterial). 없는 번호면 null이다.
    const SoftObjectRef<MaterialBase>* ElementMaterial(usize index) const noexcept;

    // 요소 index의 머티리얼을 바꾼다(UE SetMaterial). 지금과 같으면 아무것도 하지 않는다. 오류(값은
    // 그대로다): 없는 번호나 잘못된 참조면 InvalidArgument, 할당 실패.
    Result<void> SetElementMaterial(usize index,
                                    const SoftObjectRef<MaterialBase>& material) noexcept;

    // 읽은 크기 커브와 불투명도 커브다. 커브를 정하지 않았거나 아직 읽지 못했으면 null이고, 배율은
    // 1이다. 다음에 요소나 등록 상태가 바뀔 때까지 유효하다.
    const TangentCurve* LoadedSizeCurve(usize index) const noexcept;
    const TangentCurve* LoadedOpacityCurve(usize index) const noexcept;

    // 그리는 요소의 크기를 미리 정할 수 없는지다(48.4절): 화면 기준 크기이거나, 크기 커브가 키의
    // 밖에서 계속 변한다.
    bool IsUnbounded() const noexcept;

    // 그리는 요소를 모두 담는 공의 반지름(cm)이다. 그릴 것이 없으면 0이다. IsUnbounded면 쓰지
    // 않는다.
    double BillboardRadius() const noexcept;

    // 원점을 중심으로 하는 공과 그 상자다. 회전과 scale을 곱하지 않는다. IsUnbounded면 월드의 끝에
    // 닿는 상자다. UE는 크기 커브와 모서리를 넣지 않고 scale을 곱해, 보이는 그림을 지운다.
    ComponentBounds CalcBounds(const Transform& world) const noexcept override;

    // 아직 읽지 않은 크기 커브를 source에 물은 CalcBounds다(FloatCurveBoundsData). 답을 하나도 받지
    // 못하면 거짓이다.
    bool TryBoundsFromAssets(const Transform& world, ComponentAssetBoundsSource& source,
                             ComponentBounds& bounds) const noexcept override;

protected:
    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    // 요소마다 커브 둘의 자리다. slot은 ComponentBillboardCurveAssetSlotFirst + 번호다.
    static constexpr usize CurvesPerElement = 2;

    // 요청한 커브와 읽은 사본이다.
    struct CurveSlot {
        explicit CurveSlot(Allocator& allocator) noexcept : curve(allocator) {
        }

        AssetId requested;
        TangentCurve curve;
        bool loaded = false;
    };

    // 그리는 요소를 모두 담는 크기다.
    struct Extent {
        double radius = 0.0;
        bool unbounded = false;
        // source가 답한 커브가 있는지다.
        bool answered = false;
    };

    // source가 null이면 읽은 커브만 쓴다.
    Extent Measure(ComponentAssetBoundsSource* source) const noexcept;
    static ComponentBounds BoundsAt(const Vec3d& origin, const Extent& extent) noexcept;
    // elements_의 Apply다.
    void OnElementsAssigned() noexcept;
    // 커브의 요청을 지금 요소에 맞춘다. 등록할 때와 등록된 동안만 부른다. 같은 커브면 읽은 사본을
    // 그대로 두고, 요소의 번호가 바뀐 커브는 새로 읽을 때까지 옛 사본을 쓴다.
    void SyncCurves() noexcept;
    void RequestCurve(usize index, const SoftObjectRef<FloatCurveAsset>& asset) noexcept;
    void ReleaseCurve(usize index) noexcept;
    // 요소의 커브 에셋이다(없는 번호면 null).
    const SoftObjectRef<FloatCurveAsset>* CurveAssetAt(usize index) const noexcept;
    const TangentCurve* LoadedCurveAt(usize index) const noexcept;
    static void OnCurveReady(const ComponentAssetReady& ready) noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnElementsAssigned", Name = "elements",
                   MaxElements = 64, Edit, Category = "Material Billboard",
                   Help = "Camera facing quads, in drawing order.")
    Array<MaterialBillboardElement> elements_;
    ROCKS_SETTER(AssignElements, elements_)

    ROCKS_NATIVE() Array<CurveSlot> curves_;
};

} // namespace rocks

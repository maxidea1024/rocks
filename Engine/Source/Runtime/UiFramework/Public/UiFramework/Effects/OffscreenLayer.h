#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Text/Name.h>
#include <UiCore/Declarative.h>

#include <UiCore/WidgetSurface.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Effects/SurfaceContentCapture.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Materials/MaterialBrush.h>

namespace rocks::ui {

// 자식의 그리기 결과를 텍스처로 보관한다. 배치와 입력은 보관 중에도 실제 자식 트리를 사용한다.
// effect 머티리얼을 붙이면 보관 표면을 그 머티리얼로 합성한다(UE URetainerBox — Docs/Design/
// UiToolkit 41.14절).
//
// 사용 예:
//   auto ripple = MaterialBrush::TryCreate(renderer, rippleDesc, allocator);
//   layer->SetEffectMaterial(ripple.Value());   // 텍스처 파라미터가 하나면 이름 없이 된다
//   layer->SetTextureParameter(names.TryIntern("Surface").Value());   // 둘 이상이면 이름을 준다
class ROCKS_UIFRAMEWORK_API OffscreenLayer final : public SizeBox, public WidgetSurface {
    ROCKS_UI_ELEMENT(OffscreenLayer, SizeBox)

public:
    struct Args {
        ElementChild content{};
        uint32 phase = 0;
        uint32 phaseCount = 1;
        bool retainRendering = true;
        bool renderOnPhase = true;
        bool renderOnInvalidation = false;
        LinearColor effectTint{1, 1, 1, 1};
        SharedPtr<MaterialBrush> effectMaterial{};
        Name textureParameter{};
        ElementArgs common{};
    };

    // Build·Make로 중첩할 때 자식과 그리기 속성을 한 번에 연결한다.
    Result<void> Construct(Args&& args) noexcept;

    WidgetSurface* GetWidgetSurface() noexcept override;
    WidgetSurfaceKind SurfaceKind() const noexcept override;
    // 보관을 끄면 거짓이다(recorder가 타깃을 놓고 자손 표면을 바깥에 묶는다).
    bool WantsManagedSurface() const noexcept override;
    // 내용이 바뀔 때 다시 그리는 레이어는 안쪽 보관 표면·viewport의 새 그림도 따른다.
    bool FollowsInnerSurfaces() const noexcept override;
    SlotHandle ManagedSurface() const noexcept override;
    void SetManagedSurface(SlotHandle texture) noexcept override;

    explicit OffscreenLayer(Allocator& allocator) noexcept;
    // 연결한 텍스처 칸에 이 레이어가 넣은 표면 id가 남아 있으면 비운다(41.14절 3항).
    ~OffscreenLayer() noexcept;

    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;
    bool RemoveChild(Element& child) noexcept override;

    // 전체 주기 중 phase 프레임에 생략 가능한 캡처를 예약한다. 명시적 갱신은 즉시 허용한다.
    Result<void> SetPhase(uint32 phase, uint32 count) noexcept;

    // 보관 여부다(UE URetainerBox bRetainRender). 기본은 참이다. 끄면 텍스처를 놓고 자식을 창에
    // 바로 그린다: effect 머티리얼·색을 쓰지 않고 레이어 경계로 자르지도 않는다. 다시 켜면 첫
    // 캡처부터 한다. 효과를 끄고 견주거나, 매 프레임 바뀌는 동안 캡처 비용을 없앨 때 쓴다.
    void SetRetainRendering(bool retain) noexcept;
    bool IsRetainRendering() const noexcept;

    // 언제 다시 그릴지다(UE URetainerBox RenderOnPhase·RenderOnInvalidation). 둘 다 켜면 어느
    // 한쪽이 맞을 때, 둘 다 끄면 RequestRender와 모양 변경(크기·배율·물려받은 색·비활성·테마) 때만
    // 다시 그린다. UE는 만들 때만 정하지만 여기서는 실행 중에 바꿀 수 있고, 바꾸면 한 번 다시
    // 그린다.
    //   onPhase: SetPhase의 차례인 프레임마다 그린다(기본 참 — 주기 1이면 매 프레임).
    //   onInvalidation: 자식의 그림·배치가 바뀌었거나, 매 프레임 그리는 자식(SetVolatile)이 있거나,
    //                   안쪽 보관 표면·viewport가 새로 그려진 프레임에 그린다(기본 거짓).
    //
    // 사용 예(바뀔 때만 다시 그리는 넓은 화면):
    //   layer->SetRenderRules(false, true);
    void SetRenderRules(bool onPhase, bool onInvalidation) noexcept;
    bool RendersOnPhase() const noexcept;
    bool RendersOnInvalidation() const noexcept;

    bool NeedsCapture(uint64 frame) const noexcept override;
    Result<void> SetEffectTint(LinearColor tint) noexcept;
    void RequestRender() noexcept;
    // 자식을 타깃 좌표(로컬 × SurfaceScale)로 기록한다. 창 테마(FindTheme), 마지막 OnPaint가 본
    // 물려받은 전경색·비활성, output의 벡터 brush resolver·프레임 시각으로 기록한다(창에 직접 그린
    // 자식과 같게 — Docs/Design/UiToolkit 45.7절 SH-F1). 비활성 효과는 기록에 들어가므로 합성
    // 상자에는 다시 곱하지 않는다. 성공적으로 그린 뒤 SetRetainedTexture로 게시한다.
    Result<void> RecordContent(PaintList& output) const noexcept override;
    // DPI·배치 배율(layout)을 1/16 단위로 맞춘 값이다(배율 2 창에서도 보관 내용이 선명하다). 긴 변
    // 상한 MaxSurfacePixels를 넘지 않게 낮춘다.
    float SurfaceScale() const noexcept override;
    void SetRetainedTexture(SlotHandle texture) noexcept;

    // effect 머티리얼이다(UE SRetainerWidget::SetEffectMaterial). 보관 표면을 그 머티리얼의 텍스처
    // 파라미터 런타임 칸에 넣고 머티리얼로 합성한다. null은 효과를 뗀다. 같은 brush면 아무것도 하지
    // 않는다.
    // - 블렌드는 AlphaComposite여야 한다(표면이 premultiplied다). 다르면 Warning을 brush마다 한 번
    //   남기고 그대로 그린다.
    // - 연결할 파라미터를 못 찾으면 효과 없이 합성하고, 그 상태로 표면을 그릴 때 Warning을 남긴다
    //   (효과를 넣고 이름을 나중에 줘도 중간 상태로 경고하지 않는다).
    // - 표면 UV(TexCoord0·1)는 표면 내용이 찬 부분까지다(타깃이 크기 × 배율의 올림이라 끝이 1 texel
    //   안쪽일 수 있다). 비네트·와이프처럼 요소 위치로 효과를 계산하면 요소 로컬 0..1인
    //   TexCoord4를 쓴다.
    // - 한 brush는 레이어 하나가 쓴다(둘이 쓰면 칸 하나에 마지막 표면이 이긴다 — UE MID와 같다).
    //   그 칸에 직접 SetTexture하면 다음 연결(효과·이름·표면이 바뀔 때)까지 레이어는 모른다.
    // - 바꾸거나 떼면 옛 brush 칸에 이 레이어가 넣은 표면 id가 남았을 때만 비운다.
    void SetEffectMaterial(SharedPtr<MaterialBrush> brush) noexcept;
    const SharedPtr<MaterialBrush>& GetEffectMaterial() const noexcept {
        return effect_;
    }

    // 표면을 넣을 텍스처 파라미터 이름이다(UE SetTextureParameter). 머티리얼 파라미터 표와 같은
    // pool의 토큰이어야 한다(다르면 WrongContext Warning). None(기본)이면 Global Texture 파라미터가
    // 하나뿐일 때 그것을 쓴다 — 노이즈 맵 같은 텍스처 파라미터가 더 있으면 이름을 줘야 한다.
    void SetTextureParameter(Name parameter) noexcept;
    Name GetTextureParameter() const noexcept {
        return textureParameter_;
    }

    // effect 머티리얼로 합성하는지다(연결 성공 — 표면이 있으면 머티리얼 상자를 그린다).
    bool IsEffectBound() const noexcept {
        return effectBound_;
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

protected:
    Span<const SharedPtr<Element>> PaintChildren() const noexcept override;
    // 보관 텍스처로 그리는 동안에도 자식은 같은 자리에 보이므로 hit 대상이다(20.4절).
    Span<const SharedPtr<Element>> HitTestChildren() const noexcept override;
    // 표면 합성으로 그리는 동안에도 자식은 표면에 그려졌으므로 그 지연 요소를 넘긴다(48.3절 —
    // PaintChildren이 비어도 활성 자식).
    Span<const SharedPtr<Element>> DeferredPaintChildren() const noexcept override;

private:
    // 다시 캡처할지 가르는 값이다. 마지막 캡처와 다르면 위상과 상관없이 다시 캡처한다.
    struct CaptureKey {
        Vec2 size{};
        float scale = 0.0f;
        LinearColor foreground{1, 1, 1, 1};
        bool disabled = false;
        // 창 테마의 주소·revision이다(FindTheme — 비교에만 쓰고 읽지 않는다). 테마 값이 바뀌면
        // revision이 바뀐다(Application 계약).
        const ThemeColors* theme = nullptr;
        uint64 themeRevision = 0;

        bool operator==(const CaptureKey&) const noexcept = default;
    };

    CaptureKey CurrentKey() const noexcept;
    // 지금 자식 기록에 쓸 값이다.
    SurfaceContentState ContentState() const noexcept;
    // 자식의 그림이 마지막 캡처와 다른지다(매 프레임 항목이 있으면 늘 참).
    bool ContentChanged() const noexcept;
    // 창에 표면을 합성하는지다. 아니면 자식을 바로 그린다.
    bool ComposesSurface() const noexcept;
    // 내용이 찬 표면 화소 크기(크기 × 배율)다. 타깃은 이것의 올림이라, 그리기는 찬 부분(uvEnd)만
    // 쓴다.
    Vec2 SurfaceContentPixels() const noexcept;

    // effect 머티리얼의 연결 칸을 찾는다(41.14절 3항). count는 이름 없을 때 센 Texture 파라미터
    // 수다.
    Result<uint32> FindEffectSlot(const MaterialBrush& brush, uint32& count) const noexcept;
    // 지금 효과·이름·표면으로 칸을 채운다.
    void BindEffect() noexcept;
    // 연결 칸에 이 레이어가 넣은 표면 id가 남았으면 비운다(best-effort).
    void ReleaseEffectSlot() noexcept;
    // 연결 실패를 그리기 때 한 번 알린다(열쇠는 brush 정체·이름).
    void ReportBindFailure() const noexcept;
    void ReportBlend() noexcept;

    LinearColor effectTint_{1, 1, 1, 1};
    SharedPtr<MaterialBrush> effect_;
    Name textureParameter_{};
    // 연결 칸과 거기 마지막으로 넣은 표면 id다.
    uint32 effectSlot_ = 0;
    SlotHandle boundTexture_{};
    bool effectBound_ = false;
    bool effectSlotValid_ = false;
    // 마지막 칸 찾기 실패와 그때 센 Texture 파라미터 수다(그리기 때 Warning).
    ErrorCode bindError_ = ErrorCode::None;
    uint32 bindCount_ = 0;
    // Warning 한 번 열쇠다(brush 정체·이름 — 41.14절 3·4·5항).
    mutable WeakPtr<MaterialBrush> bindReportedBrush_;
    mutable Name bindReportedName_{};
    WeakPtr<MaterialBrush> sendReportedBrush_;
    WeakPtr<MaterialBrush> blendReportedBrush_;
    mutable WeakPtr<MaterialBrush> deadReportedBrush_;
    // 자식 전용 기록과 마지막 캡처의 비교다.
    mutable SurfaceContentCapture capture_;
    // 마지막 OnPaint가 본 물려받은 전경색·비활성이다. 첫 캡처는 기본값이고 다음 프레임에 맞춘다
    // (45.6절 4항과 같다). 테마는 기록 때마다 창에서 찾는다(FindTheme).
    mutable LinearColor paintForeground_{1, 1, 1, 1};
    mutable bool paintDisabled_ = false;
    mutable CaptureKey capturedKey_{};
    // 마지막 캡처와 같다고 확인한 자식의 그리기 계획·그림 revision이다.
    mutable uint64 checkedPlan_ = 0;
    mutable uint64 checkedPaint_ = 0;
    SlotHandle retained_{};
    uint32 phase_ = 0;
    uint32 phaseCount_ = 1;
    bool requested_ = true;
    bool retainRendering_ = true;
    bool renderOnPhase_ = true;
    bool renderOnInvalidation_ = false;
};

} // namespace rocks::ui

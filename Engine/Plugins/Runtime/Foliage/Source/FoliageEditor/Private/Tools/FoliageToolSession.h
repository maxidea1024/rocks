#pragma once

#include "FoliageBrushStroke.h"
#include "FoliageEditActions.h"
#include "FoliageLassoStroke.h"
#include "FoliagePaletteActions.h"
#include "FoliageSelectionGizmo.h"
#include "FoliageToolContext.h"
#include "FoliageToolInput.h"
#include "FoliageToolKind.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <FoliageEditor/FoliageEditorControlType.h>
#include <FoliageTools/Surface/FoliageSurfaceHit.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 식생 모드가 켜진 동안의 도구다(Docs/Design/Foliage 11.7절, 11.8절). 화면을 모르고 광선과 눌린
// 키만 받는다. 화면의 일은 FoliageEditorMode가 한다.
//
// 사용 예:
//   auto session = FoliageToolSession::Make(Move(parts));
//   session.Value()->SetTool(FoliageToolKind::Paint);
//   if (session.Value()->Press(ray, input)) { // 왼쪽 버튼을 눌렀다
//       session.Value()->Tick(input);         // 눌린 동안 Tick마다 한 번 찍는다
//       session.Value()->EndPress();          // 뗐다. 되돌리기 하나가 남는다
//   }
//
// 스레드: World의 게임 스레드 전용이다.
class FoliageToolSession final : public EnableSharedFromThis<FoliageToolSession> {
public:
    // 이보다 많이 채우려면 먼저 묻는다.
    static constexpr uint64 MaxUnaskedFill = 100000;

    // Make가 쓴다.
    explicit FoliageToolSession(FoliageToolContext::Parts&& parts) noexcept;
    // 열린 획은 되돌린다.
    ~FoliageToolSession();

    FoliageToolSession(const FoliageToolSession&) = delete;
    FoliageToolSession& operator=(const FoliageToolSession&) = delete;

    // 만들고, World에 놓인 타입을 읽기 시작한다. 오류: 할당 실패.
    static Result<SharedPtr<FoliageToolSession>> Make(FoliageToolContext::Parts&& parts) noexcept;

    FoliageToolKind Tool() const noexcept {
        return tool_;
    }

    // 누르고 있던 것은 끝낸다.
    void SetTool(FoliageToolKind tool) noexcept;

    const FoliageToolValues& Values() const noexcept {
        return context_.values;
    }

    // 범위로 자른다. 열린 획은 붓의 크기만 따른다.
    void SetValues(const FoliageToolValues& values) noexcept {
        context_.values = values.Clamped();
    }

    void SetControlType(FoliageEditorControlType type) noexcept {
        controlType_ = type;
    }

    // 지금 누르면 하나를 놓는지, 눌려 있으면 하나를 놓는 누름인지다. 붓의 크기와 밀도를 쓰지
    // 않는다.
    bool IsPlacingOne() const noexcept;

    FoliageToolTypes& Types() noexcept {
        return context_.types;
    }

    FoliageEditActions& Actions() noexcept {
        return actions_;
    }

    FoliagePaletteActions& Palette() noexcept {
        return palette_;
    }

    FoliageSelectionGizmo& Gizmo() noexcept {
        return gizmo_;
    }

    const FoliageSelection& Selection() const noexcept {
        return context_.selection->current;
    }

    // --- 붓을 끄는 도구의 누름

    // 받으면 참이다. 닿은 면이 없으면 거짓이라, 부르는 쪽이 화면에서 집어 까닭을 알릴 수 있다.
    bool Press(const Ray<double>& ray, const FoliageToolInput& input) noexcept;
    // 누르지 않은 동안에도 눌린 키가 바뀌면 부른다. 압력은 보지 않는다. 보일 붓이 달라진다.
    void SetHeld(const FoliageToolInput& input) noexcept;
    // 찍는 것은 다음 Tick이다.
    void Drag(const Ray<double>& ray, const FoliageToolInput& input) noexcept;
    // 기록하고 끝낸다.
    void EndPress() noexcept;
    // 누르고 있던 것이나 gizmo로 끌던 것을 되돌린다. 그런 것이 없으면 Select와 Lasso에서 고른 것을
    // 비운다. 할 것이 없으면 거짓이다.
    bool Cancel() noexcept;

    // 열려 있는 것을 기록하고 끝내고, 기다리던 일(바닥에 붙이기, 틀린 것 찾기)은 버린다. 모드가
    // 꺼지거나 Tryout이 시작할 때 부른다.
    void Suspend() noexcept;

    bool IsPressed() const noexcept {
        return isPressed_;
    }

    // --- 화면에서 집는 도구의 클릭

    // 화면에서 집은 것이다. component가 null이면 빈 곳이다. 붓을 끄는 도구면 면을 찾지 못한
    // 까닭을 알린다.
    void Pick(ObjectHandle component, int32 instance, const FoliageToolInput& input) noexcept;

    // --- 되풀이

    // input은 지금 눌린 키다. 압력은 보지 않는다.
    void Tick(const FoliageToolInput& input) noexcept;
    bool NeedsTick() const noexcept;

    // 레벨의 되돌리기 기록에 일어난 일이다. 식생이 바뀌었을 수 있으면 참이다. 바꾸는 도중에 불려도
    // 되도록 World를 읽지 않는다.
    bool OnTransactionEvent(editor::TransactionEventKind kind) noexcept;

    // 에셋 패키지가 바뀌었다. 비면 무엇인지 모른다. 다음 Tick에 그 타입의 값을 다시 읽는다.
    void OnPackagesChanged(Span<const AssetId> packages) noexcept {
        context_.types.Reread(packages);
    }

    // ray에 보일 붓의 자리다. 보일 붓이 없는 도구거나 닿은 면이 없으면 비움이다.
    Optional<FoliageSurfaceHit> FindBrush(const Ray<double>& ray) const noexcept;
    // 보일 붓의 반지름(cm)이다.
    double ShownBrushRadius() const noexcept;

private:
    bool AcceptsControl(bool isControl) const noexcept;
    void StampLasso() noexcept;
    void RefreshTypes() noexcept;
    void PickPlant(ObjectHandle component, int32 instance, bool toggles) noexcept;
    void PickActor(ObjectHandle component, int32 instance, bool isErasing) noexcept;

    FoliageToolContext context_;
    FoliageBrushStroke brush_{context_};
    FoliageLassoStroke lasso_{context_};
    FoliageSelectionGizmo gizmo_{context_};
    FoliageEditActions actions_{context_};
    FoliagePaletteActions palette_{context_};
    FoliageToolKind tool_ = FoliageToolKind::Paint;
    FoliageEditorControlType controlType_ = FoliageEditorControlType::IgnoreCtrl;
    // 누른 뒤 획이 끝났어도 뗄 때까지 참이다.
    bool isPressed_ = false;
    // 팔레트나 놓인 식생이 바뀌었을 수 있다. 다음 Tick에 목록과 놓인 수를 맞춘다.
    bool isTypeListStale_ = false;
    Ray<double> ray_{};
    FoliageToolInput input_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

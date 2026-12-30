#pragma once

#include <Animation/AnimationClip.h>
#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Curves/TangentCurve.h>
#include <Localization/Text.h>
#include <ToolElements/Curves/CurveKeyRef.h>
#include <ToolElements/Curves/TangentCurveSource.h>

namespace rocks::editor {

// Curve Editor가 고치는 커브 하나다(Docs/Design/AnimationComposition 13.16.9절). 커브의 사본을
// 화면에 보이고, 화면이 사본을 고치면 알린다. 에셋에 쓰는 것은 받는 쪽의 일이다.
//
// 사용 예:
//   auto curve = UniquePtr<AnimationCurveEditorCurve>::TryMake(allocator, allocator, number,
//   onEdited); (void)curve.Value()->SetValue(draft.Curve(index));
//   (void)view->AddCurve(curve.Value()->Source());
//
// UI 스레드 전용이다.
class AnimationCurveEditorCurve final {
public:
    using EditedHandler = Delegate<void(AnimationCurveEditorCurve&)>;

    // number는 AnimationCurveEditing::CurveNumber다.
    AnimationCurveEditorCurve(Allocator& allocator, uint32 number,
                              EditedHandler&& onEdited) noexcept;

    AnimationCurveEditorCurve(const AnimationCurveEditorCurve&) = delete;
    AnimationCurveEditorCurve& operator=(const AnimationCurveEditorCurve&) = delete;

    uint32 Number() const noexcept {
        return number_;
    }

    // 사본을 value에 맞춘다. 앞에 준 것과 같고 그 뒤에 고치지 않았으면 아무 일도 하지 않는다. 키가
    // 같으면 화면이 고른 키도 남는다. 실패하면 사본은 그대로다.
    Result<void> SetValue(const SharedPtr<const ClipCurve>& value) noexcept;
    // 이름이나 색이 바뀌었으면 참이다.
    bool SetLook(Text&& name, const LinearColor& color) noexcept;
    void SetReadOnly(bool isReadOnly) noexcept;

    const TangentCurve& Copy() const noexcept {
        return copy_;
    }

    const Text& Name() const noexcept {
        return source_.Name();
    }

    LinearColor Color() const noexcept {
        return source_.Color();
    }

    ui::CurveSource& Source() noexcept {
        return source_;
    }

    // 화면이 준 번호다. None이면 화면에 없다.
    ui::CurveId shown = ui::CurveId::None;
    // 지금의 편집 묶음에서 고쳤는지다.
    bool isEdited = false;

private:
    class CopySource final : public ui::TangentCurveSource {
    public:
        CopySource(Allocator& allocator, AnimationCurveEditorCurve& owner) noexcept;

        const Text& Name() const noexcept override {
            return name;
        }

        LinearColor Color() const noexcept override {
            return color;
        }

        Text name{};
        LinearColor color = LinearColor::White();

    protected:
        void OnChanged(ui::EditChange change) noexcept override;

    private:
        AnimationCurveEditorCurve& owner_;
    };

    uint32 number_ = 0;
    EditedHandler onEdited_;
    TangentCurve copy_;
    // 사본을 마지막으로 맞춘 값이다. 화면이 사본을 고치면 비운다.
    SharedPtr<const ClipCurve> value_{};
    // copy_를 빌린다.
    CopySource source_;
};

} // namespace rocks::editor

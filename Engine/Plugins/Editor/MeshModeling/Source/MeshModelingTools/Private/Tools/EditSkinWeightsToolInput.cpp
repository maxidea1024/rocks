#include "../MeshModelingToolsLog.h"
#include "EditSkinWeightsTool.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportKey.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <Localization/Loc.h>
#include <MeshModelingTools/MeshToolContext.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.generated.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.h>

// 누르기, 붓의 키, B 끌기다(Docs/Design/MeshModeling 6.2절).
namespace rocks::editor {

namespace edit_skin_weights_input_file {

constexpr float KeyRadiusFactor = 1.1f;
constexpr float SmallestRadius = 0.01f;
constexpr float LargestRadius = 1000.0f;
constexpr float KeyStep = 0.02f;
// B 끌기에서 논리 픽셀 하나의 몫이다. 반지름은 맞은 거리에 비례한다.
constexpr double RadiusPerPixel = 0.001;
constexpr double StrengthPerPixel = 0.005;

constexpr StringView StrokeTitle = "Paint Skin Weights";
constexpr StringView RadiusTitle = "Change Brush Radius";
constexpr StringView StrengthTitle = "Change Brush Strength";
constexpr StringView FalloffTitle = "Change Brush Falloff";
constexpr StringView AdjustTitle = "Change Brush";

constexpr TextLiteral AdjustRadiusText =
    Loc("MeshTool.EditSkinWeights.AdjustRadius", "Radius: {Value, number}");
constexpr TextLiteral AdjustStrengthText =
    Loc("MeshTool.EditSkinWeights.AdjustStrength", "Strength: {Value, number}");

} // namespace edit_skin_weights_input_file

using namespace edit_skin_weights_input_file;

// --- 맞히기

bool EditSkinWeightsTool::FollowSurface() noexcept {
    const uint64 revision = hasSurface_ ? surfaceRevision_ : 0;
    auto read = context_->ReadShownPositions(revision, shownPositions_, movedVertices_);
    if (!read) {
        // 아직 그리지 않았다. 사용자가 본 것이 없으므로 맞은 것도 없다.
        return false;
    }

    if (!hasSurface_) {
        if (auto built = surface_.Build(painter_.Mesh(), shownPositions_.View()); !built) {
            Log::Warning(LogMeshModeling,
                         "The brush could not read the surface of the mesh: {Error}",
                         ErrorCodeName(built.Error()));
            return false;
        }

        hasSurface_ = true;
    } else if (read.Value() != surfaceRevision_) {
        surface_.Move(movedVertices_.View(), shownPositions_.View());
    }

    surfaceRevision_ = read.Value();
    return true;
}

Optional<MeshBrushHit> EditSkinWeightsTool::Trace(const EditorViewportPointer& pointer) noexcept {
    EditorPreviewViewport* const viewport = context_->Viewport();
    if (viewport == nullptr || !FollowSurface()) {
        return {};
    }

    const EditorViewportView& view = viewport->View();
    const auto projection =
        EditorViewportProjection::Make(view.Navigation().Camera(), view.PixelSize());
    if (!projection) {
        return {};
    }

    const Ray<double> ray = projection->PixelToRay(pointer.pixel);
    return surface_.Trace(ray.origin, ray.direction);
}

void EditSkinWeightsTool::MoveBrush(const EditorViewportPointer& pointer) noexcept {
    // 메시를 벗어나면 마지막 자리에 남는다.
    if (const Optional<MeshBrushHit> hit = Trace(pointer); hit) {
        brush_ = hit;
        context_->RequestUpdate();
    }
}

// --- 누르기

bool EditSkinWeightsTool::OnPress(const EditorViewportPointer& pointer) noexcept {
    if (pointer.button != EditorViewportButton::Left || pointer.modifiers.alt ||
        pointer.modifiers.super) {
        return false;
    }

    EndKeyGesture();
    pending_ = {};
    pendingHover_ = {};
    if (editingMode_ == EditSkinWeightsEditingMode::Mesh) {
        press_ = BeginSelect(pointer);
        return true;
    }

    FollowShift(pointer.modifiers.shift);
    if (isAdjustHeld_ && !pointer.modifiers.Any()) {
        press_ = BeginAdjust(pointer);
        return true;
    }

    press_ = BeginStroke(pointer);
    if (press_ == Press::Stroke) {
        StampAt(pointer);
    }

    return true;
}

void EditSkinWeightsTool::OnDrag(const EditorViewportPointer& pointer) noexcept {
    if (press_ == Press::Select) {
        // 한 프레임에 여러 번 와도 한 번만 고른다.
        pending_ = pointer;
        context_->RequestUpdate();
        return;
    }

    FollowShift(pointer.modifiers.shift);
    if (press_ == Press::Adjust) {
        Adjust(pointer);
    } else if (press_ == Press::Stroke) {
        // 한 프레임에 여러 번 와도 한 번만 찍는다.
        pending_ = pointer;
        context_->RequestUpdate();
    }
}

void EditSkinWeightsTool::OnRelease(const EditorViewportPointer& pointer) noexcept {
    if (press_ == Press::Select) {
        pending_ = pointer;
    } else if (press_ != Press::None) {
        FollowShift(pointer.modifiers.shift);
    }

    EndPress(false);
}

void EditSkinWeightsTool::OnPressLost() noexcept {
    EndPress(true);
}

void EditSkinWeightsTool::EndPress(bool isLost) noexcept {
    const Press ended = press_;
    if (ended == Press::Select) {
        EndSelect(isLost);
    } else if (ended == Press::Stroke) {
        if (pending_) {
            StampAt(*pending_);
        }

        FinishStroke(StrokeTitle);
    } else if (ended == Press::Adjust) {
        context_->ShowPointerText({}, {});
        context_->EndGesture();
    }

    pending_ = {};
    press_ = Press::None;
    context_->RequestUpdate();
}

void EditSkinWeightsTool::OnHover(const Optional<EditorViewportPointer>& pointer) noexcept {
    if (editingMode_ == EditSkinWeightsEditingMode::Mesh) {
        pendingHover_ = pointer;
        if (!pointer) {
            selector_.ClearHover();
        }

        context_->RequestUpdate();
    } else if (pointer && editingMode_ == EditSkinWeightsEditingMode::Brush) {
        FollowShift(pointer->modifiers.shift);
        MoveBrush(*pointer);
    }
}

void EditSkinWeightsTool::OnViewFocusLost() noexcept {
    // 뗌이 오지 않는다. 열린 제스처는 세션이 닫는다.
    gestureKey_ = {};
    isAdjustHeld_ = false;
    FollowShift(false);
}

// --- 키

bool EditSkinWeightsTool::OnKey(const EditorViewportKey& key) noexcept {
    if (editingMode_ != EditSkinWeightsEditingMode::Brush) {
        return false;
    }

    const input::Key code = key.key;
    if (code == input::Key::LeftShift || code == input::Key::RightShift) {
        FollowShift(key.down || key.modifiers.shift);
        return true;
    }

    if (code == input::Key::B) {
        if (key.down && key.modifiers.Any()) {
            return false;
        }

        const bool wasHeld = isAdjustHeld_;
        isAdjustHeld_ = key.down;
        return key.down || wasHeld;
    }

    if (code != input::Key::LeftBracket && code != input::Key::RightBracket) {
        return false;
    }

    if (!key.down) {
        const bool wasMine = gestureKey_ && *gestureKey_ == code;
        if (wasMine) {
            EndKeyGesture();
        }

        return wasMine;
    }

    // Shift만 누른 것은 이 도구의 키가 아니다.
    const EditorViewportModifiers& held = key.modifiers;
    if (held.alt || held.super || (held.shift && !held.control)) {
        return false;
    }

    ChangeByKey(key, code == input::Key::RightBracket);
    return true;
}

void EditSkinWeightsTool::ChangeByKey(const EditorViewportKey& key, bool increases) noexcept {
    const EditSkinWeightsToolSettings* const settings = Settings();
    if (settings == nullptr) {
        return;
    }

    const bool isRadius = !key.modifiers.control;
    const bool isFalloff = key.modifiers.shift;
    const StringView title = isRadius ? RadiusTitle : isFalloff ? FalloffTitle : StrengthTitle;
    // 누르고 있는 동안의 되풀이를 되돌리기 하나로 묶는다. 열지 못해도 값은 저마다 바뀐다.
    if (!context_->HasGesture() && context_->BeginGesture(title)) {
        gestureKey_ = key.key;
    }

    if (isRadius) {
        const EditSkinWeightsMode mode = settings->shownMode;
        const float now = settings->RadiusOf(mode);
        const float next =
            increases
                ? (now >= LargestRadius ? now : math::Min(now * KeyRadiusFactor, LargestRadius))
                : math::Max(now / KeyRadiusFactor, SmallestRadius);
        EditBrush(mode, "radius", next, title);
        return;
    }

    // Shift는 이 키의 일부이므로 Falloff는 패널에서 고른 방식의 것이다.
    const EditSkinWeightsMode mode = isFalloff ? settings->mode : settings->shownMode;
    const EditSkinWeightsBrush& brush = settings->BrushOf(mode);
    const float now = isFalloff ? brush.falloff : brush.strength;
    EditBrush(mode, isFalloff ? StringView("falloff") : StringView("strength"),
              math::Clamp(now + (increases ? KeyStep : -KeyStep), 0.0f, 1.0f), title);
}

void EditSkinWeightsTool::EndKeyGesture() noexcept {
    if (gestureKey_) {
        gestureKey_ = {};
        context_->EndGesture();
    }
}

void EditSkinWeightsTool::EditBrush(EditSkinWeightsMode mode, StringView member, float value,
                                    StringView title) noexcept {
    const EditSkinWeightsToolSettings* const settings = Settings();
    if (settings == nullptr) {
        return;
    }

    StringBuilder<32> field(context_->GetAllocator());
    const bool isShared = settings->linksRadius && member == "radius";
    auto done =
        isShared
            ? field.TryAppend(member)
            : field.TryAppendFormat("{}.{}", EditSkinWeightsToolSettings::BrushField(mode), member);
    if (done) {
        done = context_->EditSetting(field.View(), value, title);
    }

    if (!done) {
        Log::Warning(LogMeshModeling, "The brush could not be changed: {Error}",
                     ErrorCodeName(done.Error()));
    }

    context_->RequestUpdate();
}

// --- B 끌기

EditSkinWeightsTool::Press
EditSkinWeightsTool::BeginAdjust(const EditorViewportPointer& pointer) noexcept {
    const EditSkinWeightsToolSettings* const settings = Settings();
    const Optional<MeshBrushHit> hit = Trace(pointer);
    if (settings == nullptr || !hit) {
        return Press::Idle;
    }

    if (auto begun = context_->BeginGesture(AdjustTitle); !begun) {
        Log::Warning(LogMeshModeling, "The brush could not be changed: {Error}",
                     ErrorCodeName(begun.Error()));
        return Press::Idle;
    }

    brush_ = hit;
    adjustment_ = {.mode = settings->shownMode,
                   .pressed = pointer.pixel / static_cast<double>(pointer.dpiScale),
                   .radiusPerPixel = RadiusPerPixel * hit->distance};
    RestartAdjust(true, adjustment_.pressed);
    ShowAdjusted();
    return Press::Adjust;
}

void EditSkinWeightsTool::RestartAdjust(bool isRadius, const Vec2d& origin) noexcept {
    adjustment_.isRadius = isRadius;
    adjustment_.origin = origin;
    if (const EditSkinWeightsToolSettings* const settings = Settings(); settings != nullptr) {
        adjustment_.start = isRadius ? settings->RadiusOf(adjustment_.mode)
                                     : settings->BrushOf(adjustment_.mode).strength;
    }
}

void EditSkinWeightsTool::Adjust(const EditorViewportPointer& pointer) noexcept {
    const Vec2d now = pointer.pixel / static_cast<double>(pointer.dpiScale);
    const Vec2d moved = now - adjustment_.origin;
    if (adjustment_.isRadius) {
        const double radius = adjustment_.start + moved.x * adjustment_.radiusPerPixel;
        EditBrush(adjustment_.mode, "radius",
                  math::Clamp(static_cast<float>(radius), SmallestRadius, LargestRadius),
                  RadiusTitle);
    } else {
        // 화면의 y는 아래로 커진다.
        const double strength = adjustment_.start - moved.y * StrengthPerPixel;
        EditBrush(adjustment_.mode, "strength",
                  math::Clamp(static_cast<float>(strength), 0.0f, 1.0f), StrengthTitle);
    }

    // 더 많이 움직인 쪽을 고친다. 바뀌면 그 자리부터 다시 센다.
    const double across = math::Abs(moved.x);
    const double along = math::Abs(moved.y);
    if (adjustment_.isRadius ? across < along : along < across) {
        RestartAdjust(!adjustment_.isRadius, now);
    }

    ShowAdjusted();
}

void EditSkinWeightsTool::ShowAdjusted() noexcept {
    const EditSkinWeightsToolSettings* const settings = Settings();
    if (settings == nullptr) {
        return;
    }

    const double value = adjustment_.isRadius ? settings->RadiusOf(adjustment_.mode)
                                              : settings->BrushOf(adjustment_.mode).strength;
    context_->ShowPointerText(
        Text::Format(adjustment_.isRadius ? AdjustRadiusText : AdjustStrengthText,
                     {{"Value", value}}),
        adjustment_.pressed);
}

} // namespace rocks::editor

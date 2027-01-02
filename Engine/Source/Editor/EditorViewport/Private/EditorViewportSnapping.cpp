#include <EditorViewport/EditorViewportSnapping.h>

#include "EditorViewportLog.h"

#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <EditorViewport/EditorViewportSettings.generated.h>

// 편집 viewport들이 함께 쓰는 스냅 값이다(Docs/Design/RocksStrata 42.11절 1).
namespace rocks::editor {

namespace {

// 설정 필드 이름의 앞부분이다(EditorViewportSettings의 Branch와 Section).
constexpr StringView SnapSettingPrefix = "Editor.LevelViewportControls.";
// 필드 이름과 값을 쓰는 자리다(가장 긴 필드 이름과 float 글이 들어간다).
constexpr usize SnapTextBytes = 96;

// 명령행 값 표기를 담는 짧은 글이다.
struct SnapText {
    char storage[SnapTextBytes]{};
    FixedStringBuilder text{Span<char>(storage)};
};

// 한 번에 바꾸는 필드의 최대 수다(회전 격자 — 목록·번호·켜짐).
constexpr usize MaxChanges = 3;

// 숫자의 명령행 표기다. 가장 긴 float 글도 자리에 들어간다.
class SnapNumber {
public:
    template <class T>
    explicit SnapNumber(T value) noexcept {
        (void)text_.text.TryAppendFormat("{}", value);
    }

    StringView View() const noexcept {
        return text_.text.View();
    }

private:
    SnapText text_;
};

StringView BoolText(bool value) noexcept {
    return value ? StringView("true") : StringView("false");
}

StringView RotationModeText(EditorViewportRotationGridMode mode) noexcept {
    return mode == EditorViewportRotationGridMode::DivisionsOf360 ? StringView("DivisionsOf360")
                                                                  : StringView("Common");
}

// 켜고 끄는 스냅의 필드 이름이다.
StringView SnapField(EditorViewportSnapKind kind) noexcept {
    switch (kind) {
    case EditorViewportSnapKind::Rotation:
        return "snapRotation";
    case EditorViewportSnapKind::Scale:
        return "snapScale";
    case EditorViewportSnapKind::Surface:
        return "snapToSurface";
    case EditorViewportSnapKind::Actor:
        return "snapToActors";
    case EditorViewportSnapKind::Vertex:
        return "snapToVertices";
    case EditorViewportSnapKind::Location:
        break;
    }

    return "snapLocation";
}

int32 ClampGridIndex(Span<const float> grids, int32 index) noexcept {
    return grids.IsEmpty() ? 0 : math::Clamp(index, 0, static_cast<int32>(grids.Size()) - 1);
}

float GridAt(Span<const float> grids, int32 index) noexcept {
    return grids.IsEmpty() ? 0.0f : grids[static_cast<usize>(ClampGridIndex(grids, index))];
}

// 끌기에 쓸 수 있는 격자 값이다(아니면 0 — 맞추지 않는다).
double UsableGrid(bool on, float grid) noexcept {
    return on && math::IsFinite(grid) && grid > 0.0f ? static_cast<double>(grid) : 0.0;
}

} // namespace

// 필드 하나의 새 값이다.
struct EditorViewportSnapping::Change {
    StringView field;
    StringView value;
};

EditorViewportSnapping::EditorViewportSnapping(Allocator& allocator) noexcept
    : own_(allocator), writer_(LogEditorViewport, "viewport snapping") {
}

Result<void> EditorViewportSnapping::Attach(config::ConfigContext& config,
                                            platform::FileSystem& files) noexcept {
    auto value = writer_.Attach(config, files, GeneratedType<EditorViewportSettings>::Id());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    attached_ = static_cast<const EditorViewportSettings*>(value.Value());
    return Result<void>::Success();
}

bool EditorViewportSnapping::IsOn(EditorViewportSnapKind kind) const noexcept {
    const EditorViewportSettings& values = Values();
    switch (kind) {
    case EditorViewportSnapKind::Rotation:
        return values.snapRotation;
    case EditorViewportSnapKind::Scale:
        return values.snapScale;
    case EditorViewportSnapKind::Surface:
        return values.snapToSurface;
    case EditorViewportSnapKind::Actor:
        return values.snapToActors;
    case EditorViewportSnapKind::Vertex:
        return values.snapToVertices;
    case EditorViewportSnapKind::Location:
        break;
    }

    return values.snapLocation;
}

Result<void> EditorViewportSnapping::Set(EditorViewportSnapKind kind, bool on,
                                         EditorViewportSnapSave save) noexcept {
    // 거리가 0인 Actor 스냅은 켜도 아무것도 붙지 않는다 — 처음 거리로 돌린다(UE OnEnableActorSnap).
    const bool resetsDistance =
        kind == EditorViewportSnapKind::Actor && on && !(Values().actorSnapScale > 0.0f);
    if (IsOn(kind) == on && !resetsDistance) {
        return Result<void>::Success();
    }

    if (attached_ == nullptr) {
        OwnSwitch(kind) = on;
        own_.actorSnapScale = resetsDistance ? 1.0f : own_.actorSnapScale;
        return Result<void>::Success();
    }

    const Change changes[] = {{SnapField(kind), BoolText(on)}, {"actorSnapScale", "1"}};
    return Write(Span<const Change>(changes, resetsDistance ? 2 : 1), save);
}

EditorViewportSnap EditorViewportSnapping::Current() const noexcept {
    const EditorViewportSettings& values = Values();
    return {.location = UsableGrid(values.snapLocation, LocationGrid()),
            .rotation = math::DegreesToRadians(UsableGrid(values.snapRotation, RotationGrid())),
            .scale = UsableGrid(values.snapScale, ScaleGrid()),
            .preserveNonUniformScale = values.preserveNonUniformScale};
}

Span<const float> EditorViewportSnapping::LocationGrids() const noexcept {
    const EditorViewportSettings& values = Values();
    return values.powerOfTwoLocationGrid ? values.powerOfTwoLocationGridSizes.View()
                                         : values.locationGridSizes.View();
}

Span<const float>
EditorViewportSnapping::RotationGrids(EditorViewportRotationGridMode mode) const noexcept {
    const EditorViewportSettings& values = Values();
    return mode == EditorViewportRotationGridMode::DivisionsOf360
               ? values.rotationDivisionAngles.View()
               : values.rotationGridAngles.View();
}

Span<const float> EditorViewportSnapping::ScaleGrids() const noexcept {
    return Values().scaleGridSizes.View();
}

float EditorViewportSnapping::LocationGrid() const noexcept {
    return GridAt(LocationGrids(), Values().locationGridIndex);
}

float EditorViewportSnapping::RotationGrid() const noexcept {
    return GridAt(RotationGrids(Values().rotationGridMode), Values().rotationGridIndex);
}

float EditorViewportSnapping::ScaleGrid() const noexcept {
    return GridAt(ScaleGrids(), Values().scaleGridIndex);
}

int32 EditorViewportSnapping::LocationGridIndex() const noexcept {
    return ClampGridIndex(LocationGrids(), Values().locationGridIndex);
}

int32 EditorViewportSnapping::RotationGridIndex() const noexcept {
    return ClampGridIndex(RotationGrids(Values().rotationGridMode), Values().rotationGridIndex);
}

int32 EditorViewportSnapping::ScaleGridIndex() const noexcept {
    return ClampGridIndex(ScaleGrids(), Values().scaleGridIndex);
}

Result<void> EditorViewportSnapping::SetLocationGridIndex(int32 index) noexcept {
    const int32 wanted = ClampGridIndex(LocationGrids(), index);
    if (attached_ == nullptr) {
        own_.locationGridIndex = wanted;
        own_.snapLocation = true;
        return Result<void>::Success();
    }

    const SnapNumber number(wanted);
    const Change changes[] = {{"locationGridIndex", number.View()},
                              {SnapField(EditorViewportSnapKind::Location), BoolText(true)}};
    return Write(Span<const Change>(changes), EditorViewportSnapSave::Save);
}

Result<void> EditorViewportSnapping::SetRotationGridIndex(EditorViewportRotationGridMode mode,
                                                          int32 index) noexcept {
    const int32 wanted = ClampGridIndex(RotationGrids(mode), index);
    if (attached_ == nullptr) {
        own_.rotationGridMode = mode;
        own_.rotationGridIndex = wanted;
        own_.snapRotation = true;
        return Result<void>::Success();
    }

    const SnapNumber number(wanted);
    const Change changes[] = {{"rotationGridMode", RotationModeText(mode)},
                              {"rotationGridIndex", number.View()},
                              {SnapField(EditorViewportSnapKind::Rotation), BoolText(true)}};
    return Write(Span<const Change>(changes), EditorViewportSnapSave::Save);
}

Result<void> EditorViewportSnapping::SetScaleGridIndex(int32 index) noexcept {
    const int32 wanted = ClampGridIndex(ScaleGrids(), index);
    if (attached_ == nullptr) {
        own_.scaleGridIndex = wanted;
        own_.snapScale = true;
        return Result<void>::Success();
    }

    const SnapNumber number(wanted);
    const Change changes[] = {{"scaleGridIndex", number.View()},
                              {SnapField(EditorViewportSnapKind::Scale), BoolText(true)}};
    return Write(Span<const Change>(changes), EditorViewportSnapSave::Save);
}

Result<void> EditorViewportSnapping::ToggleRotateToSurface() noexcept {
    const bool wanted = !Values().rotateToSurface;
    if (attached_ == nullptr) {
        own_.rotateToSurface = wanted;
        own_.snapToSurface = true;
        return Result<void>::Success();
    }

    const Change changes[] = {{"rotateToSurface", BoolText(wanted)},
                              {SnapField(EditorViewportSnapKind::Surface), BoolText(true)}};
    return Write(Span<const Change>(changes), EditorViewportSnapSave::Save);
}

Result<void> EditorViewportSnapping::SetSurfaceOffset(float offset,
                                                      EditorViewportSnapSave save) noexcept {
    const float wanted = math::Max(offset, 0.0f);
    if (attached_ == nullptr) {
        own_.surfaceOffset = wanted;
        own_.snapToSurface = true;
        return Result<void>::Success();
    }

    const SnapNumber number(wanted);
    const Change changes[] = {{"surfaceOffset", number.View()},
                              {SnapField(EditorViewportSnapKind::Surface), BoolText(true)}};
    return Write(Span<const Change>(changes), save);
}

Result<void> EditorViewportSnapping::SetActorSnapScale(float scale,
                                                       EditorViewportSnapSave save) noexcept {
    const float wanted = math::Clamp(scale, 0.0f, 1.0f);
    const bool on = wanted > 0.0f;
    if (attached_ == nullptr) {
        own_.actorSnapScale = wanted;
        own_.snapToActors = on;
        return Result<void>::Success();
    }

    const SnapNumber number(wanted);
    const Change changes[] = {{"actorSnapScale", number.View()},
                              {SnapField(EditorViewportSnapKind::Actor), BoolText(on)}};
    return Write(Span<const Change>(changes), save);
}

Result<void> EditorViewportSnapping::SetPreserveNonUniformScale(bool preserve) noexcept {
    if (attached_ == nullptr) {
        own_.preserveNonUniformScale = preserve;
        return Result<void>::Success();
    }

    const Change change{"preserveNonUniformScale", BoolText(preserve)};
    return Write(Span<const Change>(&change, 1), EditorViewportSnapSave::Save);
}

Result<void> EditorViewportSnapping::SetGizmoScale(float scale,
                                                   EditorViewportSnapSave save) noexcept {
    const float wanted =
        math::Clamp(scale, EditorViewportGizmoMinScale, EditorViewportGizmoMaxScale);
    if (attached_ == nullptr) {
        own_.gizmoScale = wanted;
        return Result<void>::Success();
    }

    const SnapNumber number(wanted);
    const Change change{"gizmoScale", number.View()};
    return Write(Span<const Change>(&change, 1), save);
}

float EditorViewportSnapping::GizmoScale() const noexcept {
    const float scale = Values().gizmoScale;
    return math::IsFinite(scale)
               ? math::Clamp(scale, EditorViewportGizmoMinScale, EditorViewportGizmoMaxScale)
               : 1.0f;
}

Result<void> EditorViewportSnapping::SaveNow() noexcept {
    return writer_.IsAttached() ? writer_.Save() : Result<void>::Success();
}

bool& EditorViewportSnapping::OwnSwitch(EditorViewportSnapKind kind) noexcept {
    switch (kind) {
    case EditorViewportSnapKind::Rotation:
        return own_.snapRotation;
    case EditorViewportSnapKind::Scale:
        return own_.snapScale;
    case EditorViewportSnapKind::Surface:
        return own_.snapToSurface;
    case EditorViewportSnapKind::Actor:
        return own_.snapToActors;
    case EditorViewportSnapKind::Vertex:
        return own_.snapToVertices;
    case EditorViewportSnapKind::Location:
        break;
    }

    return own_.snapLocation;
}

Result<void> EditorViewportSnapping::Write(Span<const Change> changes,
                                           EditorViewportSnapSave save) noexcept {
    SnapText targets[MaxChanges];
    UserSettingValue values[MaxChanges];
    if (changes.Size() > MaxChanges) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < changes.Size(); ++index) {
        if (auto named = targets[index].text.TryAppendFormat("{}{}", SnapSettingPrefix,
                                                             changes[index].field);
            !named) {
            return named;
        }

        values[index] = {.target = targets[index].text.View(), .value = changes[index].value};
    }

    const Span<const UserSettingValue> written(values, changes.Size());
    return save == EditorViewportSnapSave::Save ? writer_.Write(written) : writer_.Apply(written);
}

EditorViewportSnapKind EditorViewportGridSnapOf(EditorViewportGizmoMode mode) noexcept {
    switch (mode) {
    case EditorViewportGizmoMode::Rotate:
        return EditorViewportSnapKind::Rotation;
    case EditorViewportGizmoMode::Scale:
        return EditorViewportSnapKind::Scale;
    case EditorViewportGizmoMode::Select:
    case EditorViewportGizmoMode::Translate:
        break;
    }

    return EditorViewportSnapKind::Location;
}

} // namespace rocks::editor

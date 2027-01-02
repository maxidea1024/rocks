#pragma once

#include <Core/Result.h>
#include <EditorFramework/Settings/UserSettingsWriter.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportSettings.h>
#include <EditorViewport/EditorViewportSnap.h>

namespace rocks::editor {

// 켜고 끄는 스냅이다(Docs/Design/RocksStrata 42.11절 1).
enum class EditorViewportSnapKind : uint8 {
    Location,
    Rotation,
    Scale,
    Surface,
    Actor,
    Vertex
};

// 바꾼 값을 사용자 파일에 바로 저장하는가다.
enum class EditorViewportSnapSave : uint8 {
    Save,
    // 메모리에만 둔다. 키를 누르는 동안이나 칸을 끄는 동안에 쓰고, 끝나면 SaveNow를 부른다.
    Keep
};

// 편집 viewport들이 함께 쓰는 스냅 값을 읽고 바꾼다(42.11절 1 STD454). viewport마다 하나를 쥔다.
// 같은 설정 문맥에 붙은 것은 모두 같은 값을 본다. 붙지 않은 동안(시험·셸 밖)은 자기 값을 쓴다.
//
// 사용 예:
//   EditorViewportSnapping snapping(allocator);
//   (void)snapping.Attach(*args.settings, platform::PhysicalFileSystem());
//   (void)snapping.Set(EditorViewportSnapKind::Location, false);
//   const EditorViewportGizmoDelta delta = drag.Update(pixel, snapping.Current());
//
// 바꾸는 함수의 오류는 UserSettingsWriter의 오류다(로그에 남는다 — 부르는 쪽은 버려도 된다).
// 스레드: UI 스레드 전용이다.
class ROCKS_EDITORVIEWPORT_API EditorViewportSnapping final {
public:
    explicit EditorViewportSnapping(Allocator& allocator) noexcept;

    EditorViewportSnapping(const EditorViewportSnapping&) = delete;
    EditorViewportSnapping& operator=(const EditorViewportSnapping&) = delete;

    // 설정 문맥을 붙인다(같은 문맥이면 무동작). 문맥은 Detach나 소멸까지 산다. 오류:
    // UserSettingsWriter::Attach와 같다(그때는 자기 값을 쓴다).
    Result<void> Attach(config::ConfigContext& config, platform::FileSystem& files) noexcept;

    bool IsAttached() const noexcept {
        return attached_ != nullptr;
    }

    // 지금 설정 값이다. 참조의 내용은 다음 바꾸기·설정 Sync가 바꾼다.
    const EditorViewportSettings& Values() const noexcept {
        return attached_ != nullptr ? *attached_ : own_;
    }

    bool IsOn(EditorViewportSnapKind kind) const noexcept;
    Result<void> Set(EditorViewportSnapKind kind, bool on,
                     EditorViewportSnapSave save = EditorViewportSnapSave::Save) noexcept;

    // 끌기에 적용할 격자다. 꺼진 것과 쓸 수 없는 격자 값은 0이다.
    EditorViewportSnap Current() const noexcept;

    // 이동·회전(Common·DivisionsOf360)·크기의 격자 목록이다. 이동은 지금 쓰는 목록이다.
    Span<const float> LocationGrids() const noexcept;
    Span<const float> RotationGrids(EditorViewportRotationGridMode mode) const noexcept;
    Span<const float> ScaleGrids() const noexcept;
    // 고른 격자 값(cm, 도, 비)이다. 켜짐과 상관없다. 번호가 목록을 벗어나면 가까운 끝 값이고,
    // 목록이 비었으면 0이다.
    float LocationGrid() const noexcept;
    float RotationGrid() const noexcept;
    float ScaleGrid() const noexcept;
    // 고른 번호다(목록 안으로 자른 값).
    int32 LocationGridIndex() const noexcept;
    int32 RotationGridIndex() const noexcept;
    int32 ScaleGridIndex() const noexcept;
    // 격자를 고르고(목록 안으로 자른다) 그 스냅을 켠다(UE SetGridSize·SetRotGridSize·
    // SetScaleGridSize — 값을 고치는 사람은 스냅도 원한다고 본다).
    Result<void> SetLocationGridIndex(int32 index) noexcept;
    Result<void> SetRotationGridIndex(EditorViewportRotationGridMode mode, int32 index) noexcept;
    Result<void> SetScaleGridIndex(int32 index) noexcept;

    // 회전을 면의 법선에 맞추는가를 뒤집는다. 표면 스냅도 켠다(UE ToggleRotateToSurface).
    Result<void> ToggleRotateToSurface() noexcept;
    // 면에서 띄우는 거리(cm)다. 표면 스냅도 켠다. 음수는 0이다.
    Result<void> SetSurfaceOffset(float offset, EditorViewportSnapSave save) noexcept;
    // Actor 스냅 거리의 비([0, 1])다. 0이면 Actor 스냅을 끈다.
    Result<void> SetActorSnapScale(float scale, EditorViewportSnapSave save) noexcept;
    Result<void> SetPreserveNonUniformScale(bool preserve) noexcept;
    // 기즈모 축의 크기 비(EditorViewportGizmoMinScale–EditorViewportGizmoMaxScale로 자른다)다.
    Result<void> SetGizmoScale(float scale, EditorViewportSnapSave save) noexcept;
    float GizmoScale() const noexcept;

    // Keep으로 바꾼 값을 저장한다. 붙지 않았으면 무동작이다.
    Result<void> SaveNow() noexcept;

private:
    struct Change;

    Result<void> Write(Span<const Change> changes, EditorViewportSnapSave save) noexcept;
    bool& OwnSwitch(EditorViewportSnapKind kind) noexcept;

    EditorViewportSettings own_;
    UserSettingsWriter writer_;
    const EditorViewportSettings* attached_ = nullptr;
};

// 기즈모 모드의 격자 스냅이다(회전이면 회전, 크기면 크기, 그 밖은 이동 — X 키, 42.11절 4).
ROCKS_EDITORVIEWPORT_API EditorViewportSnapKind
EditorViewportGridSnapOf(EditorViewportGizmoMode mode) noexcept;

} // namespace rocks::editor

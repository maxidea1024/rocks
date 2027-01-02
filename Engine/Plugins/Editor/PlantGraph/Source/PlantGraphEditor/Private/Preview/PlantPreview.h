#pragma once

#include "../Table/PlantTableMark.h"
#include "PlantPreviewActor.h"
#include "PlantPreviewDraft.h"
#include "PlantPreviewView.h"
#include "PlantValueLayer.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <EditorViewport/EditorPreviewViewportTool.h>

namespace rocks::editor {

class EditorPreviewScene;
class EditorPreviewViewport;
class EditorViewportModuleApi;
struct AssetEditorArgs;

} // namespace rocks::editor

namespace rocks::plant {

class PlantGraphSession;
struct PlantComputeOutcome;

// 계산한 식물을 보이는 3D 화면이다(Docs/Design/Foliage 21.5절). 줄기와 잎은 미리보기 World에 놓고,
// 씨앗은 점으로 그린다.
//
// 사용 예(창):
//   if (auto built = preview.Build(*args.editor, viewports); !built) { return built; }
//   ... preview.Viewport()를 탭의 내용으로 ...
//   if (session.Update()) { preview.Show(session); }
//   preview.ShowState(session);
//   preview.Release();   // 문서를 닫기 전
//
// 수명: 셸의 서비스는 Release까지 산다. 화면 요소는 창이 더 오래 쥘 수 있다. 스레드: UI 스레드
// 전용이다.
class PlantPreview final : private editor::EditorPreviewViewportTool {
public:
    explicit PlantPreview(Allocator& allocator) noexcept;
    ~PlantPreview() noexcept;

    PlantPreview(const PlantPreview&) = delete;
    PlantPreview& operator=(const PlantPreview&) = delete;

    // 장면을 만들 수 없으면(셸 밖) 안내 글만 있는 화면을 두고 성공한다. viewports는 바꾼 조명을
    // 저장할 모듈이고 없어도 된다. 오류: 화면 만들기의 오류.
    Result<void> Build(const editor::AssetEditorArgs& editor,
                       editor::EditorViewportModuleApi* viewports = nullptr) noexcept;

    // 두 번 불러도 된다.
    void Release() noexcept;

    // 세션의 보이는 결과를 화면에 옮긴다. 처음 결과에만 카메라를 맞춘다. 실패는 로그와 안내 글로
    // 알린다.
    void Show(PlantGraphSession& session) noexcept;

    // 상태, 수, 시간의 글을 지금 세션에 맞춘다. 같으면 아무것도 하지 않는다.
    void ShowState(const PlantGraphSession& session) noexcept;

    PlantPreviewView View() const noexcept {
        return view_;
    }

    // 보이는 것만 바꾼다. 다시 계산하지 않는다.
    void SetView(PlantPreviewView view) noexcept;

    PlantPreviewValue Value() const noexcept {
        return value_;
    }

    // 뼈대의 선을 값으로 칠한다. 뼈대가 꺼져 있으면 켠다.
    void SetValue(PlantPreviewValue value) noexcept;

    // 칠할 값이 있는지다. 값을 고르지 않았거나 성장으로 만들지 않아 그 값이 없으면 거짓이다.
    bool HasValue() const noexcept;
    // 색의 양 끝이다. 사람이 정하지 않았으면 결과의 가장 작은 값과 가장 큰 값이다.
    PlantValueRange ValueRange() const noexcept;
    // 눈의 방향이 있는 결과인지다.
    bool HasDirections() const noexcept {
        return !directions_.IsEmpty();
    }

    const PlantValueDisplay& Display() const noexcept {
        return values_.display;
    }

    // 값을 그리는 방법을 바꾼다. 그릴 것을 켜면 뼈대도 켠다. 범위는 least가 most보다 크지 않아야
    // 한다.
    void SetDisplay(const PlantValueDisplay& display) noexcept;

    const PlantValueLayer& Values() const noexcept {
        return values_;
    }

    // 구석의 글을 고쳐야 해서 프레임이 더 필요한지다.
    bool NeedsFrames() const noexcept {
        return viewport_ && shownState_ == NumericLimits<uint32>::Max();
    }

    // 자료 표에서 고른 것을 보기 방식과 상관없이 밝힌다. 비우면 지운다. 실패는 로그로 알리고
    // 밝히지 않는다.
    void SetMarks(Span<const PlantTableMark> marks) noexcept;

    Span<const PlantTableMark> Marks() const noexcept {
        return marks_.View();
    }

    // 잠근 노드의 이름이다. 안내 글 앞에 적는다. 비우면 적지 않는다.
    void SetLocked(Text name) noexcept;

    const SharedPtr<editor::EditorPreviewViewport>& Viewport() const noexcept {
        return viewport_;
    }

    // 없으면 null이다.
    editor::EditorPreviewScene* Scene() const noexcept {
        return scene_.Get();
    }

    const PlantPreviewActor& Actor() const noexcept {
        return actor_;
    }

private:
    // --- EditorPreviewViewportTool ---
    Result<void> DrawElements(const render::ViewDesc& view,
                              editor::SceneViewElements& out) noexcept override;
    // 누름은 모두 카메라가 받는다.
    bool OnPress(const editor::EditorViewportPointer&) noexcept override {
        return false;
    }
    void OnDrag(const editor::EditorViewportPointer&) noexcept override {
    }
    void OnRelease(const editor::EditorViewportPointer&) noexcept override {
    }
    void OnPressLost() noexcept override {
    }
    void OnHover(const Optional<editor::EditorViewportPointer>&) noexcept override {
    }

    Result<void> DrawValues(editor::SceneViewElements& out) noexcept;
    void ShowSkeleton() noexcept;
    Text CornerText(const PlantComputeOutcome& outcome) const noexcept;
    Result<void> BuildScene(const editor::AssetEditorArgs& editor) noexcept;
    void ReleaseScene() noexcept;

    Allocator& allocator_;
    SharedPtr<editor::EditorPreviewViewport> viewport_;
    UniquePtr<editor::EditorPreviewScene> scene_;
    PlantPreviewActor actor_;
    Array<Vec3> seeds_;
    Array<PlantPreviewLine> branches_;
    // branches_와 길이가 같다.
    Array<PlantPreviewValues> amounts_;
    // branches_와 길이가 같거나 비었다.
    Array<PlantPreviewDirections> directions_;
    PlantPreviewValues least_;
    PlantPreviewValues most_;
    Array<PlantPreviewLine> bones_;
    Array<PlantTableMark> marks_;
    PlantPreviewValue value_ = PlantPreviewValue::None;
    PlantValueLayer values_;
    bool hasGrowth_ = false;
    PlantPreviewView view_ = PlantPreviewView::Final();
    Text locked_;
    bool hasTooManyLines_ = false;
    // 보이는 식물의 경계다. 아직 없으면 비었다.
    Optional<Box<double>> plant_;
    // 카메라를 맞출 상자다. plant_보다 작지 않다.
    Optional<Box<double>> bounds_;
    // 마지막으로 보인 상태다.
    uint32 shownState_ = NumericLimits<uint32>::Max();
    uint64 shownJob_ = NumericLimits<uint64>::Max();
    bool hasFramed_ = false;
    // 결과를 World에 넣지 못했다.
    bool hasFailed_ = false;
};

} // namespace rocks::plant

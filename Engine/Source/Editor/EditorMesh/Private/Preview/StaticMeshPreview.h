#pragma once

#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/Object.h>

namespace rocks::editor {

class EditorPreviewScene;
class EditorPreviewViewport;
class ShellSceneRendering;
struct AssetEditorArgs;
struct PanelSelfCheckContext;

// 정적 메시 편집기의 미리보기다(Docs/Design/RocksStrata 48.8절 AP4, MeshEditor MXD7 — UE
// SStaticMeshEditorViewport + FAdvancedPreviewScene). 미리보기 장면에 메시 컴포넌트 하나를 놓고,
// 메시가 로드되면 바닥과 카메라를 맞춘다. 메시를 보일 수 없으면 까닭을 글로 보인다.
//
// 사용 예(창 내용 짓기):
//   auto preview = UniquePtr<StaticMeshPreview>::TryMake(allocator, allocator);
//   if (auto built = preview.Value()->Build(*args.editor); !built) { return built; }
//   ...preview.Value()->Viewport()를 Viewport 탭 내용으로...
//   preview.Value()->Release();   // 문서를 닫기 전, 창보다 먼저
//
// 수명: viewport 요소는 창이 더 쥘 수 있다(Release 뒤 안내 글만 보인다). 스레드: UI 스레드
// 전용이다.
class StaticMeshPreview final {
public:
    explicit StaticMeshPreview(Allocator& allocator) noexcept;
    ~StaticMeshPreview() noexcept;

    StaticMeshPreview(const StaticMeshPreview&) = delete;
    StaticMeshPreview& operator=(const StaticMeshPreview&) = delete;

    // viewport와 장면을 짓는다. 장면을 만들 수 없으면(셸 렌더 없음·만들기 실패) viewport만 두고
    // 성공이다 — 까닭은 로그와 안내 글이다(메시 세부는 그대로 편집할 수 있다). 오류: 문서가 에셋
    // 문서가 아님 InvalidArgument, viewport 만들기의 오류.
    Result<void> Build(const AssetEditorArgs& editor) noexcept;

    // 장면을 부순다(여러 번 불러도 된다).
    void Release() noexcept;

    const SharedPtr<EditorPreviewViewport>& Viewport() const noexcept {
        return viewport_;
    }

    // 미리보기 장면이 있는가다(시험).
    bool HasScene() const noexcept {
        return static_cast<bool>(scene_);
    }

    // self-test 검사다: 메시가 로드돼 장면이 다 그려질 때까지 프레임을 돌리고 창을 캡처한다
    // (StaticMeshPreview.ppm). context에 프레임·캡처 함수가 없으면 아무것도 보지 않고 참이다.
    bool SelfCheck(const PanelSelfCheckContext& context) const noexcept;

private:
    Result<void> BuildScene(const AssetEditorArgs& editor, AssetId mesh) noexcept;
    // 로드된 메시의 경계다(기다리는 중이면 빈 값). 실패했으면 안내 글을 보인다.
    Optional<Box<double>> TargetBounds() noexcept;

    Allocator& allocator_;
    SharedPtr<EditorPreviewViewport> viewport_{};
    UniquePtr<EditorPreviewScene> scene_;
    ShellSceneRendering* scenes_ = nullptr;
    ObjectHandle component_{};
    bool failureShown_ = false;
};

} // namespace rocks::editor

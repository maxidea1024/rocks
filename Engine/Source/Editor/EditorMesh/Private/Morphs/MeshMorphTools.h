#pragma once

#include "MorphTargetEdits.h"
#include "MorphTargetImport.h"
#include "MorphTargetState.h"
#include "MorphTargetTab.h"

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <PlatformWindow/Clipboard.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

class MeshFileReaderRegistry;
class SkeletalMeshComponent;
struct SkinnedMeshShared;

namespace ui {

class DockManager;

} // namespace ui

} // namespace rocks

namespace rocks::editor {

class AssetEditorWindow;
class EditCommands;
class EditDocument;
class EditorAssetSession;
class EditorCommands;
class MeshEditorExtensions;

// 스킨 메시 창의 morph target 도구 묶음이다(Docs/Design/MeshEditor 17.10절): 상태, 편집, 파일에서
// 넣기, Morph Target Previewer 탭. 창이 하나를 갖는다. UI 스레드 전용이다.
//
// 사용 예:
//   auto tools = UniquePtr<MeshMorphTools>::TryMake(allocator, allocator);
//   auto started = tools.Value()->Start({.document = document, .mesh = mesh, .assets = assets,
//                                        .shaper = shaper, .requestRedraw = redraw});
//   tools.Value()->SetDocks(docks);
//   tools.Value()->ShowMesh(loadedMesh);   // 미리보기의 메시가 바뀔 때마다
//   tools.Value()->Write(component);       // 프레임마다
class MeshMorphTools final {
public:
    // 포인터는 Release까지 산다.
    struct StartArgs {
        EditDocument* document = nullptr;
        ObjectHandle mesh{};
        // 메시의 이름을 읽고 메시를 고친다. null이면 탭에 이름이 없고 이름 바꾸기·지우기가 꺼진다.
        EditorAssetSession* assets = nullptr;
        // F2·Delete의 명령이다. null이면 키가 없다(Warning).
        const EditorCommands* commands = nullptr;
        // 파일에서 넣은 것을 쓰는 편집 명령과, 읽을 수 있는 메시 파일 형식이다. 하나라도 null이면
        // 임포트가 꺼진다.
        EditCommands* editCommands = nullptr;
        const MeshFileReaderRegistry* readers = nullptr;
        // 고치지 못한 까닭을 알릴 창이다. 없어도 된다.
        AssetEditorWindow* window = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
        // 가중치가 바뀌어 미리보기를 다시 그려야 할 때 부른다.
        // 메시를 고치기 전에 알릴 확장들이다(Docs/Design/MeshModeling 3.4절 — 없어도 된다).
        MeshEditorExtensions* extensions = nullptr;
        Delegate<void()> requestRedraw{};
        // 클립보드다. 시험이 바꾼다.
        ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                              .writeClipboardText = &platform::WriteClipboardText};
    };

    explicit MeshMorphTools(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    ~MeshMorphTools() noexcept;

    MeshMorphTools(const MeshMorphTools&) = delete;
    MeshMorphTools& operator=(const MeshMorphTools&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 상태·탭의 오류.
    Result<void> Start(StartArgs&& args) noexcept;
    // 창의 독 영역이다. 탭을 닫았는지 본다.
    void SetDocks(const SharedPtr<ui::DockManager>& docks) noexcept;
    void Release() noexcept;

    // 화면이 mesh를 그린다.
    void ShowMesh(const SkinnedMeshShared& mesh) noexcept;
    // 덮어쓴 가중치를 미리보기 component에 맞춘다. 탭을 닫은 뒤면 먼저 모두 지운다. 프레임마다
    // 부른다. 오류: MorphTargetState::WriteTo와 같다.
    Result<void> Write(SkeletalMeshComponent& component) noexcept;

    const SharedPtr<MorphTargetState>& State() const noexcept {
        return state_;
    }

    const SharedPtr<MorphTargetEdits>& Edits() const noexcept {
        return edits_;
    }

    const SharedPtr<MorphTargetImport>& Import() const noexcept {
        return import_;
    }

    const SharedPtr<MorphTargetTab>& Tab() const noexcept {
        return tab_;
    }

private:
    void HandleWeightsChanged() noexcept;

    Allocator& allocator_;
    // 탭의 요소도 함께 쥔다.
    SharedPtr<MorphTargetState> state_;
    SharedPtr<MorphTargetEdits> edits_;
    SharedPtr<MorphTargetImport> import_;
    SharedPtr<MorphTargetTab> tab_;
    WeakPtr<ui::DockManager> docks_;
    Delegate<void()> requestRedraw_;
    // 가중치를 쓴 뒤 더 그릴 프레임 수다. 렌더러의 이전 가중치는 한 프레임 뒤에 새 값과 같아진다.
    uint32 settleFrames_ = 0;
    // 앞 프레임에 탭이 열려 있었다.
    bool tabOpen_ = false;
};

} // namespace rocks::editor

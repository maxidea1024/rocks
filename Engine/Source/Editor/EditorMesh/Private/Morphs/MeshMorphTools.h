#pragma once

#include "MorphTargetState.h"
#include "MorphTargetTab.h"

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <PlatformWindow/Clipboard.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

class SkeletalMeshComponent;
struct SkinnedMeshShared;

namespace ui {

class DockManager;

} // namespace ui

} // namespace rocks

namespace rocks::editor {

class EditDocument;
class EditorAssetSession;

// 스킨 메시 창의 morph target 도구 묶음이다(Docs/Design/MeshEditor 17.10절): 상태와 Morph Target
// Previewer 탭. 창이 하나를 갖는다. UI 스레드 전용이다.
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
        // 메시의 이름을 읽는다. null이면 탭에 이름이 없다.
        EditorAssetSession* assets = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
        // 가중치가 바뀌어 미리보기를 다시 그려야 할 때 부른다.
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

    const SharedPtr<MorphTargetTab>& Tab() const noexcept {
        return tab_;
    }

private:
    void HandleWeightsChanged() noexcept;

    Allocator& allocator_;
    // 탭의 요소도 함께 쥔다.
    SharedPtr<MorphTargetState> state_;
    SharedPtr<MorphTargetTab> tab_;
    WeakPtr<ui::DockManager> docks_;
    Delegate<void()> requestRedraw_;
    // 앞 프레임에 탭이 열려 있었다.
    bool tabOpen_ = false;
};

} // namespace rocks::editor

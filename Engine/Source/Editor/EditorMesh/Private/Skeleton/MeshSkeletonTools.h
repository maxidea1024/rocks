#pragma once

#include "../Curves/CurveInfoEdits.h"
#include "../Curves/CurveInfoState.h"
#include "../MeshSettingsServices.h"
#include "PreviewBonePoseWriter.h"
#include "SkeletonBoneReduction.h"
#include "SkeletonBonePose.h"
#include "SkeletonCommands.h"
#include "SkeletonDetailsTab.h"
#include "SkeletonEditing.h"
#include "SkeletonItemRef.h"
#include "SkeletonPoseSource.h"
#include "SkeletonState.h"
#include "SkeletonTreeTab.h"
#include "SkeletonViewOptions.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectHandle.h>
#include <PlatformWindow/Clipboard.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

class EditorPackageSet;
class SkeletalMeshComponent;
struct SkinnedMeshShared;

namespace config {

class ConfigContext;

} // namespace config

namespace ui {

class DockManager;

} // namespace ui

} // namespace rocks

namespace rocks::editor {

class AssetEditorWindow;
class EditCommands;
class EditDocument;
class EditorCommands;

// 스킨 메시 창의 스켈레톤 도구 묶음이다(Docs/Design/MeshEditor 17.3·17.4·17.7·17.8·17.13절):
// 상태, 보기 옵션, 본 자세, 소켓 편집과 그 명령, Skeleton Tree 탭, Details 탭. 창이 하나를 갖는다.
// UI 스레드 전용이다.
//
// 사용 예:
//   auto tools = UniquePtr<MeshSkeletonTools>::TryMake(allocator, allocator);
//   auto started = tools.Value()->Start({.document = document, .mesh = mesh, .shaper = shaper,
//                                        .packages = &packages, .commands = shell});
//   tools.Value()->SetDocks(docks);
//   tools.Value()->ShowLod(loadedMesh, 0);   // 미리보기의 LOD가 바뀔 때마다
class MeshSkeletonTools final {
public:
    // 포인터는 Release까지 산다. config와 services가 없으면 보기 옵션을, packages가 없으면 소켓을
    // 고칠 수 없다. commands가 없으면 소켓의 메뉴 명령과 키가 없다(Warning).
    struct StartArgs {
        EditDocument* document = nullptr;
        ObjectHandle mesh{};
        SharedPtr<ui::TextShaper> shaper{};
        config::ConfigContext* config = nullptr;
        MeshSettingsServices services{};
        EditorPackageSet* packages = nullptr;
        const EditorCommands* commands = nullptr;
        // 메시의 필드를 고친다. 없으면 LOD에서 본을 뺄 수 없다.
        EditCommands* editCommands = nullptr;
        AssetEditorWindow* window = nullptr;
        // 미리보기의 자세를 읽는다. 없으면 Details가 본의 값을 보이지 않는다.
        SharedPtr<SkeletonPoseSource> poseSource{};
        // 참을 돌려주는 동안 미리보기에 본 자세를 넣지 않는다(천을 칠하는 동안).
        Delegate<bool()> posePaused{};
        // Details 탭이 소켓과 함께 보일 커브다. 없어도 된다.
        SharedPtr<CurveInfoState> curves{};
        SharedPtr<CurveInfoEdits> curveEdits{};
        // 클립보드다. 시험이 바꾼다.
        ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                              .writeClipboardText = &platform::WriteClipboardText};
    };

    explicit MeshSkeletonTools(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    ~MeshSkeletonTools() noexcept;

    MeshSkeletonTools(const MeshSkeletonTools&) = delete;
    MeshSkeletonTools& operator=(const MeshSkeletonTools&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 상태·탭의 오류.
    Result<void> Start(StartArgs&& args) noexcept;
    // 창의 독 영역이다. 소켓의 이름을 바꿀 때 탭을 여는 데 쓴다.
    void SetDocks(const SharedPtr<ui::DockManager>& docks) noexcept;
    // 탭 내용, 명령, 편집, 상태 차례로 놓는다.
    void Release() noexcept;

    // 화면이 mesh의 LOD lod을 그린다. 그 LOD의 필요 본과 가중치 본을 상태에 넣고, 본 빼기 메뉴의
    // LOD로 삼는다. mesh의 이름은
    // 다른 pool의 것일 수 있어 글로 바꿔 찾고, 편집기가 모르는 이름은 뺀다. 실패는 Warning으로
    // 남긴다.
    void ShowLod(const SkinnedMeshShared& mesh, uint32 lod) noexcept;
    // 본 자세를 미리보기의 component에 넣는다(PreviewBonePoseWriter::Write). 프레임마다 부른다.
    Result<bool> WritePose(SkeletalMeshComponent& component) noexcept;
    // 미리보기가 새 자세를 그린다. World를 읽는다.
    void ShowPose() noexcept;

    const SharedPtr<SkeletonState>& State() const noexcept {
        return state_;
    }

    // 탭과 viewport가 함께 쓰는 보기 옵션이다.
    const SharedPtr<SkeletonViewOptions>& Options() const noexcept {
        return options_;
    }

    // 미리보기의 본에 더한 자세다.
    const SharedPtr<SkeletonBonePose>& BonePose() const noexcept {
        return bones_;
    }

    const SharedPtr<SkeletonEditing>& Editing() const noexcept {
        return editing_;
    }

    // 트리와 viewport의 소켓 명령이다.
    const SharedPtr<SkeletonCommands>& Commands() const noexcept {
        return commands_;
    }

    // LOD에서 본을 뺀다.
    const SharedPtr<SkeletonBoneReduction>& Reduction() const noexcept {
        return reduction_;
    }

    const SharedPtr<SkeletonTreeTab>& Tab() const noexcept {
        return tab_;
    }

    // 고른 본과 소켓, 커브의 값 탭이다.
    const SharedPtr<SkeletonDetailsTab>& DetailsTab() const noexcept {
        return detailsTab_;
    }

private:
    // 소켓이나 가상 본의 이름 칸을 연다. 탭이 닫혀 있거나 뒤에 있으면 앞으로 가져온다.
    void BeginRename(const SkeletonItemRef& item) noexcept;
    Result<void> ShowTab() noexcept;
    // mesh의 본 번호 bones의 이름을 문서의 pool 이름으로 out에 더한다.
    Result<void> AppendBoneNames(const SkinnedMeshShared& mesh, Span<const uint16> bones,
                                 Array<Name>& out) const noexcept;

    Allocator& allocator_;
    NamePool* names_ = nullptr;
    // 탭의 요소도 함께 쥔다.
    SharedPtr<SkeletonState> state_;
    SharedPtr<SkeletonViewOptions> options_;
    SharedPtr<SkeletonBonePose> bones_;
    UniquePtr<PreviewBonePoseWriter> writer_;
    SharedPtr<SkeletonEditing> editing_;
    SharedPtr<SkeletonCommands> commands_;
    SharedPtr<SkeletonBoneReduction> reduction_;
    SharedPtr<SkeletonTreeTab> tab_;
    SharedPtr<SkeletonDetailsTab> detailsTab_;
    WeakPtr<ui::DockManager> docks_;
    AssetEditorWindow* window_ = nullptr;
};

} // namespace rocks::editor

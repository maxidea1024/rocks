#pragma once

#include <AssetDatabase/EditorPackageStamp.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <GraphView/GraphViewModelListener.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::soundgraph {

class SoundGraphNodeRegistry;
class SoundGraphPatchSources;

} // namespace rocks::soundgraph

namespace rocks::editor {

class GraphCanvas;
class GraphSessionModel;

// 마지막 검사의 결과다(가장 높은 심각도).
enum class SoundGraphCheckState : uint8 {
    // 아직 검사하지 않았거나 마지막 검사를 끝내지 못했다.
    Unknown,
    Valid,
    Warnings,
    Errors
};

// 검사할 창의 재료다. 포인터가 가리키는 것은 Stop까지 산다.
struct SoundGraphEditorCheckerArgs {
    EditorPackageSet* packages = nullptr;
    const soundgraph::SoundGraphNodeRegistry* nodes = nullptr;
    SharedPtr<GraphSessionModel> model;
    SharedPtr<GraphCanvas> canvas;
    AssetId asset{};
    ObjectHandle object{};
};

// SoundGraph 편집기 창 하나의 자동 검사다(Docs/Design/AudioSystem 3.60a.5절). 그래프나 부르는
// Patch나 색인이 바뀌면 다음 프레임에 한 번 검사해 노드 마커를 바꾸고, Patch 노드의 핀 사본을
// 맞춘다. 에셋을 바꾸는 것은 핀 사본 맞춤뿐이다. 부르는 Patch의 문서는 사본으로 쥐고, 부르는
// 목록이나 그 Patch가 바뀐 때만 다시 읽는다. 여느 편집은 패키지를 열지 않는다.
//
// 사용 예(창):
//   (void)checker->Start({.packages = &packages, .nodes = nodes, .model = model_,
//                         .canvas = canvas_, .asset = asset_, .object = object});
//   checker->Update();                       // 프레임마다
//   if (checker->CheckNow() != SoundGraphCheckState::Errors) { player.Play(asset); }
//   checker->Stop();
//
// UI 스레드 전용이다.
class SoundGraphEditorChecker final : private GraphViewModelListener {
public:
    explicit SoundGraphEditorChecker(Allocator& allocator) noexcept;
    ~SoundGraphEditorChecker() noexcept;

    SoundGraphEditorChecker(const SoundGraphEditorChecker&) = delete;
    SoundGraphEditorChecker& operator=(const SoundGraphEditorChecker&) = delete;

    // 그래프 변경을 구독하고 첫 검사와 핀 갱신을 다음 Update에 건다. 오류: 재료가 모자람
    // InvalidArgument, 두 번 AlreadyExists, 할당 실패.
    Result<void> Start(const SoundGraphEditorCheckerArgs& args) noexcept;

    // 구독과 재료를 놓는다. 그 뒤 Update와 CheckNow는 아무것도 하지 않는다.
    void Stop() noexcept;

    // 밀린 갱신과 검사를 한다. 열린 상호작용(끌기)이 있으면 끝날 때까지 미룬다.
    void Update() noexcept;

    // 밀린 일이 있어 다음 프레임이 필요한지다.
    bool NeedsUpdate() const noexcept;

    // 밀린 검사를 지금 끝내고 결과를 돌려준다(재생 직전).
    SoundGraphCheckState CheckNow() noexcept;

    // Patch 노드의 핀 사본을 다음 Update에 맞춘다(명령 Refresh Patch Nodes). 읽기 전용이면 아무
    // 일도 하지 않는다. 저장하지 않은 Patch는 저장한 뒤에 맞춘다.
    void RequestPatchRefresh() noexcept;

    bool CanRefreshPatches() const noexcept;

    SoundGraphCheckState State() const noexcept {
        return state_;
    }

    // 가장 높은 심각도의 첫 진단 글이다(없으면 빈 글).
    StringView Message() const noexcept {
        return message_.View();
    }

    // 문서가 부르는 Patch의 사본이다(중첩 포함). 아직 모으지 않았거나 모으지 못했으면 null이다.
    // 다음 Update까지 산다.
    const soundgraph::SoundGraphPatchSources* Patches() const noexcept {
        return patches_.Get();
    }

    // Patches가 바뀔 때마다 커지는 번호다.
    uint64 PatchRevision() const noexcept {
        return patchRevision_;
    }

    // 끝낸 검사 수다(시험).
    uint64 CheckCount() const noexcept {
        return checks_;
    }

private:
    void OnModelChanged(const nodegraph::GraphChangeBatch& batch, bool own) noexcept override;
    void OnModelClosed() noexcept override;

    // 색인과 Patch의 변경을 요청으로 옮긴다.
    void NoticeChanges() noexcept;
    // 앞 상태와 다른 것이 있는지다(요청으로 옮기기 전).
    bool HasChanges() const noexcept;
    // Patch를 모아(바뀌었으면) 갱신과 검사를 한다.
    void Run() noexcept;
    Result<void> RunChecked(bool check, AssetId& failed) noexcept;
    // 문서가 부르는 Patch 목록이나 그 Patch가 바뀌었으면 patches_를 다시 채운다. 연 패키지는
    // 돌려주기 전에 닫는다.
    Result<void> GatherPatches(AssetId& failed) noexcept;
    // 바뀐 핀 사본이 있으면 편집 하나로 고친다. 저장하지 않은 편집이 있는 Patch는
    // 건너뛴다(저장하거나 되돌리면 다시 한다). 기록부가 바쁘면 요청을 남긴다.
    Result<void> RefreshPatches() noexcept;
    // 이 에셋의 보일 진단만 남겨 마커와 상태를 바꾼다.
    Result<void> Show(nodegraph::GraphDiagnosticList& diagnostics) noexcept;

    Allocator& allocator_;
    SoundGraphEditorCheckerArgs args_{};
    // 캔버스에 준 진단이다. 같으면 캔버스를 건드리지 않는다.
    nodegraph::GraphDiagnosticList shown_;
    // 부르는 Patch의 문서 사본이다(모으기 전이면 null). roots_는 그때 문서가 직접 부르던 목록이다.
    UniquePtr<soundgraph::SoundGraphPatchSources> patches_;
    Array<Guid> roots_;
    Array<EditorPackageStamp> stamps_;
    String message_;
    SoundGraphCheckState state_ = SoundGraphCheckState::Unknown;
    uint64 indexRevision_ = 0;
    uint64 checks_ = 0;
    uint64 patchRevision_ = 0;
    bool started_ = false;
    bool checkPending_ = false;
    bool refreshPending_ = false;
    bool gatherPending_ = false;
};

} // namespace rocks::editor

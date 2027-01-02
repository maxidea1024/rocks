#pragma once

#include "Extensions/MeshEditorExtensionRegistry.h"
#include "Collision/CollisionWorker.h"
#include "MeshEditorWindow.h"

#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetKindToken.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>

#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

class AssetKindRegistry;
class EditorNotifications;
class EditorPreviewViewport;
class EditorViewportModuleApi;
class MaterialParameterEditor;
class MenuRegistry;
class RelatedAssetHistory;
class ShellExtensions;

// 메시 편집기 모듈의 셸 등록이다(Docs/Design/MeshEditor 6.4–6.6절 MX1): 명령 셋 둘
// (Strata.StaticMeshEditor·Strata.SkeletalMeshEditor)과 툴바 묶음(10.13절 7),
// StaticMesh·SkeletalMesh 종류(셸 테이블에서 옮겨 온 표시 이름·아이콘·색·분류 — open·create 비움),
// SkeletalMeshLodSettings 종류(새로 만들 수 있고 일반 속성 창으로 연다),
// 에셋 편집기 둘 (StaticMeshEditor·SkeletalMeshEditor — MeshEditorWindow)을 올리고 놓는다. 소유
// 스레드 전용이다.
//
// 사용 예(모듈 Startup·Shutdown):
//   (void)registration.Register({.extensions = shell->Extensions(), .kinds = shell->AssetKinds(),
//                                .commands = shell->Commands(), .menus = shell->Menus()},
//                               context.Lease());
//   registration.Release();
class MeshEditorRegistration final {
public:
    // 셸 재료다(Release까지 산다).
    struct Shell {
        ShellExtensions& extensions;
        AssetKindRegistry& kinds;
        EditorCommands& commands;
        MenuRegistry& menus;
        // LOD로 읽을 수 있는 메시 파일 형식이다(없으면 LOD Import가 꺼진다).
        const MeshFileReaderRegistry* readers = nullptr;
        // Preview Scene Settings 탭을 만든다(없으면 그 탭이 없다).
        EditorViewportModuleApi* viewports = nullptr;
        // 머티리얼의 파라미터를 고친다(없으면 Find/Replace가 머티리얼을 고치지 못한다).
        MaterialParameterEditor* materialParameters = nullptr;
        // 천 칠하기 설정을 고치는 모듈이다(없으면 칠하기 설정 자리에 안내 글이 있다).
        MeshSettingsServices settingsServices{};
        // 에셋을 만들지 못했다고 알릴 곳이다(없으면 로그만 남는다).
        EditorNotifications* notifications = nullptr;
        // 연 에셋의 기록이다(없으면 관련 에셋 줄이 없다 — 20장).
        RelatedAssetHistory* relatedAssets = nullptr;
    };

    explicit MeshEditorRegistration(Allocator& allocator) noexcept;
    ~MeshEditorRegistration() noexcept;

    MeshEditorRegistration(const MeshEditorRegistration&) = delete;
    MeshEditorRegistration& operator=(const MeshEditorRegistration&) = delete;

    // 명령 셋 둘 → 툴바 → 종류 셋과 편집기 둘을 올린다. 오류: 두 번 AlreadyExists, 각 등록의
    // 오류(올린 것은 모두 놓는다 — 셸 테이블에 메시 줄이 남아 있으면 종류 등록이 AlreadyExists).
    Result<void> Register(const Shell& shell, ModuleLease lease) noexcept;

    // 편집기(host가 그 창 내용을 놓는다)·종류·명령 셋 등록을 놓는다. 올리지 않았으면 아무것도 하지
    // 않는다.
    void Release() noexcept;

    // 스킨 메시 편집기의 확장이다(Docs/Design/MeshModeling 4.1절). Register 앞뒤로 언제든 더한다.
    MeshEditorExtensionRegistry& MeshExtensions() noexcept {
        return meshExtensions_;
    }

    bool IsRegistered() const noexcept {
        return extensions_ != nullptr;
    }

    // docks를 내용으로 둔 살아 있는 창이다(메뉴 문맥에서 창을 찾는다). 없거나 docks가 null이면 빈
    // 값이다.
    SharedPtr<MeshEditorWindow> FindWindow(const ui::DockManager* docks) const noexcept;

    // viewport를 Viewport 탭에 둔 살아 있는 창이다(미리보기 툴바 문맥에서 창을 찾는다). 다른
    // 편집기의 viewport이거나 null이면 빈 값이다.
    SharedPtr<MeshEditorWindow> FindWindow(const EditorPreviewViewport* viewport) const noexcept;

    // 명령 셋이다(첫 Register 전이면 null — 시험).
    const ui::CommandSet* StaticCommandSet() const noexcept {
        return staticCommands_.Get();
    }

    const ui::CommandSet* SkeletalCommandSet() const noexcept {
        return skeletalCommands_.Get();
    }

private:
    Result<AssetEditorContent> Make(MeshEditorKind kind, const AssetEditorArgs& args) noexcept;
    // self-test 내용 검사다(content가 이 등록이 만든 kind 종류의 창 내용이면 그 창 검사 — 아니면
    // Error와 거짓).
    bool SelfCheck(MeshEditorKind kind, ui::Element& content,
                   const PanelSelfCheckContext& context) noexcept;
    // 명령 셋 둘을 만들고(첫 Register) 셸에 올린다(6.6절).
    Result<void> RegisterCommands(const Shell& shell, const ModuleLease& lease) noexcept;
    // 종류 하나와 편집기 하나를 올린다(6.4·6.5절).
    Result<void> RegisterKind(const Shell& shell, MeshEditorKind kind, const ModuleLease& lease,
                              AssetKindToken& kindToken, ShellExtensionToken& editorToken) noexcept;
    // 정적 메시 썸네일을 올린다(Docs/Design/RocksStrata 52장).
    Result<void> RegisterThumbnail(const Shell& shell, const ModuleLease& lease) noexcept;
    // 올린 모든 토큰을 놓는다(Release·등록 실패 되감기 — 셋 정의는 남는다).
    void ReleaseTokens() noexcept;

    Allocator& allocator_;
    // Register가 받은 셸 재료다(Release까지).
    ShellExtensions* extensions_ = nullptr;
    const MeshFileReaderRegistry* readers_ = nullptr;
    const EditorCommands* commands_ = nullptr;
    EditorViewportModuleApi* viewports_ = nullptr;
    MaterialParameterEditor* materialParameters_ = nullptr;
    MeshSettingsServices settingsServices_{};
    RelatedAssetHistory* relatedAssets_ = nullptr;
    // 창들이 함께 쓴다(창을 모두 놓은 뒤 멈춘다).
    CollisionWorker collisionWorker_;
    // 명령 셋 정의다(첫 Register가 만든다 — 다시 시작하면 같은 정의를 올린다, 6.6절 3).
    SharedPtr<ui::CommandSet> staticCommands_;
    SharedPtr<ui::CommandSet> skeletalCommands_;
    // 만든 창 내용이다(메뉴와 self-test 검사가 창 내용으로 찾는다 — 놓인 창은 다음 Make가 치운다).
    Array<WeakPtr<MeshEditorWindow>> windows_;
    // 등록을 놓으면 windows_에서 뺀다.
    MeshEditorExtensionRegistry meshExtensions_;
    AssetKindToken staticKind_;
    AssetKindToken skeletalKind_;
    AssetKindToken lodSettingsKind_;
    ShellExtensionToken staticEditor_;
    ShellExtensionToken skeletalEditor_;
    ShellExtensionToken staticThumbnail_;
    ShellExtensionToken skeletalThumbnail_;
    CommandSetToken staticCommandsToken_;
    CommandSetToken skeletalCommandsToken_;
    MenuOwnerToken menuOwner_;
};

} // namespace rocks::editor

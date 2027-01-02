#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshEditorRegistration.h"

#include "EditorMeshLog.h"
#include "MeshEditorCommands.h"
#include "SkeletalMeshLodSettingsKind.h"
#include "Sockets/MeshSocketTools.h"

#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorMesh/MeshEditorIds.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/MeshThumbnail.h>

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/NativeClass.h>
#include <SkeletonView/RelatedAssetBar.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/ThemeColors.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.generated.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>

namespace rocks::editor {

namespace {

// 메시 종류다(셸 테이블에서 옮겨 왔다 — 같은 Loc 키·아이콘·색·분류, 6.4절).
constexpr TextLiteral StaticMeshKindText = Loc("AssetKind.StaticMesh", "Static Mesh");
constexpr TextLiteral SkeletalMeshKindText = Loc("AssetKind.SkeletalMesh", "Skeletal Mesh");
constexpr ui::VectorImageKey StaticMeshKindIcon =
    ui::VectorImageKey::FromPath("AssetBrowser/StaticMesh");
constexpr ui::VectorImageKey SkeletalMeshKindIcon =
    ui::VectorImageKey::FromPath("AssetBrowser/SkeletalMesh");
// 편집기 표시 이름이다(UE GetBaseToolkitName — 띄어쓰기도 UE대로, 6.1절).
constexpr TextLiteral StaticMeshEditorDisplayText =
    Loc("StaticMeshEditor.Name", "StaticMesh Editor");
constexpr TextLiteral SkeletalMeshEditorDisplayText =
    Loc("SkeletalMeshEditor.Name", "SkeletalMeshEditor");
// 기본 배치의 판이다. 바뀐 종류만 올린다(저장한 배치를 버린다). 스킨 메시는 판 2부터 Preview Scene
// Settings 탭이, 판 3부터 Skeleton Tree 탭이(17.4절 1), 판 4부터 고른 것의 Details 탭이(17.8절 1),
// 판 5부터 Morph Target Previewer 탭이(17.10절), 판 6부터 Anim Curves 탭이(17.11절), 판 7부터
// Find/Replace 탭의 닫힌 자리가 있고(17.12절), 정적 메시는 판 3부터 Socket Manager 탭이
// 있다(16.5절 2).
constexpr uint32 StaticMeshLayoutVersion = 3;
constexpr uint32 SkeletalMeshLayoutVersion = 7;
// 메시 썸네일을 그리는 법의 판이다(그림이 달라지게 고치면 올린다).
constexpr uint32 MeshThumbnailVersion = 1;

// 종류별 등록 값이다.
struct MeshEditorKindRow {
    TypeId type;
    TextLiteral kindText;
    ui::VectorImageKey icon;
    ui::ThemeSlot tint;
    AssetCategory category;
    StringView editorName;
    TextLiteral editorText;
    // 레벨 viewport에 끌어 놓으면 만드는 Actor다(RocksStrata 42.10절 2).
    AssetPlacement placement;
};

MeshEditorKindRow MeshEditorRowOf(MeshEditorKind kind) noexcept {
    if (kind == MeshEditorKind::Skeletal) {
        return {ObjectTypeIdOf<SkeletalMesh>(),
                SkeletalMeshKindText,
                SkeletalMeshKindIcon,
                ui::ThemeSlot::AccentPink,
                AssetCategory::Animation,
                SkeletalMeshEditorName,
                SkeletalMeshEditorDisplayText,
                {.actor = ObjectTypeIdOf<SkeletalMeshActor>(), .rootField = "skinnedAsset"}};
    }

    return {ObjectTypeIdOf<StaticMesh>(),
            StaticMeshKindText,
            StaticMeshKindIcon,
            ui::ThemeSlot::AccentBlue,
            AssetCategory::Basic,
            StaticMeshEditorName,
            StaticMeshEditorDisplayText,
            {.actor = ObjectTypeIdOf<StaticMeshActor>(), .rootField = "staticMesh"}};
}

} // namespace

MeshEditorRegistration::MeshEditorRegistration(Allocator& allocator) noexcept
    : allocator_(allocator), collisionWorker_(allocator), windows_(allocator),
      meshExtensions_(allocator) {
    meshExtensions_.SetOnRemoved(
        Delegate<void(uint64)>::CreateLambda([this](uint64 handle) noexcept {
            for (const WeakPtr<MeshEditorWindow>& weak : windows_) {
                if (const SharedPtr<MeshEditorWindow> window = weak.Lock()) {
                    window->RemoveExtension(handle);
                }
            }
        }));
}

MeshEditorRegistration::~MeshEditorRegistration() noexcept {
    Release();
}

Result<void> MeshEditorRegistration::Register(const Shell& shell, ModuleLease lease) noexcept {
    if (IsRegistered()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    // 명령 셋 → 툴바 → 종류·편집기(정적) → 종류·편집기(스킨) → LOD 설정 종류 → 썸네일 순서다.
    // 하나라도 실패하면 올린 것을 모두 놓는다(6.5절 3).
    Result<void> ready = RegisterCommands(shell, lease);
    if (ready) {
        // 툴바는 host가 창을 열 때 등록한다(등록 전 이름에도 더한다 — RocksStrata 25장 STD74).
        auto owner = RegisterMeshEditorToolBars(shell.menus, lease, *this);
        if (owner) {
            menuOwner_ = Move(owner.Value());
        } else {
            ready = Result<void>::Failure(owner.Error());
        }
    }

    if (ready) {
        ready = RegisterKind(shell, MeshEditorKind::Static, lease, staticKind_, staticEditor_);
    }

    if (ready) {
        ready =
            RegisterKind(shell, MeshEditorKind::Skeletal, lease, skeletalKind_, skeletalEditor_);
    }

    if (ready) {
        auto kind = RegisterSkeletalMeshLodSettingsKind(allocator_, shell.extensions, shell.kinds,
                                                        shell.notifications, lease);
        if (kind) {
            lodSettingsKind_ = Move(kind.Value());
        } else {
            ready = Result<void>::Failure(kind.Error());
        }
    }

    if (ready) {
        ready = RegisterThumbnail(shell, lease);
    }

    if (!ready) {
        ReleaseTokens();
        return ready;
    }

    extensions_ = &shell.extensions;
    readers_ = shell.readers;
    commands_ = &shell.commands;
    viewports_ = shell.viewports;
    materialParameters_ = shell.materialParameters;
    settingsServices_ = shell.settingsServices;
    relatedAssets_ = shell.relatedAssets;
    return Result<void>::Success();
}

void MeshEditorRegistration::Release() noexcept {
    ReleaseTokens();
    extensions_ = nullptr;
    readers_ = nullptr;
    commands_ = nullptr;
    viewports_ = nullptr;
    materialParameters_ = nullptr;
    settingsServices_ = {};
    relatedAssets_ = nullptr;
}

void MeshEditorRegistration::ReleaseTokens() noexcept {
    skeletalThumbnail_.Reset();
    staticThumbnail_.Reset();
    // 편집기 등록을 먼저 놓는다(host가 그 창 내용을 놓는다).
    staticEditor_.Reset();
    skeletalEditor_.Reset();
    staticKind_.Reset();
    skeletalKind_.Reset();
    lodSettingsKind_.Reset();
    menuOwner_.Reset();
    staticCommandsToken_.Reset();
    skeletalCommandsToken_.Reset();
    collisionWorker_.Stop();
}

Result<void> MeshEditorRegistration::RegisterCommands(const Shell& shell,
                                                      const ModuleLease& lease) noexcept {
    // 셋은 첫 Register에서 한 번 만든다(다시 올리면 같은 셋 — 6.6절 3).
    if (!staticCommands_ || !skeletalCommands_) {
        auto made = SharedPtr<ui::CommandSet>::TryMake(allocator_, allocator_);
        auto skeletal = SharedPtr<ui::CommandSet>::TryMake(allocator_, allocator_);
        if (!made || !skeletal) {
            const ErrorCode error = !made ? made.Error() : skeletal.Error();
            Log::Error(LogEditorMesh, "The mesh editor command sets could not be made ({Error})",
                       ErrorCodeName(error));
            return Result<void>::Failure(error);
        }

        staticCommands_ = Move(made.Value());
        skeletalCommands_ = Move(skeletal.Value());
    }

    Result<void> defined = DefineMeshEditorCommands(MeshEditorKind::Static, *staticCommands_);
    if (defined) {
        defined = DefineMeshEditorCommands(MeshEditorKind::Skeletal, *skeletalCommands_);
    }

    if (!defined) {
        return defined;
    }

    auto staticToken =
        shell.commands.RegisterSet(StaticMeshEditorCommandSetName, *staticCommands_, lease);
    if (!staticToken) {
        Log::Error(LogEditorMesh,
                   "The static mesh editor commands could not be registered ({Error})",
                   ErrorCodeName(staticToken.Error()));
        return Result<void>::Failure(staticToken.Error());
    }

    staticCommandsToken_ = Move(staticToken.Value());
    auto skeletalToken =
        shell.commands.RegisterSet(SkeletalMeshEditorCommandSetName, *skeletalCommands_, lease);
    if (!skeletalToken) {
        Log::Error(LogEditorMesh,
                   "The skeletal mesh editor commands could not be registered ({Error})",
                   ErrorCodeName(skeletalToken.Error()));
        return Result<void>::Failure(skeletalToken.Error());
    }

    skeletalCommandsToken_ = Move(skeletalToken.Value());
    return Result<void>::Success();
}

Result<void> MeshEditorRegistration::RegisterKind(const Shell& shell, MeshEditorKind kind,
                                                  const ModuleLease& lease,
                                                  AssetKindToken& kindToken,
                                                  ShellExtensionToken& editorToken) noexcept {
    const MeshEditorKindRow row = MeshEditorRowOf(kind);
    auto registered = shell.kinds.Register({.type = row.type,
                                            .displayName = Text(row.kindText),
                                            .icon = row.icon,
                                            .tint = row.tint,
                                            .categories = AssetCategoryBit(row.category),
                                            .open = {},
                                            .create = {},
                                            .placement = row.placement,
                                            .lease = lease});
    if (!registered) {
        Log::Error(LogEditorMesh, "The {Kind} asset kind could not be registered ({Error})",
                   Text(row.kindText).SourcePattern(), ErrorCodeName(registered.Error()));
        return Result<void>::Failure(registered.Error());
    }

    kindToken = Move(registered.Value());
    MeshEditorRegistration* self = this;
    auto editor = shell.extensions.RegisterAssetEditor(
        row.type,
        {.name = row.editorName,
         .displayName = Text(row.editorText),
         .make = AssetEditorFactory::CreateLambda(
             [self, kind](const AssetEditorArgs& args) noexcept { return self->Make(kind, args); }),
         .layoutVersion =
             kind == MeshEditorKind::Static ? StaticMeshLayoutVersion : SkeletalMeshLayoutVersion,
         .selfCheck = AssetEditorSelfCheck::CreateLambda(
             [self, kind](ui::Element& content, const PanelSelfCheckContext& context) noexcept {
                 return self->SelfCheck(kind, content, context);
             }),
         .lease = lease});
    if (!editor) {
        Log::Error(LogEditorMesh, "The {Editor} could not be registered ({Error})", row.editorName,
                   ErrorCodeName(editor.Error()));
        return Result<void>::Failure(editor.Error());
    }

    editorToken = Move(editor.Value());
    return Result<void>::Success();
}

Result<void> MeshEditorRegistration::RegisterThumbnail(const Shell& shell,
                                                       const ModuleLease& lease) noexcept {
    const auto add = [&shell, &lease](TypeId type, MeshThumbnailKind kind,
                                      ShellExtensionToken& token) noexcept -> Result<void> {
        const TypeId types[] = {type};
        auto thumbnail = shell.extensions.RegisterAssetThumbnail(
            Span<const TypeId>(types),
            {.make =
                 AssetThumbnailMaker::CreateLambda([kind](const AssetThumbnailArgs& args) noexcept {
                     return MakeMeshThumbnail(args, {.mesh = args.asset, .kind = kind});
                 }),
             .version = MeshThumbnailVersion,
             .lease = lease});
        if (!thumbnail) {
            return Result<void>::Failure(thumbnail.Error());
        }

        token = Move(thumbnail.Value());
        return Result<void>::Success();
    };
    Result<void> added =
        add(ObjectTypeIdOf<StaticMesh>(), MeshThumbnailKind::Static, staticThumbnail_);
    if (added) {
        added =
            add(ObjectTypeIdOf<SkeletalMesh>(), MeshThumbnailKind::Skeletal, skeletalThumbnail_);
    }

    if (!added) {
        Log::Error(LogEditorMesh, "The mesh thumbnails could not be registered ({Error})",
                   ErrorCodeName(added.Error()));
    }

    return added;
}

Result<AssetEditorContent> MeshEditorRegistration::Make(MeshEditorKind kind,
                                                        const AssetEditorArgs& args) noexcept {
    auto window = SharedPtr<MeshEditorWindow>::TryMake(allocator_, allocator_);
    if (!window) {
        return Result<AssetEditorContent>::Failure(window.Error());
    }

    if (auto built = window.Value()->Build(
            {.kind = kind,
             .editor = &args,
             .extensions = extensions_,
             .readers = readers_,
             .commands = commands_,
             .viewports = viewports_,
             .materialParameters = materialParameters_,
             .settingsServices = settingsServices_,
             .commandSet = kind == MeshEditorKind::Skeletal ? skeletalCommands_ : staticCommands_,
             .collisionWorker = &collisionWorker_,
             .relatedAssets = relatedAssets_,
             .meshExtensions = &meshExtensions_});
        !built) {
        return Result<AssetEditorContent>::Failure(built.Error());
    }

    // 메뉴와 self-test 검사가 찾을 수 있게 약하게 쥔다(놓인 창은 여기서 치운다).
    for (usize index = windows_.Size(); index > 0; --index) {
        if (!windows_[index - 1].Lock()) {
            (void)windows_.TryRemoveAt(index - 1);
        }
    }

    if (auto kept = windows_.TryPushBack(WeakPtr<MeshEditorWindow>(window.Value())); !kept) {
        window.Value()->Release();
        return Result<AssetEditorContent>::Failure(kept.Error());
    }

    // 창 내용 객체는 release가 쥔다(host가 release를 부른 뒤 놓는다).
    SharedPtr<MeshEditorWindow> kept = window.Value();
    auto release = Delegate<void()>::TryCreateLambda(
        allocator_, [kept = Move(kept)]() noexcept { kept->Release(); });
    if (!release) {
        window.Value()->Release();
        return Result<AssetEditorContent>::Failure(release.Error());
    }

    // 창 명령 목록이다(6.6절 4). 바인딩이 없는 host(시험)는 명령 없이 연다.
    SharedPtr<ui::CommandList> commands;
    if (args.bindings != nullptr) {
        auto list = MakeMeshEditorCommandList(allocator_, kind,
                                              kind == MeshEditorKind::Skeletal ? skeletalCommands_
                                                                               : staticCommands_,
                                              *args.bindings, window.Value());
        if (!list) {
            window.Value()->Release();
            return Result<AssetEditorContent>::Failure(list.Error());
        }

        commands = Move(list.Value());
    }

    const SharedPtr<ui::DockManager>& docks = window.Value()->Docks();
    const MeshSocketTools* sockets = window.Value()->Sockets();
    AssetEditorContent content{
        .element = SharedPtr<ui::Element>(docks),
        .commands = Move(commands),
        .elementCommands = sockets != nullptr ? sockets->Commands() : nullptr,
        .docks = docks,
        .toolBarEnd = SharedPtr<ui::Element>(window.Value()->RelatedAssets()),
        .release = Move(release.Value())};
    // 적용하지 않은 LOD 설정은 닫기 전에 묻는다(9.7절·19.1절 3).
    const WeakPtr<MeshEditorWindow> weak(window.Value());
    content.hasUnapplied = Delegate<bool()>::CreateLambda([weak]() noexcept {
        const SharedPtr<MeshEditorWindow> live = weak.Lock();
        return live && live->HasUnapplied();
    });
    content.confirmClose = Delegate<Result<void>(AssetEditorCloseReply&&)>::CreateLambda(
        [weak](AssetEditorCloseReply&& reply) noexcept {
            const SharedPtr<MeshEditorWindow> live = weak.Lock();
            return live ? live->AskBeforeClose(Move(reply))
                        : Result<void>::Failure(ErrorCode::NotReady);
        });

    if (!window.Value()->Extensions().IsEmpty()) {
        content.confirmSave = Delegate<Result<void>(AssetEditorCloseReply&&)>::CreateLambda(
            [weak](AssetEditorCloseReply&& reply) noexcept {
                const SharedPtr<MeshEditorWindow> live = weak.Lock();
                auto ready =
                    live ? live->PrepareSave() : Result<void>::Failure(ErrorCode::NotReady);
                if (ready) {
                    reply.ExecuteIfBound(true);
                }

                return ready;
            });
        content.saveEnded = Delegate<void(bool)>::CreateLambda([weak](bool) noexcept {
            if (const SharedPtr<MeshEditorWindow> live = weak.Lock()) {
                live->FinishSave();
            }
        });
    }

    return Result<AssetEditorContent>::Success(Move(content));
}

SharedPtr<MeshEditorWindow>
MeshEditorRegistration::FindWindow(const ui::DockManager* docks) const noexcept {
    for (const WeakPtr<MeshEditorWindow>& weak : windows_) {
        SharedPtr<MeshEditorWindow> window = weak.Lock();
        if (docks != nullptr && window && window->Docks().Get() == docks) {
            return window;
        }
    }

    return {};
}

SharedPtr<MeshEditorWindow>
MeshEditorRegistration::FindWindow(const EditorPreviewViewport* viewport) const noexcept {
    for (const WeakPtr<MeshEditorWindow>& weak : windows_) {
        SharedPtr<MeshEditorWindow> window = weak.Lock();
        if (viewport != nullptr && window && window->Viewport().Get() == viewport) {
            return window;
        }
    }

    return {};
}

bool MeshEditorRegistration::SelfCheck(MeshEditorKind kind, ui::Element& content,
                                       const PanelSelfCheckContext& context) noexcept {
    const SharedPtr<MeshEditorWindow> window =
        FindWindow(ui::ElementCast<ui::DockManager>(&content));
    if (window && window->Kind() == kind) {
        return window->SelfCheck(context);
    }

    Log::Error(LogEditorMesh, "The mesh editor self check got content it did not make");
    return false;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class MeshBatchJobs;
class MeshBatchProgress;
class MeshBatchPrompts;
struct MeshBatchSummary;
struct PanelServices;

// 열린 레벨의 묶음을 갱신할 수 없는 까닭이다(메뉴 툴팁).
enum class MeshBatchOffReason : uint8 {
    None,
    NoLevel,
    ReadOnlyLevel,
    Tryout
};

// 레벨 메시 묶기 메뉴의 동작이다(Docs/Design/RocksStrata 56.3절 — UE LevelInstanceEditor의 Packed
// Level 명령). 셸 재료로 지금 할 수 있는지 보고, 저장 물음과 경로 대화상자를 거쳐 묶은 뒤 결과를
// 알림으로 보인다. 물음은 답을 기다리지 않고 돌아오며, 답이 오면 상태를 다시 본다. UI 스레드
// 전용이다.
//
// 사용 예:
//   MeshBatchCommands commands(allocator, Move(services), notifications, prompts);
//   if (!commands.LevelToBatch(selected).IsNull()) { commands.CreateFrom(level, owner); }
//
// 수명: 모듈이 쥔다. 열린 물음이 이 객체를 가리키므로 셸 실행이 끝난 뒤에 부순다.
class MeshBatchCommands final {
public:
    // 셸 재료를 준다. 셸이 실행 중이 아니면 null이다.
    using ServicesSource = Delegate<const PanelServices*()>;

    MeshBatchCommands(Allocator& allocator, ServicesSource&& services,
                      EditorNotifications& notifications, MeshBatchPrompts& prompts) noexcept;

    MeshBatchCommands(const MeshBatchCommands&) = delete;
    MeshBatchCommands& operator=(const MeshBatchCommands&) = delete;

    // 레벨 메뉴에 항목을 보일 때 그 레벨이다. 하나만 골랐고 Tryout 중이 아닐 때만이다(아니면
    // null).
    AssetId LevelToBatch(Span<const AssetId> selected) const noexcept;
    // prefab 메뉴에 항목을 보일 때 그 prefab이다. 묶음 하나만 골랐고 Tryout 중이 아닐 때만이다.
    AssetId PrefabToRebuild(Span<const AssetId> selected) const noexcept;
    // level을 쓰는 묶음 prefab이 있는지다. 색인을 훑으므로 메뉴를 채울 때 한 번만 부른다.
    bool HasBatchesOf(AssetId level) const noexcept;
    // 편집 레벨에서 고른 것이 모두 묶음 Actor인지다(Tryout 중에는 거짓).
    bool HasSelectedActors() const noexcept;
    // 열린 레벨의 묶음을 고칠 수 없는 까닭이다.
    MeshBatchOffReason OpenLevelOffReason() const noexcept;

    // level을 묶을 새 prefab의 경로를 묻고 만든다. owner는 메뉴를 연 요소다.
    void CreateFrom(AssetId level, const WeakPtr<ui::Element>& owner) noexcept;
    // level을 쓰는 묶음 prefab을 모두 갱신한다.
    void UpdateBatchesOf(AssetId level) noexcept;
    // 묶음 prefab을 원본에서 다시 만든다(손으로 고친 것을 되돌린다).
    void RebuildPrefab(AssetId prefab) noexcept;
    // 편집 레벨에서 고른 묶음 Actor를 원본에서 다시 만든다.
    void RebuildSelectedActors() noexcept;
    // 열린 레벨에 놓인 묶음 Actor와, 저장된 레벨이 쓰는 묶음 prefab을 갱신한다.
    void UpdateOpenLevel() noexcept;

private:
    // 묶기를 할 수 있는 셸 재료다(없거나 Tryout 중이면 null).
    const PanelServices* ReadyServices() const noexcept;
    // 물음 뒤에 할 수 없게 되었으면 Warning을 남기고 null이다.
    const PanelServices* ServicesFor(StringView work) const noexcept;
    // 고른 묶음 Actor를 out에 담는다. 하나라도 묶음이 아니면 거짓이다.
    bool CollectSelected(const PanelServices& services, Array<ObjectHandle>& out) const noexcept;
    Result<void> CollectBatchesOf(const PanelServices& services, AssetId level,
                                  Array<AssetId>& out) const noexcept;
    // 열린 레벨이고 저장하지 않은 편집이 있는지다.
    static bool IsDirtyOpenLevel(const PanelServices& services, AssetId level) noexcept;
    // prefab이나 그 원본에 저장하지 않은 편집이 있는지다.
    static bool HasUnsavedEdits(const PanelServices& services,
                                Span<const AssetId> prefabs) noexcept;
    // ask면 저장을 물은 뒤, 아니면 바로 next를 부른다.
    static void AfterSaving(const PanelServices& services, bool ask,
                            Delegate<void()>&& next) noexcept;
    // level 옆의 비어 있는 첫 이름이다.
    Result<void> SuggestPath(const PanelServices& services, AssetId level, String& folder,
                             String& name) const noexcept;

    void CreateNow(AssetId level) noexcept;
    void UpdateNow(AssetId level) noexcept;
    void RebuildNow(AssetId prefab) noexcept;
    void UpdateOpenLevelNow() noexcept;
    MeshBatchJobs MakeJobs(const PanelServices& services,
                           MeshBatchProgress& progress) const noexcept;
    void ReportFailure(StringView work, ErrorCode error) noexcept;

    Allocator& allocator_;
    ServicesSource services_;
    EditorNotifications& notifications_;
    MeshBatchPrompts& prompts_;
    // 경로 대화상자에서 고른 경로다. 저장 물음의 답을 기다리는 동안 쥔다.
    String newPath_;
};

} // namespace rocks::editor

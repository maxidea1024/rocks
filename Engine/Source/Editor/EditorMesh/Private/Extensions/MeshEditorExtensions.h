#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorMesh/MeshEditorExtension.h>
#include <EditorMesh/MeshEditorHost.h>

namespace rocks::editor {

// 메시 편집기 창 하나에 붙은 확장들이다(Docs/Design/MeshModeling 4.1절). 창이 갖고, 메시의 원본이나
// 본을 고치는 창의 부품이 빌려 BeforeMeshEdit을 부른다. 확장이 없으면 모든 물음이 "아무 일
// 없음"이다. UI 스레드 전용이다.
//
// 사용 예(원본을 고치는 명령):
//   if (extensions != nullptr && !extensions->BeforeMeshEdit("Remove LOD")) {
//       return;   // 까닭은 이미 로그에 있다
//   }
//   ...Transaction을 연다...
class MeshEditorExtensions final {
public:
    explicit MeshEditorExtensions(Allocator& allocator) noexcept;
    ~MeshEditorExtensions() noexcept;

    MeshEditorExtensions(const MeshEditorExtensions&) = delete;
    MeshEditorExtensions& operator=(const MeshEditorExtensions&) = delete;

    // 확장을 더하고 그 탭을 docks에 등록한다(docks가 null이면 탭을 묻지 않는다). host는 확장이 보는
    // 창이고 확장보다 나중에 부순다(null이어도 된다 — 시험). 오류면 확장을 부수고 더한 탭을 뺀다:
    // RegisterTabs의 오류, 할당 실패.
    Result<void> Add(uint64 handle, ModuleLease lease, UniquePtr<MeshEditorHost>&& host,
                     UniquePtr<MeshEditorExtension>&& extension, ui::DockManager* docks) noexcept;
    // 등록을 놓은 확장의 탭을 빼고 부순다. 없으면 아무것도 하지 않는다.
    void Remove(uint64 handle, ui::DockManager* docks) noexcept;
    // 모두 부순다. 탭은 창과 함께 사라지므로 빼지 않는다(배치를 저장할 수 있게).
    void Release() noexcept;

    bool IsEmpty() const noexcept {
        return entries_.IsEmpty();
    }

    // 처음으로 도구를 가진 확장의 도구다(없으면 null).
    EditorPreviewViewportTool* ViewportTool() const noexcept;
    void Tick(double seconds) noexcept;
    bool NeedsTick() const noexcept;
    bool IsToolActive() const noexcept;
    bool HasUnapplied() const noexcept;

    // command는 로그에 쓰는 이름이다. 오류면 Warning을 남기고, 부른 명령은 그만둔다.
    Result<void> BeforeMeshEdit(StringView command) noexcept;
    // 하나라도 오류면 이미 부른 것에 AfterSave를 부르고 그 오류를 준다.
    Result<void> BeforeSave() noexcept;
    void AfterSave() noexcept;
    Result<void> ApplyBeforeClose() noexcept;

    // 모든 확장의 셸 self-test다. 하나가 실패해도 나머지를 본다.
    bool SelfCheck(const PanelSelfCheckContext& context) noexcept;

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : tabs(allocator) {
        }

        // 선언의 거꾸로 부서진다: 확장, host, 코드 lease 차례다.
        ModuleLease lease{};
        uint64 handle = 0;
        // 확장이 더한 탭의 id다.
        Array<String> tabs;
        UniquePtr<MeshEditorHost> host;
        UniquePtr<MeshEditorExtension> extension;
    };

    // docks에 있고 before에 없는 탭을 entry에 적는다.
    Result<void> FindAddedTabs(const ui::DockManager& docks, Span<const String> before,
                               Entry& entry) const noexcept;
    static void RemoveTabs(Entry& entry, ui::DockManager& docks) noexcept;

    Allocator& allocator_;
    Array<UniquePtr<Entry>> entries_;
};

} // namespace rocks::editor

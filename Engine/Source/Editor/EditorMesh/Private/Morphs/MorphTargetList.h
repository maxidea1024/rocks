#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class CommandList;
class HeaderRow;
class ListView;
class MenuAnchor;
class MenuBuilder;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class EditorCommands;
class MorphTargetEdits;
class MorphTargetImport;
class MorphTargetRow;
class MorphTargetState;
struct MorphTargetInfo;
enum class AssetReimportMode : uint8;

inline constexpr float MorphTargetRowHeight = 24.0f;

// 열 머리의 열 차례다.
inline constexpr usize MorphTargetNameColumn = 0;
inline constexpr usize MorphTargetWeightColumn = 1;
inline constexpr usize MorphTargetAutoColumn = 2;
inline constexpr usize MorphTargetVerticesColumn = 3;

// Morph Target Previewer 탭의 목록이다(Docs/Design/MeshEditor 17.10절 MX9f1): 열 머리, 여럿 고르기,
// 이름으로 찾기, 이름 바꾸기·지우기·복사 메뉴와 F2·Delete 키(MX9f2), 파일로 넣은 morph의 LOD마다의
// 임포트 메뉴(MX9f3). 항목과 가중치는
// MorphTargetState의 것이고, 고른 것은 목록이 갖는다. 고른 것은 이름으로 남아 문서를 다시 읽어도
// 그대로고, 이름을 바꾸면 새 이름을 따른다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto list = SharedPtr<MorphTargetList>::TryMake(allocator, allocator,
//   MorphTargetList::Args{...}); ROCKS_RETURN_IF_ERROR(list.Value()->Initialize());
//   ROCKS_RETURN_IF_ERROR(list.Value()->SetSearchText("smile"));
class MorphTargetList final : public ui::Element, public ui::TableRowSource {
    ROCKS_UI_ELEMENT(MorphTargetList, ui::Element)

public:
    // commands는 목록보다 오래 산다. null이면 F2·Delete 키가 없다(Warning).
    struct Args {
        SharedPtr<MorphTargetState> state{};
        SharedPtr<MorphTargetEdits> edits{};
        SharedPtr<MorphTargetImport> import{};
        const EditorCommands* commands = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
    };

    MorphTargetList(Allocator& allocator, Args&& args) noexcept;
    ~MorphTargetList() noexcept override;

    // 머리와 목록을 짓고 지금 morph를 보인다. 오류: 두 번 AlreadyExists, 재료가 모자람
    // InvalidArgument, 할당·셰이핑·구독의 오류.
    Result<void> Initialize() noexcept;
    // 상태와 편집을 그만 듣는다. 요소가 더 살아 있어도 된다.
    void Disconnect() noexcept;

    // 이름에 text가 든 morph만 보인다(대소문자 무시, 비면 모두). 보이지 않게 된 것은 고른 것에서
    // 빠진다. 오류: 할당 실패(찾기는 그대로다).
    Result<void> SetSearchText(StringView text) noexcept;
    StringView SearchText() const noexcept {
        return searchText_.View();
    }

    MorphTargetState& State() const noexcept {
        return *args_.state;
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return args_.shaper;
    }

    const ui::Platform& PlatformServices() const noexcept {
        return args_.platform;
    }

    // 행 키의 morph다(목록에 없으면 null). 목록이 바뀔 때까지 산다.
    const MorphTargetInfo* InfoOf(uint64 key) const noexcept;

    // target에 weight를 쓴다. target이 고른 것이면 고른 것 모두에 쓴다. 화면의 메시에 없는 morph는
    // 건너뛴다.
    void WriteWeight(Name target, float weight) noexcept;
    // target과, 그것이 고른 것이면 고른 것 모두의 Auto를 켜거나 끈다.
    void WriteAutomatic(Name target, bool automatic) noexcept;

    // 고른 morph의 이름들이다(목록 차례). 오류: 할당 실패.
    Result<void> CollectSelected(Array<Name>& out) const noexcept;
    // 고른 이름마다 줄바꿈(\r\n)을 붙여 클립보드에 쓴다. 실패는 Warning으로 남긴다.
    void CopyNames() noexcept;
    // 고른 것이 있고 메시를 고칠 수 있는지다.
    bool CanEditSelected() const noexcept;
    // 고른 morph마다 차례로 새 이름을 묻는다. 실패는 Warning이나 알림으로 남긴다.
    void RenameSelected() noexcept;
    // 고른 morph를 모든 LOD에서 지운다. 실패는 Warning이나 알림으로 남긴다.
    void DeleteSelected() noexcept;

    // 새 morph를 LOD 0에 넣을 수 있는지다.
    bool CanImportNew() const noexcept;
    // 파일을 물어 새 morph를 LOD 0에 넣고 그 행을 고른다. 실패는 Warning이나 창으로 알린다.
    void ImportNew() noexcept;

    ui::HeaderRow* Header() const noexcept;
    ui::ListView* List() const noexcept;
    ui::MenuAnchor* ContextMenu() const noexcept;
    // 배치된 행이다(없으면 null).
    MorphTargetRow* FindRow(Name target) const noexcept;

    // ---- ui::Element ----

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;

    // ---- ui::TableRowSource ----

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Optional<uint32> FindRootIndex(uint64 key) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

private:
    // 보이는 morph 하나다. 키는 이름마다 바뀌지 않는다.
    struct Shown {
        uint64 key = 0;
        Name target{};
    };

    Result<void> BuildHeader() noexcept;
    Result<void> BuildContextMenu() noexcept;
    Result<void> MapCommands() noexcept;
    Result<SharedPtr<ui::Element>> MakeContextMenu() noexcept;
    // 고른 것이 모두 LOD 0에 파일로 넣은 morph이면 원본이 있는 LOD마다 하위 메뉴를 넣는다.
    Result<void> AddImportMenus(ui::MenuBuilder& menu) noexcept;
    bool CanImport() const noexcept;
    void ImportSelected(uint32 lod, AssetReimportMode mode) noexcept;
    void HandleImported(Name target) noexcept;
    Result<void> CollectShown(Array<Shown>& out) noexcept;
    // 상태에 맞춘다. 보일 morph가 그대로면 보이는 행의 값만 맞춘다.
    void Sync() noexcept;
    void SyncWeights() noexcept;
    void HandleColumnsChanged() noexcept;
    // 고른 morph의 이름이 바뀌었으면 새 이름의 행을 고른다.
    void HandleRenamed(Name from, Name to) noexcept;
    // 어느 행이든 가중치를 치거나 끄는 중이다. 그동안의 키는 칸의 것이다.
    bool IsChangingWeight() const noexcept;
    // 고칠 morph들이다: target이 고른 것이면 고른 것 모두, 아니면 target 하나다.
    Result<void> CollectWritten(Name target, Array<Name>& out) const noexcept;
    template <class Fn>
    void ForEachRow(Fn&& fn) const noexcept;

    Allocator& allocator_;
    Args args_;
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<ui::ListView> list_;
    SharedPtr<ui::MenuAnchor> contextMenu_;
    SharedPtr<ui::CommandList> commands_;
    String searchText_;
    // 이름마다의 번호다. 창이 사는 동안 늘기만 한다.
    HashMap<Name, uint32> serials_;
    // 보이는 morph들이다(목록 차례).
    Array<Shown> shown_;
};

} // namespace rocks::editor

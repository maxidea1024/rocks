#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "InputContextEditing.h"
#include "InputGamepadLink.h"
#include "InputMappingRowPlace.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <InputActions/InputKey.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <Object/EditObjects.h>
#include <Object/ObjectHandle.h>

namespace rocks::input {

class InputAction;
class InputContext;
struct InputBinding;
struct InputProfileBindings;

} // namespace rocks::input

namespace rocks::ui {

class Element;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class EditorAssetSession;
class InputKeyBox;
class ShellAssetEvents;

// 배치의 재료다. 포인터는 Release까지 산다.
struct InputContextLayoutArgs {
    EditDocument* document = nullptr;
    EditCommands* commands = nullptr;
    ObjectHandle context{};
    EditorAssetSession* assets = nullptr;
    // 액션 에셋의 이름이 바뀐 것을 안다. null이면 다음에 지을 때 새 이름이 보인다.
    ShellAssetEvents* assetEvents = nullptr;
    // 키를 듣는 동안 읽는 패드다. 비우면 패드 없이 듣는다.
    SharedPtr<InputGamepadLink> gamepads{};
    // 셸 알림으로 보일 글이다. 비면 로그만 남는다.
    Delegate<void(const Text&)> notify{};
};

// 입력 컨텍스트 창의 매핑 배치다(Docs/Design/InputActions 9.4절 — UE FActionMappingsNodeBuilderEx).
// 매핑을 액션마다 묶어 보인다: 목록 머리(더하기·비우기) 아래에 액션 머리(액션 고르기·더하기·
// 지우기), 그 아래에 매핑 줄(키·지우기), 펼치면 트리거·모디파이어·설정이다. 프로필의 매핑도 같은
// 모양이다. 편집은 모두 InputContextEditing이 한다.
//
// 문서나 매핑의 액션이 바뀌면 줄의 구성을 견주어, 달라졌을 때만 보기를 다시 짓게 한다. 다시 짓기
// 전의 줄이 부른 동작은 번호가 다른 매핑을 가리킬 수 있으므로 버린다. 키와 프로필 이름은 구성이
// 아니라서 줄을 둔 채 글만 고친다. 글상자를 떠나며 확정한 이름이 누르던 단추를 없애거나, 듣기가
// 삼키던 키의 뗌이 다른 곳으로 가지 않는다.
//
// 수명: SharedPtr로 만든다(줄이 약하게 잡는다). 세부 내용을 놓은(release) 뒤 Release를 부른다. UI
// 스레드 전용이다.
//
// 사용 예:
//   auto layout = SharedPtr<InputContextLayout>::TryMake(allocator, allocator);
//   auto started = layout.Value()->Start({.document = document, .commands = commands,
//                                         .context = object, .assets = session});
//   args.instanceLayouts = layout.Value()->Layouts();   // 세부 공장에 줄 AssetDetailsArgs
class InputContextLayout final : public EnableSharedFromThis<InputContextLayout>,
                                 private DocumentListener,
                                 private EditObserver {
public:
    explicit InputContextLayout(Allocator& allocator) noexcept;
    ~InputContextLayout() noexcept;

    InputContextLayout(const InputContextLayout&) = delete;
    InputContextLayout& operator=(const InputContextLayout&) = delete;

    // 문서와 편집을 듣기 시작한다. 오류: 두 번 AlreadyExists, 문서·명령·에셋 세션이 없음
    // InvalidArgument, 구독의 오류. 실패하면 시작하지 않은 상태다.
    Result<void> Start(InputContextLayoutArgs&& args) noexcept;
    // 구독을 푼다. 그 뒤 줄의 동작은 아무 일도 하지 않는다(여러 번 불러도 된다).
    void Release() noexcept;

    // 보기에 걸 배치다. 보기가 빌리므로 이 객체가 쥔다.
    Span<const InspectorInstanceLayout> Layouts() const noexcept {
        return layouts_;
    }

    // 줄이 부르는 동작이다(시험도 부른다). 실패는 알림과 로그로 알린다. Start 전이나 Release 뒤에는
    // 아무 일도 없다.
    void AddMapping(uint32 list, const Guid& action) noexcept;
    void RemoveGroup(uint32 list, const Guid& action) noexcept;
    void RemoveMapping(uint32 list, uint32 index) noexcept;
    void ClearMappings(uint32 list) noexcept;
    // 목록을 클립보드에 쓰고, 클립보드의 매핑으로 목록을 바꾼다(CopyInputMappings).
    void CopyMappings(uint32 list) noexcept;
    void PasteMappings(uint32 list) noexcept;
    bool CanPasteMappings() const noexcept;
    void ChangeAction(uint32 list, const Guid& action, AssetId chosen) noexcept;
    void ChangeKey(uint32 list, uint32 index, input::InputKey key) noexcept;
    void Drop(const InputMappingRowPlace& moved, const InputMappingRowPlace& onto,
              InputDropSide side) noexcept;
    void AddProfile() noexcept;
    void RemoveProfile(uint32 profile) noexcept;
    void ClearProfiles() noexcept;

private:
    // 한 번 짓는 동안의 상태다(InputContextLayoutBuild.cpp).
    struct Build;
    // 이름과 단추가 든 머리의 종류다.
    enum class Header : uint8 {
        Mappings,
        Profiles,
        Profile
    };
    // 다음에 지을 때 펼칠 묶음이다.
    struct Reveal {
        bool profiles = false;
        Optional<uint32> list{};
        Optional<Guid> action{};
    };

    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;
    void OnBeforeEdit(const EditBatch& batch) noexcept override;
    void OnAfterEdit(const EditBatch& batch) noexcept override;
    void OnEditCancelled(const EditBatch& batch) noexcept override;
    void OnUndoApplied(const EditBatch& batch) noexcept override;

    // 줄 안의 값만 바뀌어도 고칠 칸이다. 키 칸이거나 프로필의 이름이다.
    struct LiveCell {
        WeakPtr<InputKeyBox> key{};
        WeakPtr<ui::TextLabel> name{};
        uint32 list = 0;
        uint32 index = 0;
    };

    // batch가 이 컨텍스트나 그 액션을 고쳤으면 맞춘다.
    void SyncAfter(const EditBatch& batch) noexcept;
    // 줄의 구성이 바뀌었으면 다시 짓게 하고, 아니면 줄 안의 글을 맞춘다.
    void Sync() noexcept;
    Result<void> AddLiveCell(LiveCell&& cell) noexcept;
    Result<void> UpdateLiveCells() noexcept;
    // 줄의 구성을 다시 적는다. 바뀌었으면 build_를 올리고 참이다.
    Result<bool> UpdateShown() noexcept;
    // 줄의 구성과, 줄을 다시 만들어야 바뀌는 글을 정하는 값을 적는다.
    Result<void> DescribeShown(String& out) const noexcept;
    Result<void> DescribeMappings(StringBuilderBase& out,
                                  Span<const input::InputBinding> bindings) const noexcept;

    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddMappings(Build& build) noexcept;
    Result<void> AddMappingList(Build& build, uint32 list, StringView tag, StringView parent,
                                Span<const input::InputBinding> bindings) noexcept;
    Result<void> AddActionGroup(Build& build, const InputMappingRowPlace& place, StringView parent,
                                Span<const input::InputBinding> bindings,
                                Span<const uint32> members) noexcept;
    Result<void> AddMappingGroup(Build& build, const InputMappingRowPlace& place, StringView parent,
                                 const input::InputBinding& binding) noexcept;
    Result<void> AddProfiles(Build& build,
                             Span<const input::InputProfileBindings> profiles) noexcept;
    Result<void> AddNoteRow(Build& build, Text&& text) noexcept;

    // 아직 화면의 것인 줄이면 만들고, 다시 짓기를 기다리는 줄이면 빈 칸이다.
    Result<SharedPtr<ui::Element>> MakeRow(Allocator& allocator, uint64 build,
                                           uint32 place) noexcept;
    Result<SharedPtr<ui::Element>> MakeActionContent(Allocator& allocator,
                                                     const InputMappingRowPlace& place) noexcept;
    Result<SharedPtr<ui::Element>> MakeKeyContent(Allocator& allocator,
                                                  const InputMappingRowPlace& place) noexcept;
    Result<SharedPtr<ui::Element>> MakeHeader(Allocator& allocator, uint64 build, Header header,
                                              uint32 list) noexcept;
    Result<SharedPtr<ui::Element>> MakeActionRules(Allocator& allocator, uint64 build, uint32 place,
                                                   bool isTriggers) noexcept;
    Result<SharedPtr<ui::Element>> MakeNote(Allocator& allocator, const Text& text) noexcept;

    // 컨텍스트다. 읽지 못하면 null이다.
    const input::InputContext* Context() const noexcept;
    // 없는 목록이면 null이다.
    const Array<input::InputBinding>* Mappings(uint32 list) const noexcept;
    // action의 객체다. 컨텍스트가 붙잡지 않으면 null이다.
    const input::InputAction* FindAction(const Guid& action) const noexcept;
    // 화면에 보일 액션의 이름이다.
    Text ActionName(const Guid& action) const noexcept;
    // 고르기 칸이 액션을 보이지 못하는 까닭이다. 보일 수 있으면 빈 글이다.
    Text ActionNote(const Guid& action) const noexcept;
    Text ProfileName(uint32 profile) const noexcept;
    // 매핑에 적힌 키 이름이다. 없는 매핑이면 빈 글이다.
    StringView StoredKey(uint32 list, uint32 index) const noexcept;
    bool CanEdit() const noexcept;
    bool CanAddMapping(uint32 list) const noexcept;
    InputContextEditTarget Target() const noexcept;
    // 편집한다. reveal은 편집 통지가 화면을 바로 다시 지을 수 있어 먼저 적는다.
    template <class Edit>
    bool Apply(Reveal reveal, const Edit& edit) noexcept;
    void Notify(const Text& text) const noexcept;

    Allocator& allocator_;
    InputContextLayoutArgs args_{};
    InspectorInstanceLayout layouts_[1]{};
    InspectorRefreshRequest refresh_;
    // 마지막으로 지을 때의 것이다.
    InspectorRowUi rowUi_{};
    // 줄의 자리다. 줄은 build_와 번호로 가리킨다.
    Array<InputMappingRowPlace> places_;
    // 화면에 있는 칸이다. 사라진 것은 다음에 더할 때 뺀다.
    Array<LiveCell> cells_;
    String shown_;
    Optional<Reveal> reveal_{};
    // 줄의 구성이 바뀔 때마다 오른다.
    uint64 build_ = 1;
    uint64 assetSubscription_ = 0;
    bool isStarted_ = false;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

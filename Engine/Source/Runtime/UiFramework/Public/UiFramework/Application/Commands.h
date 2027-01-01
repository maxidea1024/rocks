#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <UiCore/KeyChord.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

// 왼쪽과 오른쪽 보조 키를 따로 추적한다. 라우터와 키 선택기가 같은 조합을 만든다.
ROCKS_UIFRAMEWORK_API uint8 KeyModifierBit(input::Key key) noexcept;
ROCKS_UIFRAMEWORK_API KeyChord ChordFromModifiers(input::Key key, uint8 mask) noexcept;
ROCKS_UIFRAMEWORK_API Result<input::Key> FindChordKey(StringView name) noexcept;

struct CommandChords {
    KeyChord primary;
    KeyChord secondary;
};

// 보여 줄 단축키다(Docs/Design/UiToolkit 32.3절 — UE MultiBox.cpp 102–138행): 주 chord가 유효하면
// 그것, 아니면 보조 chord(둘 다 없으면 빈 chord). 메뉴 항목 단축키 열과 툴바 툴팁이 쓴다.
ROCKS_UIFRAMEWORK_API KeyChord FirstValidChord(const CommandChords& chords) noexcept;

// 명령 단축키 칸 번호다(주·보조 — UE EMultipleKeyBindingIndex Primary·Secondary).
inline constexpr uint32 CommandPrimarySlot = 0;
inline constexpr uint32 CommandSecondarySlot = 1;
// 단축키 설정 파일 형식 판이다(JSON5 — Docs/Design/UiToolkit 34.5절).
inline constexpr int64 CommandBindingsFormatVersion = 1;

// 명령 정의다(UE FUICommandInfo). 표시 문구는 Text다(쓰는 곳이 그 창의 언어로 묶거나 푼다 —
// Docs/Design/Localization 9.2c절 LZ2c1a). Text를 쥐어 이동 전용이다.
struct CommandInfo {
    Guid id;
    Text label;
    Text description;
    CommandChords defaults;
    // 범주(UE BindingContext — 단축키 표 머리 행)와 하위 묶음(UE bundle)이다. 비어도 된다.
    Text category;
    Text bundle;
};

// 명령 정의 묶음이다(UE TCommands·FBindingContext). parent는 충돌 검사 범위를 넓힌다 — 같은
// 문맥·부모 문맥·자식 문맥의 단축키가 겹치면 충돌이다(UE FInputBindingManager 741–768행).
class ROCKS_UIFRAMEWORK_API CommandSet {
public:
    explicit CommandSet(Allocator& allocator) noexcept;
    // 명령을 더한다(문구는 복제해 쥔다 — 할당하지 않는다). id가 비었거나 라벨이 비었거나(Text::
    // IsEmpty) 기본 단축키가 잘못되면 InvalidArgument, 같은 id면 AlreadyExists다.
    //
    // 사용 예:
    //   (void)set.Add(SaveId, CommonText::Save, Loc("Level.SaveToolTip", "Save the level"),
    //                 {.primary = {.key = input::Key::S, .control = true}, .secondary = {}});
    Result<void> Add(Guid id, const Text& label, const Text& description,
                     CommandChords defaults = {}, const Text& category = {},
                     const Text& bundle = {}) noexcept;
    // id의 명령이다(없으면 null). 돌려준 포인터는 다음 Add 전까지만 유효하다(배열이 늘면
    // 옮겨진다) — 오래 들 곳은 id를 들고 쓸 때 다시 찾는다.
    const CommandInfo* Find(Guid id) const noexcept;
    // 등록 순서의 명령 전부다(단축키 표가 나열한다).
    Span<const CommandInfo> Commands() const noexcept;
    // 부모 문맥이다(없으면 null). 자기 자신이나 자손을 부모로 주면 InvalidArgument다. parent는 이
    // 셋보다 오래 살아야 한다.
    Result<void> SetParent(const CommandSet* parent) noexcept;
    const CommandSet* Parent() const noexcept;
    // other가 같은 셋이거나 조상·자손이면 true다(충돌 범위).
    bool IsRelatedTo(const CommandSet& other) const noexcept;

    // 기본 단축키가 실행 중에 바뀔 수 있는 셋이라고 적는다(편집 모드의 Shift+N처럼 목록의 자리에서
    // 나오는 기본). 이런 셋은 다시 등록하거나 설정을 읽을 때, 지금 기본과 같은 사용자 단축키도
    // 남긴다. 지우면 기본이 옮겨 간 뒤 사용자가 고른 키가 사라진다. Register 앞에 부른다.
    void SetDefaultsMove(bool move) noexcept {
        defaultsMove_ = move;
    }
    bool DefaultsMove() const noexcept {
        return defaultsMove_;
    }

private:
    Array<CommandInfo> commands_;
    const CommandSet* parent_ = nullptr;
    bool defaultsMove_ = false;
};

// 단축키가 든 명령 칸이다(FindByChord 결과).
struct CommandChordMatch {
    const CommandSet* set = nullptr;
    Guid command{};
    uint32 slot = CommandPrimarySlot;
};

// 사용자 단축키 재지정이다(UE FInputBindingManager의 사용자 chord). 기본과 다른 칸만 덮어쓰기
// 항목으로 남기고(기본과 같아지면 지운다), 바뀔 때마다 바뀜 알림을 부른다. 저장은 JSON5 글자다(UE
// EditorKeyBindings.ini처럼 사람이 읽고 고칠 수 있다 — 파일 위치는 앱이 정한다, ColorThemeStore와
// 같다).
//
// 사용 예:
//   BindingManager bindings(allocator);
//   bindings.Register(levelCommands);
//   (void)bindings.SetChord(*info, CommandPrimarySlot, {.key = input::Key::F5});
//   if (auto clash = bindings.FindByChord(chord, levelCommands)) { /* 충돌 팝업 */ }
//   String text(allocator);
//   (void)bindings.Serialize(text);      // 앱이 파일에 쓴다
class ROCKS_UIFRAMEWORK_API BindingManager {
public:
    using ChangedHandler = Delegate<void()>;

    explicit BindingManager(Allocator& allocator) noexcept;

    // 충돌 검사·설정 읽기에 쓸 명령 셋을 등록한다(셋은 등록하는 동안 살아야 한다). 같은 셋을 다시
    // 등록하면 AlreadyExists다. 먼저 읽힌 덮어쓰기 가운데 이 셋 명령의 기본과 같은 항목은 지운다
    // (CommandSet::DefaultsMove인 셋은 남긴다).
    Result<void> Register(const CommandSet& set) noexcept;
    // 등록을 뗀다(등록되지 않은 셋이면 아무것도 하지 않는다). 덮어쓰기 항목은 그대로 둔다.
    void Unregister(const CommandSet& set) noexcept;

    // 칸 하나를 지정한다(chord가 빈 KeyChord{}면 의도적 해제). 키보드 chord가 아니거나(마우스·패드)
    // 칸 번호가 잘못되거나 두 칸이 같은 chord가 되면 InvalidArgument다. 결과가 기본과 같으면
    // 덮어쓰기를 지운다. 바뀌면 바뀜 알림을 부른다.
    Result<void> SetChord(const CommandInfo& command, uint32 slot, KeyChord chord) noexcept;
    // 두 칸을 한 번에 지정한다(SetChord와 같은 규칙).
    Result<void> Override(const CommandInfo& command, CommandChords chords) noexcept;
    // from의 fromSlot을 비우고 to의 toSlot에 chord를 넣는다(Docs/Design/UiToolkit 34.5절 — 충돌
    // Override와 같은 명령 다른 칸 이동). 두 변경을 함께 검사해 함께 적용하고 바뀜 알림은 한
    // 번이다. 하나라도 SetChord 규칙에 어긋나면 InvalidArgument이고 아무것도 바꾸지 않는다. from과
    // to가 같은 명령이면 두 칸을 한 결과로 계산한다(칸 이동).
    Result<void> Reassign(const CommandInfo& from, uint32 fromSlot, const CommandInfo& to,
                          uint32 toSlot, KeyChord chord) noexcept;
    // 기본값으로 되돌린다(덮어쓰기가 있었으면 true — 바뀜 알림).
    bool RestoreDefault(Guid id) noexcept;
    // 모든 덮어쓰기를 지운다(하나라도 있었으면 바뀜 알림 한 번).
    void RestoreAllDefaults() noexcept;
    // 지금 두 칸이다(덮어쓰기가 없으면 기본값).
    CommandChords Chords(const CommandInfo& command) const noexcept;
    // 지금 단축키가 기본과 다르면 true다.
    bool DiffersFromDefault(const CommandInfo& command) const noexcept;
    // context와 같은·부모·자식 문맥(등록된 셋과 context 자신)에서 지금 chord가 든 칸이다(기본이
    // 아니라 현재 값 — UE bCheckDefaultChord=false). 빈 chord는 찾지 않는다.
    Optional<CommandChordMatch> FindByChord(KeyChord chord,
                                            const CommandSet& context) const noexcept;

    // 바뀜 알림이다(UE FBindingContext::CommandsChanged). 돌려준 handle로 뗀다. 알림 안에서 구독을
    // 더하거나 떼도 된다(자기 자신 포함 — MulticastDelegate). 바인딩 없는 handler는
    // InvalidArgument다.
    Result<DelegateHandle> AddOnChanged(ChangedHandler&& handler) noexcept;
    void RemoveOnChanged(DelegateHandle handle) noexcept;

    // 덮어쓰기를 JSON5 호환 JSON으로 쓴다: { version, bindings: [ { command: "<GUID>", primary:
    // {...} | null, secondary: ... } ] } — chord는 { key, shift, control, alt, super }, null은
    // 해제다.
    Result<void> Serialize(String& out) const noexcept;
    // JSON5를 읽어 덮어쓰기를 바꾼다(실패하면 지금 값을 그대로 둔다 — CorruptData, 판이 다르면
    // Unsupported, 실패 지점마다 Warning 로그). 항목은 primary·secondary 키가 둘 다 있어야
    // 한다(해제는 null). 등록되지 않은 명령의 항목도 쥐어(Info 로그) 나중에 그 셋이 등록되면
    // 적용하고 Serialize가 함께 쓴다(UE처럼 꺼진 모듈의 덮어쓰기를 잃지 않는다). 등록된 명령의
    // 기본과 같은 항목은 버린다(CommandSet::DefaultsMove인 셋은 남긴다). 바뀜 알림 한 번.
    Result<void> Deserialize(StringView text) noexcept;

private:
    struct Entry {
        Guid id;
        CommandChords chords;
    };

    // 정렬된 덮어쓰기 목록에 둔다(기본과 같으면 지운다). 바뀌었으면 changed를 true로 한다(알림은
    // 부르는 쪽이 한다).
    Result<void> Store(const CommandInfo& command, CommandChords chords, bool& changed) noexcept;
    const CommandInfo* FindRegistered(Guid id) const noexcept;
    // chords가 등록된 셋의 기본과 같아 덮어쓰기로 남길 까닭이 없는지다.
    bool IsRedundant(Guid id, const CommandChords& chords) const noexcept;
    void NotifyChanged() noexcept;

    Array<Entry> entries_;
    Array<const CommandSet*> sets_;
    MulticastDelegate<void()> changed_;
};

struct CommandAction {
    Delegate<void()> execute{};
    Delegate<bool()> canExecute{};
    Delegate<bool()> isChecked{};
    // 메뉴·툴바에 자리를 둘지다. 실행은 막지 않는다: 숨긴 명령도 단축키로 실행된다(UE
    // FUICommandList와 같다). 실행을 막으려면 canExecute를 묶는다.
    Delegate<bool()> isVisible{};
    bool repeat = false;
    // 지금 상태를 말하는 툴팁 글이다(예: 꺼진 까닭). 툴팁을 열 때마다 부른다. 묶지 않거나 빈 Text를
    // 돌려주면 명령 설명을 보인다.
    Delegate<Text()> describe{};
    // 상태에 따라 바뀌는 단추·메뉴 글이다(예: 켜고 끄는 명령의 "Activate …"·"Deactivate …"). 툴바는
    // 프레임마다, 메뉴는 열 때 부른다. 묶지 않거나 빈 Text를 돌려주면 명령 이름이다.
    Delegate<Text()> label{};
    // 상태에 따라 바뀌는 단추 아이콘이다(예: 마지막 방식으로 시작하는 Play). 툴바는 프레임마다,
    // 넘침 메뉴는 열 때 부른다. 묶지 않거나 빈 키를 돌려주면 항목이 정한 아이콘이다.
    Delegate<VectorImageKey()> icon{};
};

class ROCKS_UIFRAMEWORK_API CommandList {
public:
    CommandList(Allocator& allocator, const CommandSet& commands,
                const BindingManager& bindings) noexcept;
    Result<void> Map(Guid id, CommandAction action) noexcept;
    bool Unmap(Guid id) noexcept;
    // id에 동작이 매핑돼 있으면 true다(UE FUICommandList::IsActionMapped — 메뉴 문맥이 목록 여럿
    // 가운데 매핑된 것을 고른다).
    bool IsMapped(Guid id) const noexcept;
    bool Execute(Guid id) const noexcept;
    // chord에 묶인 명령을 실행한다. Mac은 Command(super) chord가 Ctrl chord 명령도 부른다(주
    // 명령 modifier — Docs/Design/MacPlatform.ko.md 5.2절).
    bool Process(KeyChord chord, bool repeat) const noexcept;
    // 매핑한 명령 가운데 chord에 묶인 것이 있으면 true다. 실행하지 않고, 그 명령이 꺼져 있거나
    // 되풀이 입력을 받지 않아도 true다. chord는 Process와 같이 해석한다(Mac의 Command).
    bool IsChordBound(KeyChord chord) const noexcept;
    bool IsEnabled(Guid id) const noexcept;
    bool IsVisible(Guid id) const noexcept;
    bool IsChecked(Guid id) const noexcept;
    // 체크 질의(CommandAction::isChecked)가 묶인 명령이면 true다 — 툴바는 토글 버튼, 메뉴는 체크
    // 항목으로 만든다(Docs/Design/UiToolkit 32.3절). 매핑되지 않은 id는 false다.
    bool IsCheckable(Guid id) const noexcept;
    // 동작이 말하는 지금 툴팁 글이다(CommandAction::describe). 매핑되지 않았거나 말이 없으면 빈
    // Text다. 부르는 쪽이 명령 설명을 대신 쓴다.
    //
    // 사용 예:
    //   const Text now = list.Describe(PlayId);
    //   const Text& shown = now.IsEmpty() ? info->description : now;
    Text Describe(Guid id) const noexcept;
    // 지금 보일 명령 글이다(CommandAction::label, 없으면 명령 이름). 정의에 없는 id면 빈 Text다.
    Text LabelOf(Guid id) const noexcept;
    // 글이 상태에 따라 바뀌는 명령인지다(CommandAction::label이 묶임).
    bool HasLiveLabel(Guid id) const noexcept;
    // 지금 아이콘이다(CommandAction::icon). 묶이지 않았으면 빈 키다.
    VectorImageKey IconOf(Guid id) const noexcept;
    // 아이콘이 상태에 따라 바뀌는 명령인지다(CommandAction::icon이 묶임).
    bool HasLiveIcon(Guid id) const noexcept;
    // 생성자에 준 명령 정의·바인딩이다(빌더가 이름·설명·단축키를 찾는다 — 32.3절).
    const CommandSet& Definitions() const noexcept;
    const BindingManager& Bindings() const noexcept;

private:
    // 이 목록에서 chord를 대신해 찾을 chord다(Process의 Mac 규칙, 그 밖에는 그대로).
    KeyChord ResolveChord(KeyChord chord) const noexcept;
    bool IsExactChordBound(KeyChord chord) const noexcept;

    struct Entry {
        Guid id;
        SharedPtr<CommandAction> action;
    };
    // 콜백 안에서도 명령을 해제할 수 있으므로 실행 중인 동작을 별도로 유지한다.
    SharedPtr<CommandAction> Action(Guid id) const noexcept;
    const CommandSet& commands_;
    const BindingManager& bindings_;
    Array<Entry> actions_;
};

} // namespace rocks::ui

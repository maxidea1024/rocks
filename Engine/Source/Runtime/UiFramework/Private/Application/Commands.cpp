#include <UiFramework/Application/Commands.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::ui {

namespace {

// 보조 키 상태 bit다(왼쪽·오른쪽 키마다 하나 — KeyModifierBit).
constexpr uint8 LeftShiftBit = 1u << 0;
constexpr uint8 RightShiftBit = 1u << 1;
constexpr uint8 LeftControlBit = 1u << 2;
constexpr uint8 RightControlBit = 1u << 3;
constexpr uint8 LeftAltBit = 1u << 4;
constexpr uint8 RightAltBit = 1u << 5;
constexpr uint8 LeftSuperBit = 1u << 6;
constexpr uint8 RightSuperBit = 1u << 7;
constexpr uint8 ShiftBits = LeftShiftBit | RightShiftBit;
constexpr uint8 ControlBits = LeftControlBit | RightControlBit;
constexpr uint8 AltBits = LeftAltBit | RightAltBit;
constexpr uint8 SuperBits = LeftSuperBit | RightSuperBit;
constexpr LogCategory LogCommands{"UiFramework.Commands"};

} // namespace

uint8 KeyModifierBit(input::Key key) noexcept {
    switch (key) {
    case input::Key::LeftShift:
        return LeftShiftBit;
    case input::Key::RightShift:
        return RightShiftBit;
    case input::Key::LeftControl:
        return LeftControlBit;
    case input::Key::RightControl:
        return RightControlBit;
    case input::Key::LeftAlt:
        return LeftAltBit;
    case input::Key::RightAlt:
        return RightAltBit;
    case input::Key::LeftSuper:
        return LeftSuperBit;
    case input::Key::RightSuper:
        return RightSuperBit;
    default:
        return 0;
    }
}

KeyChord ChordFromModifiers(input::Key key, uint8 mask) noexcept {
    return {key, (mask & ShiftBits) != 0, (mask & ControlBits) != 0, (mask & AltBits) != 0,
            (mask & SuperBits) != 0};
}

Result<input::Key> FindChordKey(StringView name) noexcept {
    auto chord = KeyChord::FromInputName(name);
    if (!chord || chord.Value().mouse != input::MouseButton::Count ||
        chord.Value().gamepad != input::GamepadButton::Count) {
        return Result<input::Key>::Failure(ErrorCode::NotFound);
    }

    return Result<input::Key>::Success(chord.Value().key);
}

namespace {

bool Valid(KeyChord chord) noexcept {
    return chord.IsValid() && chord.mouse == input::MouseButton::Count &&
           chord.gamepad == input::GamepadButton::Count;
}

bool Valid(CommandChords chords) noexcept {
    return Valid(chords.primary) && Valid(chords.secondary) &&
           (chords.primary.key == input::Key::None || chords.primary != chords.secondary);
}

// chord 하나를 { key, shift, control, alt, super }로 쓴다(빈 chord는 null — 의도적 해제).
Result<void> WriteChord(JsonWriter& writer, KeyChord chord) noexcept {
    if (chord == KeyChord{}) {
        return writer.Null();
    }

    auto written = writer.BeginObject();
    const auto field = [&](StringView key, bool value) noexcept {
        if (written) {
            written = writer.Key(key);
        }

        if (written) {
            written = writer.Bool(value);
        }
    };
    if (written) {
        written = writer.Key("key");
    }

    if (written) {
        written = writer.String(input::KeyName(chord.key));
    }

    field("shift", chord.shift);
    field("control", chord.control);
    field("alt", chord.alt);
    field("super", chord.super);
    if (written) {
        written = writer.EndObject();
    }

    return written;
}

// null이면 빈 chord, 객체면 키 이름·보조 키다. 키가 없거나 모양이 틀리면 CorruptData이고 무엇이
// 틀렸는지 Warning을 남긴다(index는 bindings 항목 번호, slot은 필드 이름).
Result<KeyChord> ReadChord(JsonValue value, usize index, StringView slot) noexcept {
    if (!value.IsValid()) {
        Log::Warning(LogCommands, "Key binding {Index} has no '{Slot}' field (use null to unbind)",
                     index, slot);
        return Result<KeyChord>::Failure(ErrorCode::CorruptData);
    }

    if (value.IsNull()) {
        return Result<KeyChord>::Success({});
    }

    const JsonValue key = value.IsObject() ? value.Find("key") : JsonValue();
    if (!key.IsValid() || !key.IsString()) {
        Log::Warning(LogCommands, "Key binding {Index} '{Slot}' is not a chord with a 'key' name",
                     index, slot);
        return Result<KeyChord>::Failure(ErrorCode::CorruptData);
    }

    auto found = FindChordKey(key.GetString());
    if (!found) {
        Log::Warning(LogCommands, "Key binding {Index} '{Slot}' names unknown key '{Key}'", index,
                     slot, key.GetString());
        return Result<KeyChord>::Failure(ErrorCode::CorruptData);
    }

    KeyChord chord{.key = found.Value()};
    const auto flag = [&value](StringView name, bool& out) noexcept {
        const JsonValue field = value.Find(name);
        if (!field.IsValid()) {
            return true;
        }

        if (!field.IsBool()) {
            return false;
        }

        out = field.GetBool();
        return true;
    };
    if (!flag("shift", chord.shift) || !flag("control", chord.control) || !flag("alt", chord.alt) ||
        !flag("super", chord.super)) {
        Log::Warning(LogCommands, "Key binding {Index} '{Slot}' has a modifier that is not a bool",
                     index, slot);
        return Result<KeyChord>::Failure(ErrorCode::CorruptData);
    }

    return Result<KeyChord>::Success(chord);
}

bool SameChords(const CommandChords& a, const CommandChords& b) noexcept {
    return a.primary == b.primary && a.secondary == b.secondary;
}

// 숨긴 명령도 실행한다. isVisible은 메뉴와 툴바의 자리만 정하고, 실행을 막는 것은 canExecute다(UE
// FUICommandList::TryExecuteAction은 보임을 보지 않는다).
bool RunAction(const SharedPtr<CommandAction>& action) noexcept {
    if (!action || (action->canExecute && !action->canExecute.Execute())) {
        return false;
    }

    return action->execute.ExecuteIfBound();
}

} // namespace

CommandSet::CommandSet(Allocator& allocator) noexcept : commands_(allocator) {
}

const CommandInfo* CommandSet::Find(Guid id) const noexcept {
    for (const auto& command : commands_) {
        if (command.id == id) {
            return &command;
        }
    }

    return nullptr;
}

Result<void> CommandSet::Add(Guid id, const Text& label, const Text& description,
                             CommandChords defaults, const Text& category,
                             const Text& bundle) noexcept {
    if (id == Guid{} || label.IsEmpty() || !Valid(defaults)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Find(id)) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    // 복제는 할당하지 않는다(같은 노드를 공유한다).
    return commands_.TryPushBack(CommandInfo{id, label.Clone(), description.Clone(), defaults,
                                             category.Clone(), bundle.Clone()});
}

Span<const CommandInfo> CommandSet::Commands() const noexcept {
    return commands_.View();
}

Result<void> CommandSet::SetParent(const CommandSet* parent) noexcept {
    for (const CommandSet* walk = parent; walk; walk = walk->parent_) {
        if (walk == this) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    parent_ = parent;
    return Result<void>::Success();
}

const CommandSet* CommandSet::Parent() const noexcept {
    return parent_;
}

bool CommandSet::IsRelatedTo(const CommandSet& other) const noexcept {
    for (const CommandSet* walk = this; walk; walk = walk->parent_) {
        if (walk == &other) {
            return true;
        }
    }

    for (const CommandSet* walk = &other; walk; walk = walk->parent_) {
        if (walk == this) {
            return true;
        }
    }

    return false;
}

BindingManager::BindingManager(Allocator& allocator) noexcept
    : entries_(allocator), sets_(allocator), changed_(allocator) {
}

Result<void> BindingManager::Register(const CommandSet& set) noexcept {
    for (const CommandSet* known : sets_) {
        if (known == &set) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    auto pushed = sets_.TryPushBack(&set);
    if (!pushed) {
        return pushed;
    }

    // 먼저 읽힌 항목 가운데 이 셋의 기본과 같은 것은 지운다.
    for (usize i = entries_.Size(); i > 0; --i) {
        if (set.Find(entries_[i - 1].id) != nullptr &&
            IsRedundant(entries_[i - 1].id, entries_[i - 1].chords) &&
            !entries_.TryRemoveAt(i - 1)) {
            Log::Warning(LogCommands, "A key binding equal to its default could not be removed");
        }
    }

    return Result<void>::Success();
}

void BindingManager::Unregister(const CommandSet& set) noexcept {
    for (usize i = 0; i < sets_.Size(); ++i) {
        if (sets_[i] == &set) {
            if (!sets_.TryRemoveAt(i)) {
                Log::Warning(LogCommands, "A command set could not be unregistered");
            }

            return;
        }
    }
}

namespace {

// SetChord 규칙이다: 칸 번호, 키보드 chord, 두 칸이 같은 chord가 아님.
bool SlotChordsAllowed(const CommandChords& chords) noexcept {
    return Valid(chords) && !(chords.primary != KeyChord{} && chords.primary == chords.secondary);
}

KeyChord& SlotOf(CommandChords& chords, uint32 slot) noexcept {
    return slot == CommandPrimarySlot ? chords.primary : chords.secondary;
}

} // namespace

Result<void> BindingManager::Store(const CommandInfo& command, CommandChords chords,
                                   bool& changed) noexcept {
    usize index = 0;
    while (index < entries_.Size() && GuidLess(entries_[index].id, command.id)) {
        ++index;
    }

    const bool present = index < entries_.Size() && entries_[index].id == command.id;
    const CommandChords current = present ? entries_[index].chords : command.defaults;
    if (SameChords(current, chords)) {
        return Result<void>::Success();
    }

    if (SameChords(chords, command.defaults)) {
        // 기본과 같아지면 덮어쓰기를 지운다. 항목이 없으면 지금 값이 곧 기본이라 여기에 오지
        // 않는다.
        auto removed = entries_.TryRemoveAt(index);
        if (!removed) {
            return removed;
        }
    } else if (present) {
        entries_[index].chords = chords;
    } else {
        auto inserted = entries_.TryInsert({command.id, chords}, index);
        if (!inserted) {
            return inserted;
        }
    }

    changed = true;
    return Result<void>::Success();
}

Result<void> BindingManager::SetChord(const CommandInfo& command, uint32 slot,
                                      KeyChord chord) noexcept {
    if (command.id == Guid{} || slot > CommandSecondarySlot || !Valid(chord)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    CommandChords chords = Chords(command);
    SlotOf(chords, slot) = chord;
    if (!SlotChordsAllowed(chords)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bool changed = false;
    auto stored = Store(command, chords, changed);
    if (changed) {
        NotifyChanged();
    }

    return stored;
}

Result<void> BindingManager::Override(const CommandInfo& command, CommandChords chords) noexcept {
    if (command.id == Guid{} || !SlotChordsAllowed(chords)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bool changed = false;
    auto stored = Store(command, chords, changed);
    if (changed) {
        NotifyChanged();
    }

    return stored;
}

Result<void> BindingManager::Reassign(const CommandInfo& from, uint32 fromSlot,
                                      const CommandInfo& to, uint32 toSlot,
                                      KeyChord chord) noexcept {
    if (from.id == Guid{} || to.id == Guid{} || fromSlot > CommandSecondarySlot ||
        toSlot > CommandSecondarySlot || !Valid(chord) ||
        (from.id == to.id && fromSlot == toSlot)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 두 결과를 먼저 계산해 함께 검사한다(같은 명령이면 한 결과 — 칸 이동).
    const bool same = from.id == to.id;
    CommandChords fromChords = Chords(from);
    SlotOf(fromChords, fromSlot) = {};
    CommandChords toChords = same ? fromChords : Chords(to);
    SlotOf(toChords, toSlot) = chord;
    if (!SlotChordsAllowed(toChords) || (!same && !SlotChordsAllowed(fromChords))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 항목 자리를 미리 잡아 두 번째 Store가 할당으로 실패하지 않게 한다.
    auto reserved = entries_.TryReserve(entries_.Size() + 2);
    if (!reserved) {
        return reserved;
    }

    bool changed = false;
    auto stored = same ? Result<void>::Success() : Store(from, fromChords, changed);
    if (stored) {
        stored = Store(to, toChords, changed);
    }

    if (changed) {
        NotifyChanged();
    }

    return stored;
}

bool BindingManager::RestoreDefault(Guid id) noexcept {
    for (usize i = 0; i < entries_.Size(); ++i) {
        if (entries_[i].id == id) {
            if (!entries_.TryRemoveAt(i)) {
                Log::Warning(LogCommands, "The key binding override could not be removed");
                return false;
            }

            NotifyChanged();
            return true;
        }
    }

    return false;
}

void BindingManager::RestoreAllDefaults() noexcept {
    if (entries_.IsEmpty()) {
        return;
    }

    entries_.Clear();
    NotifyChanged();
}

CommandChords BindingManager::Chords(const CommandInfo& command) const noexcept {
    for (const auto& entry : entries_) {
        if (entry.id == command.id) {
            return entry.chords;
        }
    }

    return command.defaults;
}

bool BindingManager::DiffersFromDefault(const CommandInfo& command) const noexcept {
    return !SameChords(Chords(command), command.defaults);
}

Optional<CommandChordMatch> BindingManager::FindByChord(KeyChord chord,
                                                        const CommandSet& context) const noexcept {
    if (chord == KeyChord{}) {
        return {};
    }

    const auto search = [&](const CommandSet& set) noexcept -> Optional<CommandChordMatch> {
        for (const CommandInfo& command : set.Commands()) {
            const CommandChords chords = Chords(command);
            if (chords.primary == chord) {
                return CommandChordMatch{&set, command.id, CommandPrimarySlot};
            }

            if (chords.secondary == chord) {
                return CommandChordMatch{&set, command.id, CommandSecondarySlot};
            }
        }

        return {};
    };
    if (auto found = search(context)) {
        return found;
    }

    for (const CommandSet* set : sets_) {
        if (set != &context && set->IsRelatedTo(context)) {
            if (auto found = search(*set)) {
                return found;
            }
        }
    }

    return {};
}

Result<DelegateHandle> BindingManager::AddOnChanged(ChangedHandler&& handler) noexcept {
    return changed_.TryAdd(Move(handler));
}

void BindingManager::RemoveOnChanged(DelegateHandle handle) noexcept {
    (void)changed_.Remove(handle);
}

void BindingManager::NotifyChanged() noexcept {
    changed_.Broadcast();
}

const CommandInfo* BindingManager::FindRegistered(Guid id) const noexcept {
    for (const CommandSet* set : sets_) {
        if (const CommandInfo* info = set->Find(id)) {
            return info;
        }
    }

    return nullptr;
}

bool BindingManager::IsRedundant(Guid id, const CommandChords& chords) const noexcept {
    for (const CommandSet* set : sets_) {
        if (const CommandInfo* info = set->Find(id)) {
            return !set->DefaultsMove() && SameChords(chords, info->defaults);
        }
    }

    return false;
}

Result<void> BindingManager::Serialize(String& out) const noexcept {
    StringBuilder<> text(entries_.GetAllocator());
    JsonWriter writer(text, {});
    auto written = writer.BeginObject();
    if (written) {
        written = writer.Key("version");
    }

    if (written) {
        written = writer.Int64(CommandBindingsFormatVersion);
    }

    if (written) {
        written = writer.Key("bindings");
    }

    if (written) {
        written = writer.BeginArray();
    }

    for (usize i = 0; written && i < entries_.Size(); ++i) {
        const Entry& entry = entries_[i];
        auto id = TryFormat(entries_.GetAllocator(), "{}", entry.id);
        written = id ? writer.BeginObject() : Result<void>::Failure(id.Error());
        if (written) {
            written = writer.Key("command");
        }

        if (written) {
            written = writer.String(id.Value().View());
        }

        if (written) {
            written = writer.Key("primary");
        }

        if (written) {
            written = WriteChord(writer, entry.chords.primary);
        }

        if (written) {
            written = writer.Key("secondary");
        }

        if (written) {
            written = WriteChord(writer, entry.chords.secondary);
        }

        if (written) {
            written = writer.EndObject();
        }
    }

    if (written) {
        written = writer.EndArray();
    }

    if (written) {
        written = writer.EndObject();
    }

    if (!written) {
        return written;
    }

    return out.TryAssign(text.View());
}

Result<void> BindingManager::Deserialize(StringView text) noexcept {
    JsonDocument document(entries_.GetAllocator());
    JsonReadOptions options;
    options.syntax = JsonSyntax::Json5;
    const JsonError error = document.Parse(text, options);
    const JsonValue root = document.Root();
    if (error.code != JsonErrorCode::None || !root.IsValid() || !root.IsObject()) {
        Log::Warning(LogCommands, "Key bindings are not a valid JSON5 object and were ignored");
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const JsonValue version = root.Find("version");
    auto number = version.IsValid() && version.IsNumber()
                      ? version.TryGetInt64()
                      : Result<int64>::Failure(ErrorCode::CorruptData);
    if (!number) {
        Log::Warning(LogCommands, "Key bindings have no integer 'version' and were ignored");
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (number.Value() != CommandBindingsFormatVersion) {
        Log::Warning(LogCommands,
                     "Key bindings format {Version} is not supported (expected {Expected})",
                     number.Value(), CommandBindingsFormatVersion);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const JsonValue bindings = root.Find("bindings");
    if (!bindings.IsValid() || !bindings.IsArray()) {
        Log::Warning(LogCommands, "Key bindings have no 'bindings' array and were ignored");
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    Array<Entry> loaded(entries_.GetAllocator());
    for (usize i = 0; i < bindings.Size(); ++i) {
        const JsonValue entry = bindings.At(i);
        const JsonValue command = entry.IsObject() ? entry.Find("command") : JsonValue();
        auto id = command.IsValid() && command.IsString()
                      ? TryParseGuid(command.GetString())
                      : Result<Guid>::Failure(ErrorCode::CorruptData);
        if (!id || id.Value() == Guid{}) {
            Log::Warning(LogCommands, "Key binding {Index} has no valid 'command' GUID", i);
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        auto primary = ReadChord(entry.Find("primary"), i, "primary");
        if (!primary) {
            return Result<void>::Failure(primary.Error());
        }

        auto secondary = ReadChord(entry.Find("secondary"), i, "secondary");
        if (!secondary) {
            return Result<void>::Failure(secondary.Error());
        }

        const CommandChords chords{primary.Value(), secondary.Value()};
        if (!SlotChordsAllowed(chords)) {
            Log::Warning(LogCommands,
                         "Key binding {Index} is not a keyboard chord pair with distinct slots", i);
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        // 등록되지 않은 명령의 항목도 쥔다(UE LoadFromCurrentJsonConfig — 나중에 셋이 등록되면
        // 적용되고, 저장 때 함께 써서 꺼진 모듈의 덮어쓰기가 파일에서 사라지지 않는다).
        if (!sets_.IsEmpty() && !FindRegistered(id.Value())) {
            Log::Info(LogCommands, "Key binding for unregistered command {Command} is kept",
                      command.GetString());
        }

        usize index = 0;
        while (index < loaded.Size() && GuidLess(loaded[index].id, id.Value())) {
            ++index;
        }

        if (index < loaded.Size() && loaded[index].id == id.Value()) {
            Log::Warning(LogCommands, "Key binding {Index} repeats command {Command}", i,
                         command.GetString());
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        auto inserted = loaded.TryInsert({id.Value(), chords}, index);
        if (!inserted) {
            return inserted;
        }
    }

    // 기본과 같은 항목은 남기지 않는다. 같은 GUID 검사 뒤에 거른다.
    for (usize i = loaded.Size(); i > 0; --i) {
        if (IsRedundant(loaded[i - 1].id, loaded[i - 1].chords)) {
            auto removed = loaded.TryRemoveAt(i - 1);
            if (!removed) {
                return removed;
            }
        }
    }

    entries_ = Move(loaded);
    NotifyChanged();
    return Result<void>::Success();
}

CommandList::CommandList(Allocator& allocator, const CommandSet& commands,
                         const BindingManager& bindings) noexcept
    : commands_(commands), bindings_(bindings), actions_(allocator) {
}

SharedPtr<CommandAction> CommandList::Action(Guid id) const noexcept {
    for (const auto& entry : actions_) {
        if (entry.id == id) {
            return entry.action;
        }
    }

    return {};
}

Result<void> CommandList::Map(Guid id, CommandAction action) noexcept {
    if (!commands_.Find(id) || !action.execute) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Action(id)) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto stored = SharedPtr<CommandAction>::TryMake(actions_.GetAllocator(), Move(action));
    if (!stored) {
        return Result<void>::Failure(stored.Error());
    }

    return actions_.TryPushBack({id, Move(stored.Value())});
}

bool CommandList::Unmap(Guid id) noexcept {
    for (usize i = 0; i < actions_.Size(); ++i) {
        if (actions_[i].id == id) {
            (void)actions_.TryRemoveAt(i);
            return true;
        }
    }

    return false;
}

bool CommandList::IsMapped(Guid id) const noexcept {
    return Action(id) != nullptr;
}

bool CommandList::Execute(Guid id) const noexcept {
    return RunAction(Action(id));
}

bool CommandList::IsEnabled(Guid id) const noexcept {
    auto action = Action(id);
    return action && action->execute && (!action->canExecute || action->canExecute.Execute());
}

bool CommandList::IsChecked(Guid id) const noexcept {
    auto action = Action(id);
    return action && action->isChecked && action->isChecked.Execute();
}

bool CommandList::IsVisible(Guid id) const noexcept {
    auto action = Action(id);
    return action && (!action->isVisible || action->isVisible.Execute());
}

bool CommandList::IsCheckable(Guid id) const noexcept {
    auto action = Action(id);
    return action && action->isChecked.IsBound();
}

Text CommandList::Describe(Guid id) const noexcept {
    auto action = Action(id);
    return action && action->describe ? action->describe.Execute() : Text();
}

Text CommandList::LabelOf(Guid id) const noexcept {
    auto action = Action(id);
    if (action && action->label) {
        if (Text live = action->label.Execute(); !live.IsEmpty()) {
            return live;
        }
    }

    const CommandInfo* info = commands_.Find(id);
    return info != nullptr ? info->label.Clone() : Text();
}

bool CommandList::HasLiveLabel(Guid id) const noexcept {
    auto action = Action(id);
    return action && action->label.IsBound();
}

VectorImageKey CommandList::IconOf(Guid id) const noexcept {
    auto action = Action(id);
    return action && action->icon ? action->icon.Execute() : VectorImageKey{};
}

bool CommandList::HasLiveIcon(Guid id) const noexcept {
    auto action = Action(id);
    return action && action->icon.IsBound();
}

const CommandSet& CommandList::Definitions() const noexcept {
    return commands_;
}

const BindingManager& CommandList::Bindings() const noexcept {
    return bindings_;
}

KeyChord FirstValidChord(const CommandChords& chords) noexcept {
    // IsValid는 형식만 본다(빈 chord도 유효) — 비어 있지 않은 주 chord만 고른다.
    const bool primarySet = chords.primary.IsValid() && chords.primary != KeyChord{};
    return primarySet ? chords.primary : chords.secondary;
}

KeyChord CommandList::ResolveChord(KeyChord chord) const noexcept {
    // Mac은 Command가 주 명령 modifier다(UE FModifierKeysState::IsControlDown — Mac Command,
    // Docs/Design/MacPlatform.ko.md 5.2절). Command chord에 묶인 명령이 아예 없을 때만 Ctrl로
    // 묶은 단축키를 부른다(⌘S가 Ctrl+S 저장). 묶인 명령이 지금 꺼져 있으면 다른 명령으로 넘기지
    // 않는다. Ctrl 자체로 누르면 그대로 맞는다.
    if constexpr (ROCKS_PLATFORM_MAC != 0) {
        if (chord.super && !chord.control && !IsExactChordBound(chord)) {
            chord.super = false;
            chord.control = true;
        }
    }

    return chord;
}

bool CommandList::IsExactChordBound(KeyChord chord) const noexcept {
    for (const auto& entry : actions_) {
        const auto keys = bindings_.Chords(*commands_.Find(entry.id));
        if (chord == keys.primary || chord == keys.secondary) {
            return true;
        }
    }

    return false;
}

bool CommandList::IsChordBound(KeyChord chord) const noexcept {
    return chord.key != input::Key::None && IsExactChordBound(ResolveChord(chord));
}

bool CommandList::Process(KeyChord chord, bool repeat) const noexcept {
    if (chord.key == input::Key::None) {
        return false;
    }

    chord = ResolveChord(chord);
    // 같은 chord가 둘 이상이면 첫 것을 실행하고 겹침을 알린다(조용히 하나만 고르지 않는다
    // — 34.5절).
    SharedPtr<CommandAction> chosen;
    Guid chosenId{};
    for (const auto& entry : actions_) {
        auto keys = bindings_.Chords(*commands_.Find(entry.id));
        const bool matches = chord == keys.primary || chord == keys.secondary;
        if (matches && (!repeat || entry.action->repeat)) {
            if (!chosen) {
                chosen = entry.action;
                chosenId = entry.id;
                continue;
            }

            const CommandInfo* first = commands_.Find(chosenId);
            const CommandInfo* other = commands_.Find(entry.id);
            Log::Warning(LogCommands,
                         "Shortcut is bound to both '{First}' and '{Other}'; running the first",
                         first ? first->label.SourcePattern() : StringView{},
                         other ? other->label.SourcePattern() : StringView{});
            break;
        }
    }

    return chosen ? RunAction(chosen) : false;
}
} // namespace rocks::ui

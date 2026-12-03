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

// null이면 빈 chord, 객체면 키 이름·보조 키다. 모양이 틀리면 CorruptData다.
Result<KeyChord> ReadChord(JsonValue value) noexcept {
    if (!value.IsValid() || value.IsNull()) {
        return Result<KeyChord>::Success({});
    }

    const JsonValue key = value.IsObject() ? value.Find("key") : JsonValue();
    if (!key.IsValid() || !key.IsString()) {
        return Result<KeyChord>::Failure(ErrorCode::CorruptData);
    }

    auto found = FindChordKey(key.GetString());
    if (!found) {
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
        return Result<KeyChord>::Failure(ErrorCode::CorruptData);
    }

    return Result<KeyChord>::Success(chord);
}

bool SameChords(const CommandChords& a, const CommandChords& b) noexcept {
    return a.primary == b.primary && a.secondary == b.secondary;
}

bool RunAction(const SharedPtr<CommandAction>& action) noexcept {
    if (!action || (action->isVisible && !action->isVisible.Execute()) ||
        (action->canExecute && !action->canExecute.Execute())) {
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

Result<void> CommandSet::Add(Guid id, StringView label, StringView description,
                             CommandChords defaults, StringView category,
                             StringView bundle) noexcept {
    if (id == Guid{} || label.IsEmpty() || !Valid(defaults)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Find(id)) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto& alloc = commands_.GetAllocator();
    CommandInfo command{id, String(alloc), String(alloc), defaults, String(alloc), String(alloc)};
    auto stored = command.label.TryAssign(label);
    if (stored) {
        stored = command.description.TryAssign(description);
    }

    if (stored) {
        stored = command.category.TryAssign(category);
    }

    if (stored) {
        stored = command.bundle.TryAssign(bundle);
    }

    if (!stored) {
        return stored;
    }

    return commands_.TryPushBack(Move(command));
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
    : entries_(allocator), sets_(allocator), listeners_(allocator) {
}

Result<void> BindingManager::Register(const CommandSet& set) noexcept {
    for (const CommandSet* known : sets_) {
        if (known == &set) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return sets_.TryPushBack(&set);
}

void BindingManager::Unregister(const CommandSet& set) noexcept {
    for (usize i = 0; i < sets_.Size(); ++i) {
        if (sets_[i] == &set) {
            (void)sets_.TryRemoveAt(i);
            return;
        }
    }
}

Result<void> BindingManager::Store(const CommandInfo& command, CommandChords chords) noexcept {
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
        // 기본과 같아지면 덮어쓰기를 지운다(기본과 다름 판정이 항목 유무와 같아진다).
        (void)entries_.TryRemoveAt(index);
    } else if (present) {
        entries_[index].chords = chords;
    } else {
        auto inserted = entries_.TryInsert({command.id, chords}, index);
        if (!inserted) {
            return inserted;
        }
    }

    NotifyChanged();
    return Result<void>::Success();
}

Result<void> BindingManager::SetChord(const CommandInfo& command, uint32 slot,
                                      KeyChord chord) noexcept {
    if (command.id == Guid{} || slot > CommandSecondarySlot || !Valid(chord)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    CommandChords chords = Chords(command);
    (slot == CommandPrimarySlot ? chords.primary : chords.secondary) = chord;
    if (chords.primary != KeyChord{} && chords.primary == chords.secondary) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Store(command, chords);
}

Result<void> BindingManager::Override(const CommandInfo& command, CommandChords chords) noexcept {
    if (command.id == Guid{} || !Valid(chords)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Store(command, chords);
}

bool BindingManager::RestoreDefault(Guid id) noexcept {
    for (usize i = 0; i < entries_.Size(); ++i) {
        if (entries_[i].id == id) {
            (void)entries_.TryRemoveAt(i);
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

Result<uint64> BindingManager::AddOnChanged(ChangedHandler&& handler) noexcept {
    if (!handler.IsBound()) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 handle = nextListener_++;
    auto added = listeners_.TryPushBack({handle, Move(handler)});
    if (!added) {
        return Result<uint64>::Failure(added.Error());
    }

    return Result<uint64>::Success(handle);
}

void BindingManager::RemoveOnChanged(uint64 handle) noexcept {
    for (usize i = 0; i < listeners_.Size(); ++i) {
        if (listeners_[i].handle == handle) {
            (void)listeners_.TryRemoveAt(i);
            return;
        }
    }
}

void BindingManager::NotifyChanged() noexcept {
    // 알림 안에서 구독을 더하거나 뗄 수 있다 — 번호로 다시 찾는다.
    for (usize i = 0; i < listeners_.Size(); ++i) {
        const uint64 handle = listeners_[i].handle;
        listeners_[i].handler.ExecuteIfBound();
        if (i >= listeners_.Size() || listeners_[i].handle != handle) {
            for (i = 0; i < listeners_.Size() && listeners_[i].handle <= handle; ++i) {
            }

            --i;
        }
    }
}

const CommandInfo* BindingManager::FindRegistered(Guid id) const noexcept {
    for (const CommandSet* set : sets_) {
        if (const CommandInfo* info = set->Find(id)) {
            return info;
        }
    }

    return nullptr;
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
        Log::Warning(LogCommands, "Key bindings are not valid JSON5 and were ignored");
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const JsonValue version = root.Find("version");
    auto number = version.IsValid() && version.IsNumber()
                      ? version.TryGetInt64()
                      : Result<int64>::Failure(ErrorCode::CorruptData);
    if (!number) {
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
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    Array<Entry> loaded(entries_.GetAllocator());
    for (usize i = 0; i < bindings.Size(); ++i) {
        const JsonValue entry = bindings.At(i);
        const JsonValue command = entry.IsObject() ? entry.Find("command") : JsonValue();
        auto id = command.IsValid() && command.IsString()
                      ? TryParseGuid(command.GetString())
                      : Result<Guid>::Failure(ErrorCode::CorruptData);
        auto primary = id ? ReadChord(entry.Find("primary"))
                          : Result<KeyChord>::Failure(ErrorCode::CorruptData);
        auto secondary = primary ? ReadChord(entry.Find("secondary"))
                                 : Result<KeyChord>::Failure(ErrorCode::CorruptData);
        if (!id || !primary || !secondary || id.Value() == Guid{}) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        const CommandChords chords{primary.Value(), secondary.Value()};
        if (!Valid(chords)) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (!sets_.IsEmpty() && !FindRegistered(id.Value())) {
            Log::Warning(LogCommands, "Key binding for unknown command {Command} was skipped",
                         command.GetString());
            continue;
        }

        usize index = 0;
        while (index < loaded.Size() && GuidLess(loaded[index].id, id.Value())) {
            ++index;
        }

        if (index < loaded.Size() && loaded[index].id == id.Value()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        auto inserted = loaded.TryInsert({id.Value(), chords}, index);
        if (!inserted) {
            return inserted;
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

bool CommandList::Process(KeyChord chord, bool repeat) const noexcept {
    if (chord.key == input::Key::None) {
        return false;
    }

    // 같은 chord가 둘 이상이면 첫 것을 실행하고 겹침을 알린다(조용히 하나만 고르지 않는다
    // — 34.5절).
    SharedPtr<CommandAction> chosen;
    Guid chosenId{};
    for (const auto& entry : actions_) {
        auto keys = bindings_.Chords(*commands_.Find(entry.id));
        if ((chord == keys.primary || chord == keys.secondary) &&
            (!repeat || entry.action->repeat)) {
            if (!chosen) {
                chosen = entry.action;
                chosenId = entry.id;
                continue;
            }

            const CommandInfo* first = commands_.Find(chosenId);
            const CommandInfo* other = commands_.Find(entry.id);
            Log::Warning(LogCommands,
                         "Shortcut is bound to both '{First}' and '{Other}'; running the first",
                         first ? first->label.View() : StringView{},
                         other ? other->label.View() : StringView{});
            break;
        }
    }

    return chosen ? RunAction(chosen) : false;
}
} // namespace rocks::ui

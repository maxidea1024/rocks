#include "ExchangeRigTableWriter.h"

#include <Base/InitializerList.h>
#include <ControlRig/ControlRigValue.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <Core/Containers/HashSet.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Core/Text/NumberText.h>
#include <Core/Text/StringBuilder.h>

#include "ExchangeJsonRead.h"
#include "ExchangeRigNodeProperties.h"

namespace rocks::exchange_detail {

namespace exchange_rig_table_writer {

using Kind = ExchangeRigTableLineKind;
using Problem = ExchangeRigNodeProblem;

constexpr StringView LinkedSetting =
    "a setting that Rocks cannot change while the rig runs is connected";
constexpr StringView NoSuchValue = "its setting has a value that Rocks does not have";
constexpr StringView TooManyItems = "it has more items than Rocks allows";
constexpr StringView OtherSetting = "a setting that Rocks does not have is changed on it";
constexpr StringView UnknownPin = "it has a setting that this version of Rocks does not know";
constexpr StringView NotJoined = "Rocks has no node that joins more than two of its values";

// 값과 상관없이 디버그 그림만 바꾸는 핀이다.
constexpr StringView DebugPin = "DebugDrawSettings";

constexpr ExchangeRigTypeRef BoolType{"bool", {}, false};

Result<void> Broken() noexcept {
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 자리의 첫 step이다.
StringView FirstStep(StringView path) noexcept {
    StringView step;
    StringView after;
    return path.Split(".", step, after) ? step : path;
}

StringView AfterFirstStep(StringView path) noexcept {
    StringView step;
    StringView after;
    return path.Split(".", step, after) ? after : StringView();
}

// 공백으로 나뉜 낱말을 하나 떼어 낸다.
StringView TakeWord(StringView& text) noexcept {
    text = text.TrimAscii();
    StringView word;
    StringView after;
    if (!text.Split(" ", word, after)) {
        word = text;
        after = StringView();
    }

    text = after.TrimAscii();
    return word;
}

bool HasFormula(Kind kind) noexcept {
    return kind == Kind::Make || kind == Kind::Give;
}

// 값이 비었는지 묻는 함수다. 이어진 값은 비지 않았다고 본다.
bool AsksForNothing(const ExchangeRigFormula& formula) noexcept {
    return formula.text == "isNone" || formula.text == "isEmpty" || formula.text == "isIdentity";
}

} // namespace exchange_rig_table_writer

Result<void> ExchangeRigTableWriter::Write(StringView block) noexcept {
    using namespace exchange_rig_table_writer;

    auto done = Read(block);
    if (!done) {
        return done;
    }

    if (assembly_.Node().kind == ExchangeRigNodeKind::Aggregate) {
        return WriteAggregate();
    }

    ExchangeRigReading place;
    place.node = assembly_.NodeIndex();
    done = WarnAboutUnknownPins();
    done = done ? FindChoice(0, lines_.Size(), place) : Move(done);
    if (!done || isStopped_) {
        return done;
    }

    if (choicePin_ == ExchangeRigNone) {
        done = Run(0, lines_.Size(), place);
        if (!done || isStopped_) {
            return done;
        }

        Variant variant(allocator_);
        variant.steps = Move(steps_);
        variant.gives = Move(gives_);
        return WriteVariant(variant);
    }

    Array<JsonValue> values(allocator_);
    done = ListChoices(values);
    if (done && values.IsEmpty()) {
        return Stop(Problem::LinkedSetting, LinkedSetting);
    }

    for (usize index = 0; index < values.Size() && done && !isStopped_; ++index) {
        choiceValue_ = values[index];
        Variant variant(allocator_);
        if (index + 1 < values.Size()) {
            const auto condition = AddCondition(values[index]);
            if (!condition) {
                return Result<void>::Failure(condition.Error());
            }

            variant.condition = condition.Value();
        }

        names_.Clear();
        done = Run(0, lines_.Size(), place);
        variant.steps = Move(steps_);
        variant.gives = Move(gives_);
        steps_ = Array<uint32>(allocator_);
        gives_ = Array<Give>(allocator_);
        done = done ? variants_.TryPushBack(Move(variant)) : Move(done);
    }

    return done && !isStopped_ ? WriteVariants() : Move(done);
}

Result<void> ExchangeRigTableWriter::Read(StringView block) noexcept {
    using namespace exchange_rig_table_writer;

    if (auto read = ExchangeRigNodeTable::Read(block, lines_); !read) {
        return read;
    }

    for (const ExchangeRigTableLine& line : lines_) {
        const bool isWhen = line.kind == Kind::When;
        auto formula = Result<uint32>::Success(uint32(ExchangeRigNoFormula));
        if (isWhen || line.kind == Kind::Drop || HasFormula(line.kind)) {
            formula = ReadExchangeRigFormula(HasFormula(line.kind) ? line.text : line.name,
                                             assembly_.Formulas());
        }

        if (!formula) {
            return Result<void>::Failure(formula.Error());
        }

        if (auto kept = formulas_.TryPushBack(formula.Value()); !kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigTableWriter::WarnAboutUnknownPins() noexcept {
    using namespace exchange_rig_table_writer;

    HashSet<StringView> known(allocator_);
    Array<uint32> pending(allocator_);
    auto done = Result<void>::Success();
    for (usize line = 0; line < lines_.Size() && done; ++line) {
        const Kind kind = lines_[line].kind;
        if (kind == Kind::None || kind == Kind::Skip) {
            return Result<void>::Success();
        }

        if (kind == Kind::Give || kind == Kind::Each) {
            const auto added = known.Add(FirstStep(lines_[line].name));
            done = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        }

        if (formulas_[line] != ExchangeRigNoFormula && done) {
            done = pending.TryPushBack(formulas_[line]);
        }
    }

    while (!pending.IsEmpty() && done) {
        const ExchangeRigFormula item = FormulaAt(pending[pending.Size() - 1]);
        (void)pending.TryPopBack();
        if (item.kind == ExchangeRigFormulaKind::Path) {
            const auto added = known.Add(FirstStep(item.text));
            done = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        }

        done = done && item.first != ExchangeRigNoFormula ? pending.TryPushBack(item.first)
                                                          : Move(done);
        done =
            done && item.next != ExchangeRigNoFormula ? pending.TryPushBack(item.next) : Move(done);
    }

    if (!done) {
        return done;
    }

    for (const ExchangeRigSourcePin& pin : assembly_.Source().PinsOf(assembly_.Node())) {
        if (!pin.isExecute && pin.direction != ExchangeRigPinDirection::Output &&
            pin.name != DebugPin && !known.Contains(pin.name)) {
            return assembly_.AddDifference(UnknownPin);
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigTableWriter::Stop(ExchangeRigNodeProblem problem,
                                          StringView reason) noexcept {
    isStopped_ = true;
    return assembly_.Fail(problem, reason);
}

usize ExchangeRigTableWriter::BodyEnd(usize line) const noexcept {
    usize end = line + 1;
    while (end < lines_.Size() && lines_[end].level > lines_[line].level) {
        ++end;
    }

    return end;
}

// --- 설정 ---

Result<ExchangeRigTableWriter::SettingState>
ExchangeRigTableWriter::ReadSetting(const ExchangeRigReading& reading, JsonValue& out) noexcept {
    using namespace exchange_rig_table_writer;
    using State = Result<SettingState>;

    const ExchangeRigFormula formula = FormulaAt(reading.formula);
    switch (formula.kind) {
    case ExchangeRigFormulaKind::Literal: {
        const auto value = assembly_.Literal(formula.text);
        out = value ? value.Value() : JsonValue();
        return value ? State::Success(SettingState::Constant) : State::Failure(value.Error());
    }
    case ExchangeRigFormulaKind::Node:
        return State::Failure(ErrorCode::InvalidArgument);
    case ExchangeRigFormulaKind::Function: {
        if (formula.text == "any" || formula.text == "pick") {
            return ReadJoinedSetting(reading, out);
        }

        if (formula.text == "typeOf" || formula.text == "isArray") {
            return ReadTypeSetting(reading, out);
        }

        if (formula.text == "isRead" || formula.text == "hasMany" ||
            formula.text == "isLongerThan") {
            return ReadUseSetting(reading, out);
        }

        if (formula.text == "columns") {
            return ReadColumns(reading, out);
        }

        JsonValue value;
        auto state = formula.first != ExchangeRigNoFormula
                         ? ReadSetting(With(reading, formula.first), value)
                         : State::Success(SettingState::Missing);
        if (!state) {
            return state;
        }

        const bool isKnown = state.Value() == SettingState::Constant;
        const auto isAnswered =
            assembly_.AskAsset(formula.text, isKnown ? value : JsonValue(), out);
        if (!isAnswered) {
            return State::Failure(isAnswered.Error());
        }

        if (isAnswered.Value()) {
            return State::Success(SettingState::Constant);
        }

        if (formula.first == ExchangeRigNoFormula) {
            return State::Failure(ErrorCode::InvalidArgument);
        }

        if (state.Value() == SettingState::Missing) {
            return state;
        }

        const bool isLinked = state.Value() == SettingState::Linked;
        if (isLinked && !AsksForNothing(formula)) {
            return state;
        }

        const auto folded = isLinked ? assembly_.Literal("false") : assembly_.Fold(formula, value);
        out = folded ? folded.Value() : JsonValue();
        return folded
                   ? State::Success(out.IsValid() ? SettingState::Constant : SettingState::Missing)
                   : State::Failure(folded.Error());
    }
    case ExchangeRigFormulaKind::Path:
        break;
    }

    StringBuilder<64> inner(allocator_);
    const auto pin = assembly_.SplitPlace(reading, formula.text, inner);
    if (!pin) {
        return State::Failure(pin.Error());
    }

    if (pin.Value() == ExchangeRigNone) {
        return State::Success(SettingState::Missing);
    }

    if (pin.Value() == choicePin_ && inner.View() == choicePath_.View() && choiceValue_.IsValid()) {
        out = choiceValue_;
        return State::Success(SettingState::Constant);
    }

    const auto isConstant = assembly_.FindConstant(pin.Value(), inner.View(), out);
    if (!isConstant) {
        return State::Failure(isConstant.Error());
    }

    return State::Success(isConstant.Value() ? SettingState::Constant : SettingState::Linked);
}

Result<ExchangeRigTableWriter::SettingState>
ExchangeRigTableWriter::ReadJoinedSetting(const ExchangeRigReading& reading,
                                          JsonValue& out) noexcept {
    using State = Result<SettingState>;

    const ExchangeRigFormula formula = FormulaAt(reading.formula);
    const auto isTrue = [](JsonValue value) noexcept {
        return ExchangeRigAssembly::IsSameValue(value, "true");
    };
    if (formula.text == "pick") {
        const uint32 first = formula.first;
        const uint32 second =
            first != ExchangeRigNoFormula ? FormulaAt(first).next : ExchangeRigNoFormula;
        const uint32 third =
            second != ExchangeRigNoFormula ? FormulaAt(second).next : ExchangeRigNoFormula;
        if (third == ExchangeRigNoFormula) {
            return State::Failure(ErrorCode::InvalidArgument);
        }

        JsonValue flag;
        const auto state = ReadSetting(With(reading, first), flag);
        if (!state) {
            return State::Failure(state.Error());
        }

        return state.Value() == SettingState::Linked
                   ? State::Success(SettingState::Linked)
                   : ReadSetting(With(reading, isTrue(flag) ? second : third), out);
    }

    // any: 하나라도 참이면 참이다.
    bool isLinked = false;
    for (uint32 item = formula.first; item != ExchangeRigNoFormula; item = FormulaAt(item).next) {
        JsonValue flag;
        const auto state = ReadSetting(With(reading, item), flag);
        if (!state) {
            return State::Failure(state.Error());
        }

        if (state.Value() == SettingState::Constant && isTrue(flag)) {
            out = flag;
            return State::Success(SettingState::Constant);
        }

        isLinked = isLinked || state.Value() == SettingState::Linked;
    }

    if (isLinked) {
        return State::Success(SettingState::Linked);
    }

    const auto no = assembly_.Literal("false");
    out = no ? no.Value() : JsonValue();
    return no ? State::Success(SettingState::Constant) : State::Failure(no.Error());
}

Result<ExchangeRigTableWriter::SettingState>
ExchangeRigTableWriter::ReadTypeSetting(const ExchangeRigReading& reading,
                                        JsonValue& out) noexcept {
    using State = Result<SettingState>;

    const ExchangeRigFormula formula = FormulaAt(reading.formula);
    StringBuilder<64> inner(allocator_);
    const auto pin = formula.first != ExchangeRigNoFormula
                         ? assembly_.SplitPlace(reading, FormulaAt(formula.first).text, inner)
                         : Result<uint32>::Failure(ErrorCode::InvalidArgument);
    if (!pin) {
        return State::Failure(pin.Error());
    }

    ExchangeRigTypeRef type;
    if (pin.Value() == ExchangeRigNone || !assembly_.FindType(pin.Value(), inner.View(), type)) {
        return State::Success(SettingState::Missing);
    }

    StringBuilder<64> text(allocator_);
    const auto written =
        formula.text == "isArray"
            ? text.TryAppend(type.isArray ? StringView("true") : StringView("false"))
            : text.TryAppendFormat("\"{}\"", type.type);
    const auto value =
        written ? assembly_.Literal(text.View()) : Result<JsonValue>::Failure(written.Error());
    out = value ? value.Value() : JsonValue();
    return value ? State::Success(SettingState::Constant) : State::Failure(value.Error());
}

Result<ExchangeRigTableWriter::SettingState>
ExchangeRigTableWriter::ReadUseSetting(const ExchangeRigReading& reading, JsonValue& out) noexcept {
    using State = Result<SettingState>;

    const ExchangeRigFormula formula = FormulaAt(reading.formula);
    if (formula.first == ExchangeRigNoFormula) {
        return State::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 pin = assembly_.FindPin(FormulaAt(formula.first).text);
    bool isTrue = false;
    if (pin != ExchangeRigNone && formula.text == "isRead") {
        isTrue = assembly_.IsRead(pin);
    } else if (pin != ExchangeRigNone) {
        bool isLinked = false;
        const auto count = CountKnownItems(pin, isLinked);
        if (!count) {
            return State::Failure(count.Error());
        }

        if (formula.text == "hasMany") {
            isTrue = isLinked || count.Value() > 1;
        } else {
            const uint32 limit = FormulaAt(formula.first).next;
            const auto most = limit != ExchangeRigNoFormula
                                  ? TryParseUInt32(FormulaAt(limit).text)
                                  : Result<uint32>::Failure(ErrorCode::InvalidArgument);
            if (!most) {
                return State::Failure(most.Error());
            }

            isTrue = count.Value() > most.Value();
        }
    }

    const auto value = assembly_.Literal(isTrue ? StringView("true") : StringView("false"));
    out = value ? value.Value() : JsonValue();
    return value ? State::Success(SettingState::Constant) : State::Failure(value.Error());
}

Result<ExchangeRigTableWriter::SettingState>
ExchangeRigTableWriter::ReadColumns(const ExchangeRigReading& reading, JsonValue& out) noexcept {
    using State = Result<SettingState>;

    const uint32 first = FormulaAt(reading.formula).first;
    if (first == ExchangeRigNoFormula) {
        return State::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 pin = assembly_.FindPin(FormulaAt(first).text);
    const auto count = CountItems(FormulaAt(first).text);
    if (!count) {
        return State::Failure(count.Error());
    }

    StringBuilder<> text(allocator_);
    auto done = text.TryAppend("[");
    for (uint32 item = 0; item < count.Value() && done; ++item) {
        done = text.TryAppend(item == 0 ? StringView("{") : StringView(", {"));
        bool isFirst = true;
        for (uint32 column = FormulaAt(first).next; column != ExchangeRigNoFormula && done;
             column = FormulaAt(column).next) {
            const StringView name = FormulaAt(column).text;
            StringBuilder<64> place(allocator_);
            StringBuilder<> cell(allocator_);
            JsonValue value;
            done = place.TryAppendFormat("{}.{}", item, name);
            const auto isConstant = done ? assembly_.FindConstant(pin, place.View(), value)
                                         : Result<bool>::Failure(done.Error());
            if (!isConstant) {
                return State::Failure(isConstant.Error());
            }

            if (!isConstant.Value()) {
                return State::Success(SettingState::Linked);
            }

            if (!value.IsValid()) {
                continue;
            }

            JsonWriter writer(cell);
            done = writer.Value(value);
            done = done ? writer.Finish() : Move(done);
            done = done ? text.TryAppendFormat("{}\"{}\": {}",
                                               isFirst ? StringView() : StringView(", "), name,
                                               cell.View())
                        : Move(done);
            isFirst = false;
        }

        done = done ? text.TryAppend("}") : Move(done);
    }

    done = done ? text.TryAppend("]") : Move(done);
    const auto value =
        done ? assembly_.Literal(text.View()) : Result<JsonValue>::Failure(done.Error());
    out = value ? value.Value() : JsonValue();
    return value ? State::Success(SettingState::Constant) : State::Failure(value.Error());
}

Result<uint32> ExchangeRigTableWriter::CountItems(StringView name) noexcept {
    using namespace exchange_rig_table_writer;

    const uint32 pin = assembly_.FindPin(name);
    if (pin == ExchangeRigNone) {
        return Result<uint32>::Success(0);
    }

    bool isLinked = false;
    auto count = CountKnownItems(pin, isLinked);
    if (!count || !isLinked) {
        return count;
    }

    const auto stopped = Stop(Problem::LinkedSetting, LinkedSetting);
    return stopped ? Result<uint32>::Success(0) : Result<uint32>::Failure(stopped.Error());
}

Result<uint32> ExchangeRigTableWriter::CountKnownItems(uint32 pin, bool& isLinked) noexcept {
    using namespace exchange_rig_table_writer;

    JsonValue value;
    const auto isConstant = assembly_.FindConstant(pin, StringView(), value);
    if (!isConstant) {
        return Result<uint32>::Failure(isConstant.Error());
    }

    isLinked = false;
    usize count = value.IsArray() ? value.Size() : 0;
    for (const uint32 link : assembly_.Source().LinksInto(pin)) {
        const StringView path = assembly_.Source().Link(link).to.path;
        isLinked = isLinked || (path.IsEmpty() && !isConstant.Value());

        const auto item = TryParseUInt32(FirstStep(path));
        if (item && item.Value() < RigArray::MaxCount && item.Value() >= count) {
            count = item.Value() + 1;
        }
    }

    return Result<uint32>::Success(static_cast<uint32>(count));
}

Result<void> ExchangeRigTableWriter::FindChoice(usize first, usize end,
                                                const ExchangeRigReading& place) noexcept {
    using namespace exchange_rig_table_writer;

    auto done = Result<void>::Success();
    for (usize line = first; line < end && done && !isStopped_; line = BodyEnd(line)) {
        const Kind kind = lines_[line].kind;
        if (HasFormula(kind)) {
            done = FindChoiceIn(With(place, formulas_[line]));
        } else if (kind == Kind::When && !OnlyWarns(line)) {
            JsonValue value;
            const ExchangeRigReading setting = With(place, formulas_[line]);
            const auto state = ReadSetting(setting, value);
            if (!state) {
                return Result<void>::Failure(state.Error());
            }

            auto isTaken = Result<bool>::Success(true);
            if (state.Value() == SettingState::Linked) {
                done = AddChoice(setting);
            } else {
                isTaken = MatchesAny(value, lines_[line].text);
            }

            if (!isTaken) {
                return Result<void>::Failure(isTaken.Error());
            }

            done =
                done && isTaken.Value() ? FindChoice(line + 1, BodyEnd(line), place) : Move(done);
        } else if (kind == Kind::Each) {
            const auto count = CountItems(lines_[line].name);
            if (!count) {
                return Result<void>::Failure(count.Error());
            }

            ExchangeRigReading inside = place;
            inside.each = lines_[line].name;
            for (inside.item = 0; inside.item < count.Value() && done; ++inside.item) {
                done = FindChoice(line + 1, BodyEnd(line), inside);
            }
        }
    }

    return done;
}

Result<void> ExchangeRigTableWriter::FindChoiceIn(const ExchangeRigReading& reading) noexcept {
    const ExchangeRigFormula formula = FormulaAt(reading.formula);
    if (formula.kind != ExchangeRigFormulaKind::Node) {
        return Result<void>::Success();
    }

    auto done = Result<void>::Success();
    for (uint32 item = formula.first; item != ExchangeRigNoFormula && done;
         item = FormulaAt(item).next) {
        const ExchangeRigReading inside = With(reading, item);
        if (!FormulaAt(item).isProperty) {
            done = FindChoiceIn(inside);
            continue;
        }

        JsonValue value;
        const auto state = ReadSetting(inside, value);
        if (!state) {
            return Result<void>::Failure(state.Error());
        }

        done = state.Value() == SettingState::Linked ? AddChoice(inside) : Move(done);
    }

    return done;
}

Result<void> ExchangeRigTableWriter::AddChoice(const ExchangeRigReading& reading) noexcept {
    using namespace exchange_rig_table_writer;

    // 함수의 안쪽에 있는 핀의 자리를 찾는다.
    ExchangeRigReading place = reading;
    while (FormulaAt(place.formula).kind == ExchangeRigFormulaKind::Function) {
        // 인자 가운데 이어진 것을 따라간다.
        uint32 linked = FormulaAt(place.formula).first;
        for (uint32 item = linked; item != ExchangeRigNoFormula; item = FormulaAt(item).next) {
            JsonValue unused;
            const auto state = ReadSetting(With(place, item), unused);
            if (!state) {
                return Result<void>::Failure(state.Error());
            }

            if (state.Value() == SettingState::Linked) {
                linked = item;
                break;
            }
        }

        place.formula = linked;
    }

    StringBuilder<64> inner(allocator_);
    const auto pin = assembly_.SplitPlace(place, FormulaAt(place.formula).text, inner);
    if (!pin) {
        return Result<void>::Failure(pin.Error());
    }

    if (choicePin_ == ExchangeRigNone) {
        choicePin_ = pin.Value();
        choiceReading_ = place;
        return choicePath_.TryAssign(inner.View());
    }

    // 둘 이상이면 고를 것이 너무 많다.
    return choicePin_ == pin.Value() && choicePath_.View() == inner.View()
               ? Result<void>::Success()
               : Stop(Problem::LinkedSetting, LinkedSetting);
}

Result<void> ExchangeRigTableWriter::ListChoices(Array<JsonValue>& out) noexcept {
    ExchangeRigTypeRef type;
    if (!assembly_.FindType(choicePin_, choicePath_.View(), type) || type.isArray) {
        return Result<void>::Success();
    }

    if (type.type == "bool") {
        for (const StringView text : {StringView("true"), StringView("false")}) {
            const auto value = assembly_.Literal(text);
            auto kept =
                value ? out.TryPushBack(value.Value()) : Result<void>::Failure(value.Error());
            if (!kept) {
                return kept;
            }
        }

        return Result<void>::Success();
    }

    const JsonValue known = assembly_.Types().EnumValues(type);
    for (usize index = 0; index < known.Size(); ++index) {
        StringView name;
        const JsonValue value = Member(known.At(index), "name");
        if (!ReadString(value, name) || name.EndsWith("_MAX") || name == "Max") {
            continue;
        }

        if (auto kept = out.TryPushBack(value); !kept) {
            return kept;
        }
    }

    if (out.Size() > MaxChoices) {
        out.Clear();
    }

    return Result<void>::Success();
}

Result<uint32> ExchangeRigTableWriter::AddCondition(JsonValue value) noexcept {
    ExchangeRigReading condition = choiceReading_;
    StringView name;
    if (ReadString(value, name)) {
        // "is(설정, 이름)"을 만든다. 마디를 더하는 동안 앞의 것이 옮겨질 수 있다.
        Array<ExchangeRigFormula>& formulas = assembly_.Formulas();
        ExchangeRigFormula setting = FormulaAt(choiceReading_.formula);
        ExchangeRigFormula wanted;
        wanted.kind = ExchangeRigFormulaKind::Path;
        wanted.text = name;
        const uint32 first = static_cast<uint32>(formulas.Size());
        setting.next = first + 1;
        ExchangeRigFormula test;
        test.kind = ExchangeRigFormulaKind::Function;
        test.text = "is";
        test.first = first;
        auto kept = formulas.TryPushBack(setting);
        kept = kept ? formulas.TryPushBack(wanted) : Move(kept);
        kept = kept ? formulas.TryPushBack(test) : Move(kept);
        if (!kept) {
            return Result<uint32>::Failure(kept.Error());
        }

        condition.formula = first + 2;
    }

    const auto port =
        assembly_.Expressions().AddConstantNode(RigPinTypeOf(RigValueType::Bool, false));
    const auto placed = port ? assembly_.PlaceReading(condition, port.Value())
                             : Result<void>::Failure(port.Error());
    return placed
               ? assembly_.Value(port.Value().node, "Result", exchange_rig_table_writer::BoolType)
               : Result<uint32>::Failure(placed.Error());
}

// --- 줄 ---

Result<void> ExchangeRigTableWriter::Run(usize first, usize end,
                                         const ExchangeRigReading& place) noexcept {
    using namespace exchange_rig_table_writer;

    auto done = Result<void>::Success();
    for (usize line = first; line < end && done && !isStopped_; line = BodyEnd(line)) {
        const ExchangeRigTableLine& item = lines_[line];
        switch (item.kind) {
        case Kind::Make: {
            const auto node = MakeNode(With(place, formulas_[line]));
            done = node ? Result<void>::Success() : Result<void>::Failure(node.Error());
            done = done && !item.name.IsEmpty()
                       ? names_.TryPushBack(NodeName{item.name, node.Value()})
                       : Move(done);
            break;
        }
        case Kind::Give:
            done = RunGive(line, place);
            break;
        case Kind::Drop:
            done = RunDrop(line, place);
            break;
        case Kind::When:
            done = RunWhen(line, place);
            break;
        case Kind::Each:
            done = RunEach(line, place);
            break;
        case Kind::Differs:
            done = assembly_.AddDifference(item.text);
            break;
        case Kind::None:
            done = Stop(Problem::NoMatch, item.text);
            break;
        case Kind::Skip:
            done = assembly_.Skip();
            break;
        }
    }

    return done;
}

bool ExchangeRigTableWriter::OnlyWarns(usize line) const noexcept {
    using namespace exchange_rig_table_writer;

    for (usize inside = line + 1; inside < BodyEnd(line); ++inside) {
        if (lines_[inside].kind != Kind::Differs && lines_[inside].kind != Kind::When) {
            return false;
        }
    }

    return true;
}

Result<void> ExchangeRigTableWriter::RunWhen(usize line, const ExchangeRigReading& place) noexcept {
    JsonValue value;
    const auto state = ReadSetting(With(place, formulas_[line]), value);
    const auto isTaken =
        state && state.Value() == SettingState::Constant
            ? MatchesAny(value, lines_[line].text)
            : (state
                   ? Result<bool>::Success(state.Value() == SettingState::Linked && OnlyWarns(line))
                   : Result<bool>::Failure(state.Error()));
    if (!isTaken) {
        return Result<void>::Failure(isTaken.Error());
    }

    return isTaken.Value() ? Run(line + 1, BodyEnd(line), place) : Result<void>::Success();
}

Result<void> ExchangeRigTableWriter::RunEach(usize line, const ExchangeRigReading& place) noexcept {
    const auto count = CountItems(lines_[line].name);
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    ExchangeRigReading inside = place;
    inside.each = lines_[line].name;
    auto done = Result<void>::Success();
    for (inside.item = 0; inside.item < count.Value() && done && !isStopped_; ++inside.item) {
        done = Run(line + 1, BodyEnd(line), inside);
    }

    return done;
}

Result<void> ExchangeRigTableWriter::RunGive(usize line, const ExchangeRigReading& place) noexcept {
    using namespace exchange_rig_table_writer;

    const StringView name = lines_[line].name;
    const uint32 pin = assembly_.FindPin(FirstStep(name));
    if (pin == ExchangeRigNone) {
        // 다른 버전의 UE 노드다. 없는 출력은 아무도 읽지 않는다.
        return Result<void>::Success();
    }

    const ExchangeRigPinDirection direction = assembly_.Source().Pins()[pin].direction;
    if (direction == ExchangeRigPinDirection::Output && !assembly_.IsRead(pin)) {
        return Result<void>::Success();
    }

    Give give;
    give.give.pin = pin;
    give.give.path = AfterFirstStep(name);
    const ExchangeRigReading reading = With(place, formulas_[line]);
    const ExchangeRigFormula formula = FormulaAt(reading.formula);
    const uint32 made =
        formula.kind == ExchangeRigFormulaKind::Path ? FindNode(formula.text) : ExchangeRigNone;
    if (formula.kind != ExchangeRigFormulaKind::Node && made == ExchangeRigNone) {
        give.give.reading = reading;
        return gives_.TryPushBack(give);
    }

    const auto node =
        made != ExchangeRigNone ? Result<uint32>::Success(uint32(made)) : MakeNode(reading);
    if (!node) {
        return Result<void>::Failure(node.Error());
    }

    if (isStopped_) {
        return Result<void>::Success();
    }

    const auto value = made != ExchangeRigNone ? ReadMadePath(made, AfterFirstStep(formula.text))
                                               : ReadFirstOutput(node.Value());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    if (value.Value().expression == ExchangeRigNone) {
        return Broken();
    }

    give.give.expression = value.Value().expression;
    give.isInOut = value.Value().isInOut;
    give.isExecuted = steps_.Contains(node.Value());
    return gives_.TryPushBack(give);
}

Result<void> ExchangeRigTableWriter::RunDrop(usize line, const ExchangeRigReading& place) noexcept {
    using namespace exchange_rig_table_writer;

    if (lines_[line].text.IsEmpty()) {
        return Result<void>::Success();
    }

    JsonValue value;
    const auto state = ReadSetting(With(place, formulas_[line]), value);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    const auto isKnown = MatchesAny(value, lines_[line].text);
    if (!isKnown) {
        return Result<void>::Failure(isKnown.Error());
    }

    return state.Value() == SettingState::Missing ||
                   (state.Value() == SettingState::Constant && isKnown.Value())
               ? Result<void>::Success()
               : assembly_.AddDifference(OtherSetting);
}

Result<bool> ExchangeRigTableWriter::MatchesAny(JsonValue value, StringView words) const noexcept {
    using namespace exchange_rig_table_writer;

    if (words.IsEmpty()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    bool isFound = false;
    while (!words.IsEmpty()) {
        const StringView word = TakeWord(words);
        isFound = isFound || ExchangeRigAssembly::IsSameValue(value, word);
    }

    return Result<bool>::Success(isFound);
}

// --- 노드 ---

Result<uint32> ExchangeRigTableWriter::AddNode(const ExchangeRigReading& reading) noexcept {
    using namespace exchange_rig_table_writer;

    const ExchangeRigFormula formula = FormulaAt(reading.formula);
    const ExchangeRigDraft& draft = assembly_.Draft();
    const ControlRigCatalogNode* const type =
        draft.Catalog().Find(draft.Catalog().FindName(formula.text));
    const bool hasProperties =
        formula.first != ExchangeRigNoFormula && FormulaAt(formula.first).isProperty;
    if (type == nullptr || (hasProperties && type->Properties() == nullptr)) {
        return Result<uint32>::Failure(ErrorCode::NotFound);
    }

    if (!hasProperties) {
        return assembly_.Add(formula.text);
    }

    const TypeSchema& schema = type->Properties()();
    nodegraph::NodePropertyWriter writer(allocator_, schema);
    for (uint32 item = formula.first; item != ExchangeRigNoFormula && FormulaAt(item).isProperty;
         item = FormulaAt(item).next) {
        JsonValue value;
        const auto state = ReadSetting(With(reading, item), value);
        auto done = state ? Result<void>::Success() : Result<void>::Failure(state.Error());
        if (done && state.Value() == SettingState::Constant && value.IsValid()) {
            done =
                WriteExchangeRigProperty(writer, schema, FormulaAt(item).name, value, allocator_);
            if (!done && done.Error() == ErrorCode::CorruptData) {
                done = Stop(Problem::NoMatch, NoSuchValue);
            } else if (!done && done.Error() == ErrorCode::CapacityExceeded) {
                done = Stop(Problem::NoMatch, TooManyItems);
            }
        } else if (done && state.Value() == SettingState::Linked) {
            // 이어진 설정이 둘이다. 하나는 고른 값으로 정해졌다.
            done = Stop(Problem::LinkedSetting, LinkedSetting);
        } else if (done && FormulaAt(item).kind != ExchangeRigFormulaKind::Path) {
            done = Stop(Problem::NoMatch, NoSuchValue);
        }

        if (!done) {
            return Result<uint32>::Failure(done.Error());
        }
    }

    const auto properties = writer.Finish();
    return properties ? assembly_.Add(formula.text, properties.Value().View())
                      : Result<uint32>::Failure(properties.Error());
}

Result<uint32> ExchangeRigTableWriter::MakeNode(const ExchangeRigReading& reading) noexcept {
    const auto made = AddNode(reading);
    if (!made || isStopped_) {
        return made ? Result<uint32>::Success(0) : Result<uint32>::Failure(made.Error());
    }

    const uint32 node = made.Value();
    ExchangeRigDraft& draft = assembly_.Draft();
    const auto pins = draft.PinsOf(node);
    if (!pins) {
        return Result<uint32>::Failure(pins.Error());
    }

    const auto isNamed = [&](StringView pin) noexcept {
        for (uint32 item = FormulaAt(reading.formula).first; item != ExchangeRigNoFormula;
             item = FormulaAt(item).next) {
            if (!FormulaAt(item).isProperty && FormulaAt(item).name == pin) {
                return true;
            }
        }

        return false;
    };
    // 이름 없이 줄 수 있는 핀이다. 설정에 따라 가운데에 생기는 핀은 이름으로 주므로, 있든 없든 뒤의
    // 값이 밀리지 않는다.
    Array<ExchangeRigPort> inputs(allocator_);
    bool isExecuted = false;
    for (const ControlRigNodePin& pin : pins.Value()) {
        if (pin.pin.direction == RigPinDirection::Output) {
            continue;
        }

        if (pin.pin.kind == RigPinKind::Execution) {
            isExecuted = true;
            continue;
        }

        if (isNamed(pin.pin.key)) {
            continue;
        }

        const auto port = draft.Port(node, pin.pin.key);
        const auto kept =
            port ? inputs.TryPushBack(port.Value()) : Result<void>::Failure(port.Error());
        if (!kept) {
            return Result<uint32>::Failure(kept.Error());
        }
    }

    // 이름이 있는 인자는 이름으로, 없는 것은 남은 핀에 앞에서부터 차례로 놓는다.
    usize next = 0;
    for (uint32 item = FormulaAt(reading.formula).first; item != ExchangeRigNoFormula;
         item = FormulaAt(item).next) {
        const ExchangeRigFormula argument = FormulaAt(item);
        if (argument.isProperty) {
            continue;
        }

        if (argument.name.IsEmpty() && next == inputs.Size()) {
            return Result<uint32>::Failure(ErrorCode::InvalidArgument);
        }

        if (argument.isOptional) {
            const auto optional = draft.Port(node, argument.name);
            const auto type = optional ? draft.PinType(optional.Value())
                                       : Result<nodegraph::PinTypeId>::Failure(optional.Error());
            if (!type) {
                return Result<uint32>::Failure(type.Error());
            }

            if (type.Value() == nodegraph::UnresolvedPinType) {
                continue;
            }
        }

        const auto port = argument.name.IsEmpty()
                              ? Result<ExchangeRigPort>::Success(ExchangeRigPort(inputs[next++]))
                              : draft.Port(node, argument.name);
        const auto placed = port ? Place(With(reading, item), node, port.Value())
                                 : Result<void>::Failure(port.Error());
        if (!placed) {
            return Result<uint32>::Failure(placed.Error());
        }

        if (isStopped_) {
            return Result<uint32>::Success(0);
        }
    }

    const auto kept = isExecuted ? steps_.TryPushBack(node) : Result<void>::Success();
    return kept ? Result<uint32>::Success(uint32(node)) : Result<uint32>::Failure(kept.Error());
}

Result<void> ExchangeRigTableWriter::Place(const ExchangeRigReading& argument, uint32 node,
                                           const ExchangeRigPort& port) noexcept {
    using namespace exchange_rig_table_writer;

    const auto type = assembly_.Draft().PinType(port);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (type.Value() == nodegraph::UnresolvedPinType) {
        // 표에 적은 핀이 없다.
        return Broken();
    }

    ExchangeRigReading reading = argument;
    const auto isReading = Retarget(reading);
    if (!isReading) {
        return Result<void>::Failure(isReading.Error());
    }

    if (!isReading.Value()) {
        SetAnyType(node, type.Value(), assembly_.Expressions()[operands_.previous].pinType);
        return assembly_.PlaceExpression(operands_.previous, port);
    }

    const ExchangeRigFormula formula = FormulaAt(reading.formula);
    if (formula.kind == ExchangeRigFormulaKind::Node) {
        const auto inner = MakeNode(reading);
        if (!inner || isStopped_) {
            return inner ? Result<void>::Success() : Result<void>::Failure(inner.Error());
        }

        const auto value = ReadFirstOutput(inner.Value());
        return value ? PlaceValue(value.Value(), node, port, type.Value())
                     : Result<void>::Failure(value.Error());
    }

    if (formula.kind == ExchangeRigFormulaKind::Path) {
        if (const uint32 made = FindNode(formula.text); made != ExchangeRigNone) {
            const auto value = ReadMadePath(made, AfterFirstStep(formula.text));
            return value ? PlaceValue(value.Value(), node, port, type.Value())
                         : Result<void>::Failure(value.Error());
        }
    }

    if (IsRigAnyPinType(type.Value())) {
        const auto found = TypeOf(reading);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        SetAnyType(node, type.Value(), found.Value());
    }

    return assembly_.PlaceReading(reading, port);
}

Result<void> ExchangeRigTableWriter::PlaceValue(const Value& value, uint32 node,
                                                const ExchangeRigPort& port,
                                                nodegraph::PinTypeId type) noexcept {
    if (IsRigAnyPinType(type)) {
        SetAnyType(node, type, value.type);
    }

    if (value.port.node != ExchangeRigNone && (IsRigAnyPinType(type) || value.type == type)) {
        return assembly_.Draft().Connect(value.port, port);
    }

    return value.expression != ExchangeRigNone ? assembly_.PlaceExpression(value.expression, port)
                                               : exchange_rig_table_writer::Broken();
}

Result<bool> ExchangeRigTableWriter::Retarget(ExchangeRigReading& argument) noexcept {
    const ExchangeRigFormula formula = FormulaAt(argument.formula);
    if (operands_.next.IsEmpty() || formula.kind != ExchangeRigFormulaKind::Path) {
        return Result<bool>::Success(true);
    }

    if (formula.text == operands_.first) {
        return Result<bool>::Success(operands_.previous == ExchangeRigNone);
    }

    if (formula.text != operands_.second) {
        return Result<bool>::Success(true);
    }

    ExchangeRigFormula changed = formula;
    changed.text = operands_.next;
    argument.formula = static_cast<uint32>(assembly_.Formulas().Size());
    const auto kept = assembly_.Formulas().TryPushBack(changed);
    return kept ? Result<bool>::Success(true) : Result<bool>::Failure(kept.Error());
}

Result<nodegraph::PinTypeId>
ExchangeRigTableWriter::TypeOf(const ExchangeRigReading& reading) noexcept {
    using namespace exchange_rig_table_writer;
    using Found = Result<nodegraph::PinTypeId>;

    const ExchangeRigFormula formula = FormulaAt(reading.formula);
    ExchangeRigTypeRef type;
    if (formula.kind == ExchangeRigFormulaKind::Function) {
        if (formula.text == "pick") {
            const uint32 second = formula.first != ExchangeRigNoFormula
                                      ? FormulaAt(formula.first).next
                                      : ExchangeRigNoFormula;
            return second != ExchangeRigNoFormula ? TypeOf(With(reading, second))
                                                  : Found::Failure(ErrorCode::InvalidArgument);
        }

        const bool isTest = formula.text == "is" || formula.text == "not" ||
                            formula.text == "hasKeys" || formula.text == "hasCurveAsset" ||
                            AsksForNothing(formula);
        const bool isNumber =
            formula.text == "enum" || formula.text == "axis" || formula.text == "filter";
        return Found::Success(RigPinTypeOf(
            isTest ? RigValueType::Bool : (isNumber ? RigValueType::Int : RigValueType::Element),
            false));
    }

    if (formula.kind == ExchangeRigFormulaKind::Literal) {
        const auto value = assembly_.Literal(formula.text);
        if (!value) {
            return Found::Failure(value.Error());
        }

        return Found::Success(ExchangeRigAssembly::FindLiteralType(value.Value(), type)
                                  ? assembly_.Expressions().PinTypeOf(type)
                                  : nodegraph::UnresolvedPinType);
    }

    StringBuilder<64> inner(allocator_);
    const auto pin = assembly_.SplitPlace(reading, formula.text, inner);
    if (!pin) {
        return Found::Failure(pin.Error());
    }

    return Found::Success(pin.Value() != ExchangeRigNone &&
                                  assembly_.FindType(pin.Value(), inner.View(), type)
                              ? assembly_.Expressions().PinTypeOf(type)
                              : nodegraph::UnresolvedPinType);
}

void ExchangeRigTableWriter::SetAnyType(uint32 node, nodegraph::PinTypeId pin,
                                        nodegraph::PinTypeId type) noexcept {
    // 배열의 핀이면 그 원소가 Any다. 아니면 값이 통째로 Any다.
    const bool isKnown = IsRigValuePinType(type);
    const nodegraph::PinTypeId found =
        isKnown && IsRigArrayPinType(pin) ? RigPinTypeAs(type, false) : type;
    for (AnyType& known : anyTypes_) {
        if (known.node == node) {
            known.type = known.type == nodegraph::UnresolvedPinType ? found : known.type;
            return;
        }
    }

    // 담지 못하면 출력을 읽을 때 타입을 모르는 것으로 드러난다.
    (void)anyTypes_.TryPushBack(AnyType{node, found});
}

nodegraph::PinTypeId ExchangeRigTableWriter::FindAnyType(uint32 node) const noexcept {
    for (const AnyType& known : anyTypes_) {
        if (known.node == node) {
            return known.type;
        }
    }

    return nodegraph::UnresolvedPinType;
}

uint32 ExchangeRigTableWriter::FindNode(StringView path) const noexcept {
    const StringView name = exchange_rig_table_writer::FirstStep(path);
    // 되풀이하는 블록은 같은 이름을 다시 쓴다. 마지막 것이 지금 것이다.
    for (usize index = names_.Size(); index-- > 0;) {
        if (names_[index].name == name) {
            return names_[index].node;
        }
    }

    return ExchangeRigNone;
}

Result<ExchangeRigTableWriter::Value>
ExchangeRigTableWriter::ReadMadePath(uint32 node, StringView path) noexcept {
    using namespace exchange_rig_table_writer;

    return ReadMade(node, FirstStep(path), AfterFirstStep(path));
}

Result<ExchangeRigTableWriter::Value>
ExchangeRigTableWriter::ReadFirstOutput(uint32 node) noexcept {
    const auto pins = assembly_.Draft().PinsOf(node);
    if (!pins) {
        return Result<Value>::Failure(pins.Error());
    }

    for (const ControlRigNodePin& pin : pins.Value()) {
        if (pin.pin.direction != RigPinDirection::Input && pin.pin.kind != RigPinKind::Execution) {
            return ReadMade(node, pin.pin.key, StringView());
        }
    }

    return Result<Value>::Failure(ErrorCode::InvalidArgument);
}

Result<ExchangeRigTableWriter::Value> ExchangeRigTableWriter::ReadMade(uint32 node, StringView pin,
                                                                       StringView inner) noexcept {
    using Read = Result<Value>;

    ExchangeRigDraft& draft = assembly_.Draft();
    const auto pins = draft.PinsOf(node);
    if (!pins) {
        return Read::Failure(pins.Error());
    }

    Value value;
    for (const ControlRigNodePin& item : pins.Value()) {
        if (item.pin.key == pin && item.pin.direction != RigPinDirection::Input) {
            value.type = item.type;
            value.isInOut = item.pin.direction == RigPinDirection::InOut;
        }
    }

    const auto port = draft.Port(node, pin);
    if (!port || value.type == nodegraph::UnresolvedPinType) {
        return Read::Failure(port ? ErrorCode::InvalidArgument : port.Error());
    }

    value.port = port.Value();
    if (IsRigAnyPinType(value.type)) {
        const nodegraph::PinTypeId element = FindAnyType(node);
        if (element == nodegraph::UnresolvedPinType) {
            return Read::Failure(ErrorCode::InvalidArgument);
        }

        value.type = IsRigArrayPinType(value.type) ? RigPinTypeAs(element, true) : element;
    }

    ExchangeRigTypeRef type;
    if (!ExchangeRigAssembly::FindTypeOf(value.type, type)) {
        return inner.IsEmpty() ? Read::Success(Value(value))
                               : Read::Failure(ErrorCode::InvalidArgument);
    }

    const auto whole = assembly_.Value(node, pin, type);
    const auto part = whole ? assembly_.Expressions().Descend(whole.Value(), inner)
                            : Result<uint32>::Failure(whole.Error());
    if (!part) {
        return Read::Failure(part.Error());
    }

    value.expression = part.Value();
    if (!inner.IsEmpty()) {
        // 성분은 식으로만 놓는다.
        value.port = ExchangeRigPort{};
        value.type = assembly_.Expressions()[part.Value()].pinType;
    }

    return Read::Success(Value(value));
}

// --- 결과 ---

Result<void> ExchangeRigTableWriter::WriteAggregate() noexcept {
    using namespace exchange_rig_table_writer;

    Array<StringView> operands(allocator_);
    for (const ExchangeRigSourcePin& pin : assembly_.Source().PinsOf(assembly_.Node())) {
        if (pin.isExecute || pin.direction != ExchangeRigPinDirection::Input) {
            continue;
        }

        if (auto kept = operands.TryPushBack(pin.name); !kept) {
            return kept;
        }
    }

    const bool isJoined = lines_.Size() == 1 && lines_[0].kind == Kind::Give &&
                          FormulaAt(formulas_[0]).kind == ExchangeRigFormulaKind::Node;
    const uint32 output = isJoined ? assembly_.FindPin(lines_[0].name) : ExchangeRigNone;
    if (operands.Size() < 2 || output == ExchangeRigNone) {
        return Stop(Problem::NoMatch, NotJoined);
    }

    // 앞의 결과와 다음 값을 차례로 합친다.
    ExchangeRigReading reading;
    reading.node = assembly_.NodeIndex();
    reading.formula = formulas_[0];
    operands_.first = operands[0];
    operands_.second = operands[1];
    for (usize index = 1; index < operands.Size(); ++index) {
        operands_.next = operands[index];
        const auto node = MakeNode(reading);
        const auto value =
            node ? ReadFirstOutput(node.Value()) : Result<Value>::Failure(node.Error());
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        operands_.previous = value.Value().expression;
    }

    ExchangeRigGive give;
    give.pin = output;
    give.expression = operands_.previous;
    return assembly_.SetGives(output, Span<const ExchangeRigGive>(&give, 1));
}

bool ExchangeRigTableWriter::IsExecuted() const noexcept {
    return assembly_.FindExecutePin(false) != ExchangeRigNone ||
           assembly_.FindExecutePin(true) != ExchangeRigNone;
}

Result<void> ExchangeRigTableWriter::CollectGives(const Variant& variant, uint32 pin,
                                                  Array<ExchangeRigGive>& out, bool& isExecuted,
                                                  bool& isInOut) const noexcept {
    isExecuted = true;
    isInOut = true;
    for (const Give& give : variant.gives) {
        if (give.give.pin != pin) {
            continue;
        }

        isExecuted = isExecuted && give.isExecuted;
        isInOut = isInOut && give.isInOut;
        if (auto kept = out.TryPushBack(give.give); !kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigTableWriter::WriteVariant(Variant& variant) noexcept {
    using namespace exchange_rig_table_writer;

    const bool isExecuted = IsExecuted();
    if (!isExecuted && !variant.steps.IsEmpty()) {
        return Broken();
    }

    const ExchangeRigSourceNode& node = assembly_.Node();
    for (uint32 pin = node.firstPin; pin < node.firstPin + node.pinCount; ++pin) {
        Array<ExchangeRigGive> gives(allocator_);
        bool isMade = false;
        bool isInOut = false;
        if (auto collected = CollectGives(variant, pin, gives, isMade, isInOut); !collected) {
            return collected;
        }

        if (gives.IsEmpty()) {
            continue;
        }

        const ExchangeRigPinDirection direction = assembly_.Source().Pins()[pin].direction;
        const bool isEdited = direction == ExchangeRigPinDirection::IO;
        if (!isEdited && direction != ExchangeRigPinDirection::Output) {
            return Broken();
        }

        if (isEdited && isExecuted && !(isMade && isInOut)) {
            if (auto written = assembly_.WriteBackGives(pin, gives.View()); !written) {
                return written;
            }

            continue;
        }

        auto done = assembly_.SetGives(pin, gives.View());
        if (done && isExecuted && !isMade) {
            const auto held = assembly_.HoldOutput(pin, variant.steps);
            done = held ? Result<void>::Success() : Result<void>::Failure(held.Error());
        }

        if (!done) {
            return done;
        }
    }

    return variant.steps.IsEmpty() ? Result<void>::Success()
                                   : assembly_.Chain(variant.steps.View());
}

Result<uint32> ExchangeRigTableWriter::ComposeVariant(const Variant& variant, uint32 pin) noexcept {
    Array<ExchangeRigGive> gives(allocator_);
    bool isMade = false;
    bool isInOut = false;
    auto done = CollectGives(variant, pin, gives, isMade, isInOut);
    const ExchangeRigSourcePin& source = assembly_.Source().Pins()[pin];
    if (done && gives.IsEmpty() && source.direction == ExchangeRigPinDirection::IO) {
        // 이 값에서는 들어온 것을 그대로 둔다.
        ExchangeRigFormula formula;
        formula.kind = ExchangeRigFormulaKind::Path;
        formula.text = source.name;
        ExchangeRigGive give;
        give.pin = pin;
        give.reading.node = assembly_.NodeIndex();
        give.reading.formula = static_cast<uint32>(assembly_.Formulas().Size());
        done = assembly_.Formulas().TryPushBack(formula);
        done = done ? gives.TryPushBack(give) : Move(done);
    }

    return done ? assembly_.ComposeGives(pin, gives.View()) : Result<uint32>::Failure(done.Error());
}

Result<void> ExchangeRigTableWriter::WriteVariants() noexcept {
    using namespace exchange_rig_table_writer;

    const bool isExecuted = IsExecuted();
    const ExchangeRigSourceNode& node = assembly_.Node();
    for (uint32 pin = node.firstPin; pin < node.firstPin + node.pinCount; ++pin) {
        bool isGiven = false;
        for (const Variant& variant : variants_) {
            for (const Give& give : variant.gives) {
                isGiven = isGiven || give.give.pin == pin;
            }
        }

        if (!isGiven) {
            continue;
        }

        Array<ExchangeRigTypeRef> cells(allocator_);
        const auto isKnown = assembly_.CellsOf(assembly_.Source().Pins()[pin].name, cells);
        if (!isKnown || !isKnown.Value()) {
            return isKnown ? Result<void>::Success() : Result<void>::Failure(isKnown.Error());
        }

        auto done = isExecuted ? JoinSteps(pin, cells.View()) : JoinValues(pin, cells.View());
        if (!done) {
            return done;
        }
    }

    return isExecuted ? WriteBranches() : Result<void>::Success();
}

Result<void> ExchangeRigTableWriter::JoinValues(uint32 pin,
                                                Span<const ExchangeRigTypeRef> cells) noexcept {
    // 마지막 값에서 시작해 앞의 값마다 If로 감싼다.
    Array<uint32> joined(allocator_);
    for (usize index = variants_.Size(); index-- > 0;) {
        const Variant& variant = variants_[index];
        const auto whole = ComposeVariant(variant, pin);
        if (!whole) {
            return Result<void>::Failure(whole.Error());
        }

        for (uint32 cell = 0; cell < cells.Size(); ++cell) {
            auto value = assembly_.Expressions().Cell(whole.Value(), cell);
            if (!value) {
                return Result<void>::Failure(value.Error());
            }

            if (index + 1 == variants_.Size()) {
                if (auto kept = joined.TryPushBack(value.Value()); !kept) {
                    return kept;
                }

                continue;
            }

            const auto pick = assembly_.Add(ControlRigIfNodeKey);
            if (!pick) {
                return Result<void>::Failure(pick.Error());
            }

            const struct {
                StringView pin;
                uint32 value;
            } inputs[] = {
                {"Condition", variant.condition}, {"True", value.Value()}, {"False", joined[cell]}};
            for (const auto& input : inputs) {
                const auto port = assembly_.Draft().Port(pick.Value(), input.pin);
                auto placed = port ? assembly_.PlaceExpression(input.value, port.Value())
                                   : Result<void>::Failure(port.Error());
                if (!placed) {
                    return placed;
                }
            }

            value = assembly_.Value(pick.Value(), "Result", cells[cell]);
            if (!value) {
                return Result<void>::Failure(value.Error());
            }

            joined[cell] = value.Value();
        }
    }

    return assembly_.Output(assembly_.Source().Pins()[pin].name, joined.View());
}

Result<void> ExchangeRigTableWriter::JoinSteps(uint32 pin,
                                               Span<const ExchangeRigTypeRef> cells) noexcept {
    const ExchangeRigSourcePin& source = assembly_.Source().Pins()[pin];
    Array<Name> names(allocator_);
    Array<uint32> getters(allocator_);
    for (const ExchangeRigTypeRef& cell : cells) {
        const auto name = assembly_.AddHidden(source.name, cell);
        const auto getter =
            name ? assembly_.ReadHidden(name.Value(), cell) : Result<uint32>::Failure(name.Error());
        auto kept =
            getter ? names.TryPushBack(name.Value()) : Result<void>::Failure(getter.Error());
        kept = kept ? getters.TryPushBack(getter.Value()) : Move(kept);
        if (!kept) {
            return kept;
        }
    }

    for (Variant& variant : variants_) {
        const auto value = ComposeVariant(variant, pin);
        auto done = value
                        ? assembly_.SetVariables(value.Value(), names.View(), cells, variant.steps)
                        : Result<void>::Failure(value.Error());
        if (!done) {
            return done;
        }
    }

    return source.direction == ExchangeRigPinDirection::IO
               ? assembly_.WriteBack(source.name, getters.View())
               : assembly_.Output(source.name, getters.View());
}

Result<void> ExchangeRigTableWriter::WriteBranches() noexcept {
    ExchangeRigDraft& draft = assembly_.Draft();
    bool hasSteps = false;
    for (const Variant& variant : variants_) {
        hasSteps = hasSteps || !variant.steps.IsEmpty();
    }

    if (!hasSteps) {
        return Result<void>::Success();
    }

    const auto connect = [&](uint32 branch, StringView pin, Span<const uint32> steps) noexcept {
        auto done = steps.IsEmpty() ? Result<void>::Success()
                                    : draft.Connect(branch, pin, steps[0], "Execute");
        for (usize index = 1; index < steps.Size() && done; ++index) {
            done = draft.Connect(steps[index - 1], "Then", steps[index], "Execute");
        }

        return done;
    };
    uint32 previous = ExchangeRigNone;
    for (usize index = 0; index + 1 < variants_.Size(); ++index) {
        const auto branch = assembly_.Add(ControlRigBranchNodeKey);
        const auto port = branch ? draft.Port(branch.Value(), "Condition")
                                 : Result<ExchangeRigPort>::Failure(branch.Error());
        auto done = port ? assembly_.PlaceExpression(variants_[index].condition, port.Value())
                         : Result<void>::Failure(port.Error());
        done = done ? connect(branch.Value(), "True", variants_[index].steps.View()) : Move(done);
        if (previous == ExchangeRigNone) {
            done = done ? assembly_.Enter(branch.Value()) : Move(done);
            done = done ? assembly_.Exit(assembly_.FindExecutePin(true), ExchangeRigNone,
                                         branch.Value(), "Completed")
                        : Move(done);
        } else {
            done = done ? draft.Connect(previous, "False", branch.Value(), "Execute") : Move(done);
        }

        if (!done) {
            return done;
        }

        previous = branch.Value();
    }

    return connect(previous, "False", variants_[variants_.Size() - 1].steps.View());
}

} // namespace rocks::exchange_detail

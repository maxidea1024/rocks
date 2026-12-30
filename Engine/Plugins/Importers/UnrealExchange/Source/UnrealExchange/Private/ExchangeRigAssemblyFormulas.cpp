#include <ControlRigTools/ControlRigEnum.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <ControlRigTools/ControlRigPinTypeTable.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Core/Text/NumberText.h>
#include <Core/Text/StringBuilder.h>

#include "ExchangeJsonRead.h"
#include "ExchangeRigAssembly.h"
#include "ExchangeRigNodeTraits.h"

// 표의 식(ExchangeRigFormula.h)을 셈한다(Docs/Design/UnrealExchange 28.8절).
namespace rocks::exchange_detail {

namespace exchange_rig_assembly_formulas {

constexpr uint32 MaxDepth = 64;
constexpr StringView NoSuchPin = "it does not have the pins of its type";
constexpr StringView NoSuchValue = "its setting has a value that Rocks does not have";
constexpr StringView LinkedValue =
    "a setting that Rocks cannot read from a connection is connected";
constexpr StringView NoSuchType = "Rocks rigs have no value of the type of its pins";

constexpr ExchangeRigTypeRef BoolType{"bool", {}, false};
constexpr ExchangeRigTypeRef IntType{"int32", {}, false};
constexpr ExchangeRigTypeRef DoubleType{"double", {}, false};
constexpr ExchangeRigTypeRef NameType{"FName", {}, false};
constexpr ExchangeRigTypeRef Vector2DType{"FVector2D", "/Script/CoreUObject.Vector2D", false};
constexpr ExchangeRigTypeRef VectorType{"FVector", "/Script/CoreUObject.Vector", false};
constexpr ExchangeRigTypeRef RotatorType{"FRotator", "/Script/CoreUObject.Rotator", false};
constexpr ExchangeRigTypeRef QuatType{"FQuat", "/Script/CoreUObject.Quat", false};
constexpr ExchangeRigTypeRef TransformType{"FTransform", "/Script/CoreUObject.Transform", false};
constexpr ExchangeRigTypeRef ColorType{"FLinearColor", "/Script/CoreUObject.LinearColor", false};
constexpr ExchangeRigTypeRef ElementType{"FRigElementKey", "/Script/ControlRig.RigElementKey",
                                         false};
constexpr ExchangeRigTypeRef KindType{"ERigElementType", "/Script/ControlRig.ERigElementType",
                                      false};
constexpr ExchangeRigTypeRef PoseType{"FRigPose", "/Script/ControlRig.RigPose", false};

// UE의 이름과 Rocks의 이름이다.
struct NamePair {
    StringView from;
    StringView to;
};

// 여러 노드가 함께 쓰는 열거형의 대응이다.
struct NameMap {
    StringView function;
    NamePair pairs[8];
};

constexpr NameMap NameMaps[] = {
    {"axis", {{"None", "X"}, {"X", "X"}, {"Y", "Y"}, {"Z", "Z"}}},
    {"filter",
     {{"All", "All"},
      {"Bone", "Bone"},
      {"Null", "Pivot"},
      {"Control", "Control"},
      {"Curve", "Curve"},
      {"Socket", "Socket"}}},
};

struct KindName {
    StringView function;
    StringView json;
};

// 이름을 요소로 바꾸는 함수다.
constexpr KindName Kinds[] = {
    {"bone", "\"Bone\""},   {"pivot", "\"Null\""},    {"control", "\"Control\""},
    {"curve", "\"Curve\""}, {"socket", "\"Socket\""},
};

// 요소가 따르는 부모를 바꾸는 UE 노드다.
constexpr StringView ParentChangers[] = {
    "RigUnit_SwitchParent", "RigUnit_HierarchySetParentWeights", "RigUnit_SetDefaultParent"};

// 스플라인을 만드는 UE 노드다.
constexpr StringView SplineMakers[] = {"RigUnit_ControlRigSplineFromPoints",
                                       "RigUnit_ControlRigSplineFromTransforms"};

// 스플라인의 설정과 UE의 기본값이다.
constexpr NamePair SplineSettings[] = {
    {"SplineMode", "\"Hermite\""}, {"bClosed", "false"}, {"SamplesPerSegment", "16"},
    {"Compression", "0.0"},        {"Stretch", "0.0"},
};

StringView FindKind(StringView function) noexcept {
    for (const KindName& kind : Kinds) {
        if (kind.function == function) {
            return kind.json;
        }
    }

    return StringView();
}

// 앞의 step을 떼어 낸다.
StringView TakeStep(StringView& path) noexcept {
    StringView step = path;
    StringView after;
    if (!path.Split(".", step, after)) {
        step = path;
        after = StringView();
    }

    path = after;
    return step;
}

bool IsNumber(StringView step) noexcept {
    for (const char letter : step) {
        if (letter < '0' || letter > '9') {
            return false;
        }
    }

    return !step.IsEmpty();
}

bool IsNoName(JsonValue value) noexcept {
    StringView text;
    const JsonValue name = value.IsObject() ? DumpedMember(value, "Name") : value;
    return !ReadString(name, text) || text.IsEmpty() || text == "None";
}

// 덤프한 변환 value가 항등인지다. 적히지 않은 칸은 항등으로 본다. wanted는 수가 가져야 할 값이다.
bool IsIdentity(JsonValue value, double wanted) noexcept {
    if (value.IsNumber()) {
        const auto number = value.TryGetDouble();
        return number && number.Value() == wanted;
    }

    bool isSame = !value.IsValid() || value.IsNull() || value.IsObject();
    for (usize index = 0; value.IsObject() && index < value.Size(); ++index) {
        const StringView key = value.KeyAt(index);
        const bool isOne = key == "W" || key.StartsWith("Scale");
        isSame = isSame && IsIdentity(value.ValueAt(index), isOne ? 1.0 : wanted);
    }

    return isSame;
}

// 자리 outer의 안쪽인지다.
bool IsInside(StringView inner, StringView outer) noexcept {
    return outer.IsEmpty() ? !inner.IsEmpty()
                           : inner.ByteCount() > outer.ByteCount() && inner.StartsWith(outer) &&
                                 inner.SliceBytes(outer.ByteCount(), 1) == ".";
}

Result<uint32> Failed(ErrorCode error) noexcept {
    return Result<uint32>::Failure(error);
}

} // namespace exchange_rig_assembly_formulas

// --- 자리와 상수 ---

bool ExchangeRigAssembly::IsSameValue(JsonValue value, StringView text) noexcept {
    if (text == "Identity" && !value.IsString()) {
        return exchange_rig_assembly_formulas::IsIdentity(value, 0.0);
    }

    StringView name;
    bool flag = false;
    if (ReadString(value, name)) {
        return name == text;
    }

    if (ReadBool(value, flag)) {
        return text == (flag ? StringView("true") : StringView("false"));
    }

    const auto number =
        value.IsNumber() ? value.TryGetDouble() : Result<double>::Failure(ErrorCode::NotFound);
    const auto wanted = TryParseDouble(text);
    return number && wanted && number.Value() == wanted.Value();
}

Result<JsonValue> ExchangeRigAssembly::Literal(StringView text) noexcept {
    auto document = UniquePtr<JsonDocument>::TryMake(allocator_, allocator_);
    if (!document) {
        return Result<JsonValue>::Failure(document.Error());
    }

    if (const JsonError error = document.Value()->Parse(text); !error.Succeeded()) {
        return Result<JsonValue>::Failure(ErrorCode::InvalidArgument);
    }

    const JsonValue root = document.Value()->Root();
    auto kept = literals_.TryPushBack(Move(document.Value()));
    return kept ? Result<JsonValue>::Success(JsonValue(root))
                : Result<JsonValue>::Failure(kept.Error());
}

bool ExchangeRigAssembly::FindLiteralType(JsonValue json, ExchangeRigTypeRef& out) noexcept {
    using namespace exchange_rig_assembly_formulas;

    if (json.IsBool() || json.IsString() || json.IsNumber()) {
        out = json.IsBool()
                  ? BoolType
                  : (json.IsString() ? NameType
                                     : (json.RawNumber().Contains(".") ? DoubleType : IntType));
        return true;
    }

    const struct {
        StringView member;
        ExchangeRigTypeRef type;
    } known[] = {
        {"Translation", TransformType},
        {"Pitch", RotatorType},
        {"W", QuatType},
        {"R", ColorType},
        {"Type", ElementType},
        {"Z", VectorType},
        {"X", Vector2DType},
    };
    for (const auto& item : known) {
        if (Member(json, item.member).IsValid()) {
            out = item.type;
            return true;
        }
    }

    return false;
}

bool ExchangeRigAssembly::FindTypeOf(nodegraph::PinTypeId type, ExchangeRigTypeRef& out) noexcept {
    using namespace exchange_rig_assembly_formulas;

    if (!IsRigValuePinType(type)) {
        return false;
    }

    switch (RigPinValueType(type)) {
    case RigValueType::Bool:
        out = BoolType;
        break;
    case RigValueType::Int:
    case RigValueType::Enum:
        out = IntType;
        break;
    case RigValueType::Float:
        out = DoubleType;
        break;
    case RigValueType::Name:
        out = NameType;
        break;
    case RigValueType::Vec2:
        out = Vector2DType;
        break;
    case RigValueType::Vec3:
        out = VectorType;
        break;
    case RigValueType::Rotator:
        out = RotatorType;
        break;
    case RigValueType::Quaternion:
        out = QuatType;
        break;
    case RigValueType::Transform:
        out = TransformType;
        break;
    case RigValueType::Color:
        out = ColorType;
        break;
    case RigValueType::Element:
        out = ElementType;
        break;
    case RigValueType::PoseItem:
        // 자세는 배열만 UE의 값이다.
        out = PoseType;
        return IsRigArrayPinType(type);
    }

    out.isArray = IsRigArrayPinType(type);
    return true;
}

Result<uint32> ExchangeRigAssembly::SplitPlace(const ExchangeRigReading& reading, StringView path,
                                               StringBuilderBase& inner) const noexcept {
    StringView rest = path;
    const StringView name = exchange_rig_assembly_formulas::TakeStep(rest);
    const ExchangeRigSourcePin* const pin = source_.FindPin(source_.Nodes()[reading.node], name);
    auto written = Result<void>::Success();
    if (reading.each == name) {
        written = inner.TryAppendFormat("{}", reading.item);
        written = written && !rest.IsEmpty() ? inner.TryAppend(".") : Move(written);
    }

    written = written ? inner.TryAppend(rest) : Move(written);
    if (!written) {
        return Result<uint32>::Failure(written.Error());
    }

    return Result<uint32>::Success(pin != nullptr ? static_cast<uint32>(pin - source_.Pins().Data())
                                                  : static_cast<uint32>(ExchangeRigNone));
}

bool ExchangeRigAssembly::FindType(uint32 pin, StringView inner,
                                   ExchangeRigTypeRef& out) const noexcept {
    using namespace exchange_rig_assembly_formulas;

    if (!ExchangeRigTypeRef::Read(source_.Pins()[pin].json, out)) {
        return false;
    }

    while (!inner.IsEmpty()) {
        const StringView step = TakeStep(inner);
        if (out.isArray && IsNumber(step)) {
            out = out.As(false);
            continue;
        }

        ExchangeRigField field;
        usize index = 0;
        while (types_.FieldAt(out, index, field) && field.name != step) {
            ++index;
        }

        if (!types_.FieldAt(out, index, field)) {
            return false;
        }

        out = field.type;
    }

    return true;
}

Result<bool> ExchangeRigAssembly::FindConstant(uint32 pin, StringView inner,
                                               JsonValue& out) const noexcept {
    using namespace exchange_rig_assembly_formulas;

    StringBuilder<96> path(allocator_);
    if (auto written = path.TryAppend(inner); !written) {
        return Result<bool>::Failure(written.Error());
    }

    for (uint32 step = 0; step < MaxDepth; ++step) {
        ExchangeRigTypeRef type;
        if (!Walk(pin, path.View(), type, out)) {
            return Result<bool>::Success(false);
        }

        const ExchangeRigSourceLink* outer = nullptr;
        bool isPartLinked = false;
        for (const uint32 link : source_.LinksInto(pin)) {
            const ExchangeRigSourceLink& item = source_.Link(link);
            if (item.to.path == path.View() || IsInside(path.View(), item.to.path)) {
                outer = &item;
                break;
            }

            isPartLinked = isPartLinked || IsInside(item.to.path, path.View());
        }

        if (outer == nullptr) {
            return Result<bool>::Success(!isPartLinked);
        }

        // 값을 지나 보내거나 베끼는 노드의 입력으로 거슬러 간다.
        bool isCast = false;
        const uint32 giver = FindAlias(outer->from.pin, outer->from.node, isCast);
        if (giver == ExchangeRigNone || isCast) {
            return Result<bool>::Success(false);
        }

        const StringView whole = path.View();
        const usize skipped =
            outer->to.path.IsEmpty() || outer->to.path.ByteCount() == whole.ByteCount()
                ? outer->to.path.ByteCount()
                : outer->to.path.ByteCount() + 1;
        const StringView rest = whole.SliceBytes(skipped, whole.ByteCount() - skipped);
        StringBuilder<96> next(allocator_);
        auto written = next.TryAppend(outer->from.path);
        if (written && !rest.IsEmpty()) {
            written = outer->from.path.IsEmpty() ? next.TryAppend(rest)
                                                 : next.TryAppendFormat(".{}", rest);
        }

        path.Clear();
        written = written ? path.TryAppend(next.View()) : Move(written);
        if (!written) {
            return Result<bool>::Failure(written.Error());
        }

        pin = giver;
    }

    return Result<bool>::Success(false);
}

// --- 함수 ---

Result<JsonValue> ExchangeRigAssembly::Fold(const ExchangeRigFormula& formula,
                                            JsonValue value) noexcept {
    using namespace exchange_rig_assembly_formulas;

    const StringView function = formula.text;
    const auto flag = [&](bool isTrue) noexcept {
        return Literal(isTrue ? StringView("true") : StringView("false"));
    };
    if (function == "not") {
        return flag(!IsSameValue(value, "true"));
    }

    if (function == "isNone") {
        return flag(IsNoName(value));
    }

    if (function == "isEmpty") {
        return flag(!value.IsArray() || value.Size() == 0);
    }

    if (function == "isIdentity") {
        return flag(IsIdentity(value, 0.0));
    }

    if (function == "hasKeys") {
        const JsonValue keys = DumpedMember(DumpedMember(value, "EditorCurveData"), "Keys");
        return flag(keys.IsArray() && keys.Size() != 0);
    }

    if (function == "hasCurveAsset") {
        return flag(!IsNoName(DumpedMember(value, "ExternalCurve")));
    }

    const uint32 names = formula.first != ExchangeRigNoFormula ? formulas_[formula.first].next
                                                               : ExchangeRigNoFormula;
    if (function == "is") {
        bool isFound = false;
        for (uint32 name = names; name != ExchangeRigNoFormula; name = formulas_[name].next) {
            isFound = isFound || IsSameValue(value, formulas_[name].text);
        }

        return flag(isFound);
    }

    StringBuilder<64> text(allocator_);
    const auto quote = [&](StringView name) noexcept {
        const auto written = text.TryAppendFormat("\"{}\"", name);
        return written ? Literal(text.View()) : Result<JsonValue>::Failure(written.Error());
    };
    if (function == "enum") {
        for (uint32 name = names; name != ExchangeRigNoFormula; name = formulas_[name].next) {
            const ExchangeRigFormula& item = formulas_[name];
            if (IsSameValue(value, item.name.IsEmpty() ? item.text : item.name)) {
                return item.kind == ExchangeRigFormulaKind::Literal ? Literal(item.text)
                                                                    : quote(item.text);
            }
        }

        return Result<JsonValue>::Success(JsonValue());
    }

    for (const NameMap& map : NameMaps) {
        if (map.function != function) {
            continue;
        }

        for (const NamePair& pair : map.pairs) {
            if (!pair.from.IsEmpty() && IsSameValue(value, pair.from)) {
                return quote(pair.to);
            }
        }

        return Result<JsonValue>::Success(JsonValue());
    }

    return Result<JsonValue>::Failure(ErrorCode::InvalidArgument);
}

Result<JsonValue> ExchangeRigAssembly::FindSplineSetting(StringView pin) noexcept {
    using namespace exchange_rig_assembly_formulas;

    const NamePair* setting = nullptr;
    for (const NamePair& known : SplineSettings) {
        setting = known.from == pin ? &known : setting;
    }

    if (setting == nullptr) {
        return Result<JsonValue>::Failure(ErrorCode::InvalidArgument);
    }

    JsonValue found;
    for (const ExchangeRigSourceNode& node : source_.Nodes()) {
        const StringView type = ExchangeRigTypeName(node);
        const ExchangeRigSourcePin* const place = type == SplineMakers[0] || type == SplineMakers[1]
                                                      ? source_.FindPin(node, pin)
                                                      : nullptr;
        if (place == nullptr) {
            continue;
        }

        JsonValue value;
        const auto isConstant =
            FindConstant(static_cast<uint32>(place - source_.Pins().Data()), StringView(), value);
        if (!isConstant) {
            return Result<JsonValue>::Failure(isConstant.Error());
        }

        // 상수는 글, 수, bool 가운데 하나이고 적은 글이 같으면 같은 값이다.
        StringBuilder<32> text(allocator_);
        JsonWriter writer(text);
        const bool isWritten =
            isConstant.Value() && value.IsValid() && writer.Value(value) && writer.Finish();
        StringBuilder<32> known(allocator_);
        JsonWriter knownWriter(known);
        const bool isSame =
            isWritten && (!found.IsValid() || (knownWriter.Value(found) && knownWriter.Finish() &&
                                               known.View() == text.View()));
        if (!isSame) {
            return Literal("\"Unknown\"");
        }

        found = value;
    }

    return found.IsValid() ? Result<JsonValue>::Success(JsonValue(found)) : Literal(setting->to);
}

Result<bool> ExchangeRigAssembly::AskAsset(StringView function, JsonValue value,
                                           JsonValue& out) noexcept {
    using namespace exchange_rig_assembly_formulas;

    auto answer = Result<JsonValue>::Success(JsonValue());
    if (function == "changesParents") {
        answer =
            Literal(source_.HasNode(ParentChangers) ? StringView("true") : StringView("false"));
    } else if (function == "made") {
        StringView pin;
        answer = ReadString(value, pin) ? FindSplineSetting(pin)
                                        : Result<JsonValue>::Failure(ErrorCode::InvalidArgument);
    } else if (function == "isLimited") {
        StringView name;
        const auto isLimited =
            ReadString(value, name) ? controls_.IsLimited(name) : Result<bool>::Success(false);
        answer = isLimited ? Literal(isLimited.Value() ? StringView("true") : StringView("false"))
                           : Result<JsonValue>::Failure(isLimited.Error());
    } else if (function == "controlType") {
        StringView name;
        const auto type = ReadString(value, name)
                              ? controls_.TypeOf(name)
                              : Result<StringView>::Success(StringView("Unknown"));
        StringBuilder<32> text(allocator_);
        const auto written = type ? text.TryAppendFormat("\"{}\"", type.Value())
                                  : Result<void>::Failure(type.Error());
        answer = written ? Literal(text.View()) : Result<JsonValue>::Failure(written.Error());
    } else {
        return Result<bool>::Success(false);
    }

    out = answer ? answer.Value() : JsonValue();
    return answer ? Result<bool>::Success(true) : Result<bool>::Failure(answer.Error());
}

Result<uint32> ExchangeRigAssembly::AddValueNode(StringView key, Span<const NodeInput> inputs,
                                                 StringView output,
                                                 const ExchangeRigTypeRef& type) noexcept {
    using namespace exchange_rig_assembly_formulas;

    const auto node = draft_.Add(key);
    if (!node) {
        return Failed(node.Error());
    }

    for (const NodeInput& input : inputs) {
        const auto port = draft_.Port(node.Value(), input.pin);
        const auto placed = port ? expressions_.Place(input.value, port.Value())
                                 : Result<bool>::Failure(port.Error());
        if (!placed) {
            return Failed(placed.Error());
        }

        if (!placed.Value()) {
            return expressions_.Lost(type, expressions_.LostReason());
        }
    }

    return expressions_.Output(node.Value(), output, type);
}

Result<uint32> ExchangeRigAssembly::ApplyConstant(const ExchangeRigFormula& formula,
                                                  JsonValue value,
                                                  nodegraph::PinTypeId target) noexcept {
    using namespace exchange_rig_assembly_formulas;

    const auto folded = Fold(formula, value);
    if (!folded) {
        return Failed(folded.Error());
    }

    return folded.Value().IsValid() ? MakeLiteral(folded.Value(), ExchangeRigTypeRef(), target)
                                    : expressions_.Lost(IntType, NoSuchValue);
}

Result<uint32> ExchangeRigAssembly::MapLinkedEnumerator(const ExchangeRigFormula& formula,
                                                        uint32 value,
                                                        nodegraph::PinTypeId target) noexcept {
    using namespace exchange_rig_assembly_formulas;

    // 열거자의 값마다 바꾼 값을 늘어놓는다. 대응이 없는 것은 첫 값이고 노드에 경고를 남긴다. 다만
    // UE가 열거형의 끝에 붙이는 개수(_MAX)는 값이 아니다.
    const JsonValue known = types_.EnumValues(expressions_[value].type);
    Array<double> numbers(allocator_);
    for (usize index = 0; index < known.Size(); ++index) {
        int32 number = 0;
        const auto mapped = Fold(formula, Member(known.At(index), "name"));
        if (!mapped) {
            return Failed(mapped.Error());
        }

        if (!mapped.Value().IsValid()) {
            const JsonValue name = Member(known.At(index), "name");
            if (!name.IsString() || !name.GetString().EndsWith("_MAX")) {
                expressions_.MarkInexact();
            }

            continue;
        }

        auto literal = MakeLiteral(mapped.Value(), IntType, target);
        if (!literal) {
            return literal;
        }

        const auto exact = expressions_[literal.Value()].json.IsNumber()
                               ? expressions_[literal.Value()].json.TryGetDouble()
                               : Result<double>::Failure(ErrorCode::InvalidArgument);
        if (!exact || !ReadInt32(Member(known.At(index), "value"), number) || number < 0 ||
            number >= static_cast<int32>(ExchangeRigExpressions::MaxListPins)) {
            return expressions_.Lost(IntType, LinkedValue);
        }

        while (numbers.Size() <= static_cast<usize>(number)) {
            if (auto kept = numbers.TryPushBack(0.0); !kept) {
                return Failed(kept.Error());
            }
        }

        numbers[static_cast<usize>(number)] = exact.Value();
    }

    return numbers.IsEmpty() ? expressions_.Lost(IntType, LinkedValue)
                             : expressions_.Mapped(value, target, numbers.View());
}

Result<uint32> ExchangeRigAssembly::ApplyFunction(const ExchangeRigFormula& formula, uint32 value,
                                                  nodegraph::PinTypeId target) noexcept {
    using namespace exchange_rig_assembly_formulas;

    const ExchangeRigTypeRef type = expressions_[value].type;
    if (formula.text == "not") {
        return AddValueNode("Rig.Logic.Not", {{"Value", value}}, "Result", BoolType);
    }

    if (formula.text == "isEmpty") {
        return AddValueNode("Rig.Array.IsEmpty", {{"Values", value}}, "Result", BoolType);
    }

    // 이어진 벡터는 0이 아니라고 본다.
    if (formula.text == "isIdentity") {
        const auto no = Literal("false");
        return no ? expressions_.Constant(no.Value(), BoolType) : Failed(no.Error());
    }

    if (formula.text == "isNone") {
        const auto name = type.object == ElementType.object
                              ? expressions_.Descend(value, "Name")
                              : Result<uint32>::Success(uint32(value));
        if (!name) {
            return Failed(name.Error());
        }

        if (expressions_[name.Value()].kind == ExchangeRigExpressionKind::Constant) {
            const auto folded = Fold(formula, expressions_[name.Value()].json);
            return folded ? expressions_.Constant(folded.Value(), BoolType)
                          : Failed(folded.Error());
        }

        return AddValueNode("Rig.Name.IsEmpty", {{"Name", name.Value()}}, "Result", BoolType);
    }

    if (formula.text != "is") {
        return MapLinkedEnumerator(formula, value, target);
    }

    // 값이 이름들 가운데 하나인지 차례로 견준다.
    const JsonValue known = types_.EnumValues(type);
    uint32 joined = ExchangeRigNone;
    const uint32 first =
        formula.first != ExchangeRigNoFormula ? formulas_[formula.first].next : formula.first;
    for (uint32 name = first; name != ExchangeRigNoFormula; name = formulas_[name].next) {
        JsonValue wanted;
        for (usize index = 0; index < known.Size(); ++index) {
            StringView text;
            if (ReadString(Member(known.At(index), "name"), text) && text == formulas_[name].text) {
                wanted = Member(known.At(index), "value");
            }
        }

        if (!wanted.IsValid()) {
            const auto literal = Literal(formulas_[name].text);
            if (!literal) {
                return literal.Error() == ErrorCode::InvalidArgument
                           ? expressions_.Lost(BoolType, LinkedValue)
                           : Failed(literal.Error());
            }

            wanted = literal.Value();
        }

        const auto node = draft_.Add("Rig.Logic.Equal");
        const auto left =
            node ? draft_.Port(node.Value(), "A") : Result<ExchangeRigPort>::Failure(node.Error());
        const auto right =
            left ? draft_.Port(node.Value(), "B") : Result<ExchangeRigPort>::Failure(left.Error());
        const auto constant =
            right ? expressions_.Constant(wanted, wanted.IsBool() ? BoolType : IntType)
                  : Failed(right.Error());
        const auto placed = constant ? expressions_.Place(value, left.Value())
                                     : Result<bool>::Failure(constant.Error());
        const auto compared = placed ? expressions_.Place(constant.Value(), right.Value())
                                     : Result<bool>::Failure(placed.Error());
        auto made = compared ? expressions_.Output(node.Value(), "Result", BoolType)
                             : Failed(compared.Error());
        if (made && joined != ExchangeRigNone) {
            const auto join = draft_.Add("Rig.Logic.Or");
            const auto a = join ? draft_.Port(join.Value(), "A")
                                : Result<ExchangeRigPort>::Failure(join.Error());
            const auto b =
                a ? draft_.Port(join.Value(), "B") : Result<ExchangeRigPort>::Failure(a.Error());
            const auto one =
                b ? expressions_.Place(joined, a.Value()) : Result<bool>::Failure(b.Error());
            const auto other = one ? expressions_.Place(made.Value(), b.Value())
                                   : Result<bool>::Failure(one.Error());
            made = other ? expressions_.Output(join.Value(), "Result", BoolType)
                         : Failed(other.Error());
        }

        if (!made) {
            return made;
        }

        joined = made.Value();
    }

    return joined != ExchangeRigNone ? Result<uint32>::Success(uint32(joined))
                                     : expressions_.Lost(BoolType, LinkedValue);
}

template <typename Apply>
Result<uint32> ExchangeRigAssembly::MapItems(uint32 value, const ExchangeRigTypeRef& type,
                                             const Apply& apply) noexcept {
    using namespace exchange_rig_assembly_formulas;

    const ExchangeRigExpression list = expressions_[value];
    usize count = 0;
    switch (list.kind) {
    case ExchangeRigExpressionKind::Constant:
        count = list.json.IsArray() ? list.json.Size() : 0;
        break;
    case ExchangeRigExpressionKind::List:
        count = list.count;
        break;
    case ExchangeRigExpressionKind::Lost:
        return expressions_.Lost(type.As(true), list.reason);
    case ExchangeRigExpressionKind::Output:
    case ExchangeRigExpressionKind::Fields:
        return expressions_.Lost(type.As(true), LinkedValue);
    }

    Array<uint32> items(allocator_);
    for (uint32 index = 0; index < count; ++index) {
        const auto item = expressions_.Item(value, index);
        const auto made = item ? apply(item.Value()) : Failed(item.Error());
        const auto kept =
            made ? items.TryPushBack(made.Value()) : Result<void>::Failure(made.Error());
        if (!kept) {
            return Failed(kept.Error());
        }
    }

    return items.IsEmpty() ? expressions_.Constant(JsonValue(), type.As(true))
                           : expressions_.List(type.As(true), items.View());
}

Result<uint32> ExchangeRigAssembly::MakeElement(StringView kind, uint32 name) noexcept {
    using namespace exchange_rig_assembly_formulas;

    if (expressions_[name].type.isArray) {
        return MapItems(name, ElementType,
                        [&](uint32 item) noexcept { return MakeElement(kind, item); });
    }

    const auto literal = Literal(kind);
    const auto kindPart =
        literal ? expressions_.Constant(literal.Value(), KindType) : Failed(literal.Error());
    if (!kindPart) {
        return Failed(kindPart.Error());
    }

    const uint32 parts[] = {kindPart.Value(), name};
    return expressions_.Fields(ElementType, parts);
}

Result<uint32> ExchangeRigAssembly::MakeLiteral(JsonValue json, const ExchangeRigTypeRef& type,
                                                nodegraph::PinTypeId target) noexcept {
    using namespace exchange_rig_assembly_formulas;

    StringView name;
    const ControlRigEnum* const known =
        IsRigEnumPinType(target) ? draft_.Catalog().PinTypes().Enum(target) : nullptr;
    if (known != nullptr && ReadString(json, name)) {
        for (usize index = 0; index < known->entries.Size(); ++index) {
            // 열거자마다 코드의 이름과 화면의 이름이 번갈아 있다.
            if (known->texts[index * 2].View() != name) {
                continue;
            }

            StringBuilder<16> number(allocator_);
            const auto written = number.TryAppendFormat("{}", known->entries[index].value);
            const auto value =
                written ? Literal(number.View()) : Result<JsonValue>::Failure(written.Error());
            return value ? expressions_.Constant(value.Value(), IntType) : Failed(value.Error());
        }

        return Failed(ErrorCode::InvalidArgument);
    }

    ExchangeRigTypeRef found = type;
    return !type.type.IsEmpty() || FindLiteralType(json, found)
               ? expressions_.Constant(json, found)
               : Failed(ErrorCode::InvalidArgument);
}

// --- 식 ---

Result<uint32> ExchangeRigAssembly::ReadPick(const ExchangeRigReading& reading,
                                             const ExchangeRigTypeRef& type,
                                             nodegraph::PinTypeId target) noexcept {
    using namespace exchange_rig_assembly_formulas;

    ExchangeRigReading parts[3] = {reading, reading, reading};
    uint32 next = formulas_[reading.formula].first;
    for (ExchangeRigReading& part : parts) {
        if (next == ExchangeRigNoFormula) {
            return Failed(ErrorCode::InvalidArgument);
        }

        part.formula = next;
        next = formulas_[next].next;
    }

    const auto condition = ReadFormula(parts[0], BoolType, nodegraph::UnresolvedPinType);
    if (!condition) {
        return Failed(condition.Error());
    }

    const ExchangeRigExpression flag = expressions_[condition.Value()];
    if (flag.kind == ExchangeRigExpressionKind::Lost) {
        return expressions_.Lost(type, flag.reason);
    }

    if (flag.kind == ExchangeRigExpressionKind::Constant) {
        return ReadFormula(parts[IsSameValue(flag.json, "true") ? 1 : 2], type, target);
    }

    // 리터럴의 타입은 다른 쪽을 따른다.
    const bool isLiteral = formulas_[parts[1].formula].kind == ExchangeRigFormulaKind::Literal;
    const auto first = ReadFormula(parts[isLiteral ? 2 : 1], type, target);
    if (!first) {
        return Failed(first.Error());
    }

    const ExchangeRigTypeRef found = expressions_[first.Value()].type;
    const auto second = ReadFormula(parts[isLiteral ? 1 : 2], found, target);
    if (!second) {
        return Failed(second.Error());
    }

    return AddValueNode("Rig.If",
                        {{"Condition", condition.Value()},
                         {"True", isLiteral ? second.Value() : first.Value()},
                         {"False", isLiteral ? first.Value() : second.Value()}},
                        "Result", found);
}

Result<uint32> ExchangeRigAssembly::ReadChannel(const ExchangeRigReading& reading) noexcept {
    using namespace exchange_rig_assembly_formulas;

    ExchangeRigReading part = reading;
    uint32 parts[2] = {};
    part.formula = formulas_[reading.formula].first;
    for (uint32& value : parts) {
        const auto read = part.formula != ExchangeRigNoFormula
                              ? ReadFormula(part, NameType, nodegraph::UnresolvedPinType)
                              : Failed(ErrorCode::InvalidArgument);
        if (!read) {
            return Failed(read.Error());
        }

        value = read.Value();
        part.formula = formulas_[part.formula].next;
    }

    StringView control;
    StringView channel;
    if (expressions_[parts[0]].kind == ExchangeRigExpressionKind::Constant &&
        expressions_[parts[1]].kind == ExchangeRigExpressionKind::Constant &&
        ReadString(expressions_[parts[0]].json, control) &&
        ReadString(expressions_[parts[1]].json, channel)) {
        const auto found = controls_.FindChannel(control, channel);
        if (!found) {
            return Failed(found.Error());
        }

        if (!found.Value().IsNone()) {
            auto lease = draft_.Catalog().Names().Acquire(found.Value());
            StringBuilder<64> text(allocator_);
            const auto written = lease ? text.TryAppendFormat("\"{}\"", lease.Value().View())
                                       : Result<void>::Failure(lease.Error());
            const auto name =
                written ? Literal(text.View()) : Result<JsonValue>::Failure(written.Error());
            const auto value =
                name ? expressions_.Constant(name.Value(), NameType) : Failed(name.Error());
            return value ? MakeElement(FindKind("control"), value.Value()) : Failed(value.Error());
        }
    }

    const auto owner = MakeElement(FindKind("control"), parts[0]);
    return owner ? AddValueNode("Rig.FindChannel",
                                {{"Control", owner.Value()}, {"Channel", parts[1]}}, "Item",
                                ElementType)
                 : Failed(owner.Error());
}

Result<uint32> ExchangeRigAssembly::ReadFunction(const ExchangeRigReading& reading,
                                                 const ExchangeRigTypeRef& type,
                                                 nodegraph::PinTypeId target) noexcept {
    using namespace exchange_rig_assembly_formulas;

    // 읽는 동안 formulas_가 늘지 않는다.
    const ExchangeRigFormula formula = formulas_[reading.formula];
    if (formula.text == "pick") {
        return ReadPick(reading, type, target);
    }

    if (formula.text == "channel") {
        return ReadChannel(reading);
    }

    if (formula.first == ExchangeRigNoFormula) {
        return Failed(ErrorCode::InvalidArgument);
    }

    ExchangeRigReading argument = reading;
    argument.formula = formula.first;
    const auto value = ReadFormula(argument, ExchangeRigTypeRef(), nodegraph::UnresolvedPinType);
    if (!value) {
        return Failed(value.Error());
    }

    const ExchangeRigExpression item = expressions_[value.Value()];
    if (const StringView kind = FindKind(formula.text); !kind.IsEmpty()) {
        return MakeElement(kind, value.Value());
    }

    if (item.kind == ExchangeRigExpressionKind::Lost) {
        return expressions_.Lost(IntType, item.reason);
    }

    const bool isConstant = item.kind == ExchangeRigExpressionKind::Constant;
    JsonValue answer;
    const auto isAnswered = AskAsset(formula.text, isConstant ? item.json : JsonValue(), answer);
    if (!isAnswered) {
        return Failed(isAnswered.Error());
    }

    if (isAnswered.Value()) {
        return MakeLiteral(answer, ExchangeRigTypeRef(), target);
    }

    // 배열이면 열거자마다 바꾼다.
    if (item.type.isArray && formula.text == "enum") {
        const nodegraph::PinTypeId single = RigPinTypeAs(target, false);
        return MapItems(value.Value(), IntType, [&](uint32 each) noexcept {
            const ExchangeRigExpression name = expressions_[each];
            return name.kind == ExchangeRigExpressionKind::Constant
                       ? ApplyConstant(formula, name.json, single)
                       : expressions_.Lost(IntType, LinkedValue);
        });
    }

    return isConstant ? ApplyConstant(formula, item.json, target)
                      : ApplyFunction(formula, value.Value(), target);
}

Result<uint32> ExchangeRigAssembly::ReadFormula(const ExchangeRigReading& reading,
                                                const ExchangeRigTypeRef& type,
                                                nodegraph::PinTypeId target) noexcept {
    using namespace exchange_rig_assembly_formulas;

    const ExchangeRigFormula formula = formulas_[reading.formula];
    switch (formula.kind) {
    case ExchangeRigFormulaKind::Literal: {
        const auto json = Literal(formula.text);
        return json ? MakeLiteral(json.Value(), type, target) : Failed(json.Error());
    }
    case ExchangeRigFormulaKind::Function:
        return ReadFunction(reading, type, target);
    case ExchangeRigFormulaKind::Path:
        break;
    case ExchangeRigFormulaKind::Node:
        return Failed(ErrorCode::InvalidArgument);
    }

    StringBuilder<64> inner(allocator_);
    auto pin = SplitPlace(reading, formula.text, inner);
    if (!pin) {
        return pin;
    }

    if (pin.Value() == ExchangeRigNone) {
        return expressions_.Lost(type, NoSuchPin);
    }

    const auto whole = ReadInput(pin.Value(), StringView(), 0);
    return whole ? expressions_.Descend(whole.Value(), inner.View()) : Failed(whole.Error());
}

// --- 출력 ---

Result<uint32> ExchangeRigAssembly::PlaceInNodes(const ExchangeRigReading& reading,
                                                 const ExchangeRigTypeRef& type) noexcept {
    using namespace exchange_rig_assembly_formulas;

    Array<ExchangeRigTypeRef> cells(allocator_);
    const auto isKnown = types_.CellTypes(type, cells);
    if (!isKnown || !isKnown.Value()) {
        return isKnown ? expressions_.Lost(type, NoSuchType) : Failed(isKnown.Error());
    }

    Array<uint32> values(allocator_);
    for (uint32 cell = 0; cell < cells.Size(); ++cell) {
        const auto port = expressions_.AddConstantNode(expressions_.PinTypeOf(cells[cell]));
        if (!port) {
            return Failed(port.Error());
        }

        Placement placement;
        placement.node = node_;
        placement.reading = reading;
        placement.cell = cell;
        placement.target = port.Value();
        auto done = placements_.TryPushBack(placement);
        const auto value = done ? expressions_.Output(port.Value().node, "Result", cells[cell])
                                : Failed(done.Error());
        done = value ? values.TryPushBack(value.Value()) : Result<void>::Failure(value.Error());
        if (!done) {
            return Failed(done.Error());
        }
    }

    return expressions_.Compose(type, values.View());
}

Result<uint32> ExchangeRigAssembly::Converted(uint32 value,
                                              const ExchangeRigTypeRef& type) noexcept {
    using namespace exchange_rig_assembly_formulas;

    ExchangeRigLeaf from = ExchangeRigLeaf::Float;
    ExchangeRigLeaf to = ExchangeRigLeaf::Float;
    JsonValue unused;
    const ExchangeRigExpression item = expressions_[value];
    if (item.kind == ExchangeRigExpressionKind::Lost || !types_.FindLeaf(item.type, from, unused) ||
        !types_.FindLeaf(type, to, unused) || (from == to && item.type.isArray == type.isArray)) {
        return Result<uint32>::Success(uint32(value));
    }

    // 다른 구조의 같은 값이다. 칸이 다르므로 이 타입의 값으로 만든다.
    const auto port = expressions_.AddConstantNode(expressions_.PinTypeOf(type));
    const auto placed =
        port ? expressions_.Place(value, port.Value()) : Result<bool>::Failure(port.Error());
    if (!placed) {
        return Failed(placed.Error());
    }

    return placed.Value() ? expressions_.Output(port.Value().node, "Result", type)
                          : expressions_.Lost(type, expressions_.LostReason());
}

Result<uint32> ExchangeRigAssembly::ComposeGiven(Span<const ExchangeRigGive> gives, StringView path,
                                                 const ExchangeRigTypeRef& type, bool isPlaced,
                                                 uint32 depth) noexcept {
    using namespace exchange_rig_assembly_formulas;

    bool hasInside = false;
    for (const ExchangeRigGive& give : gives) {
        hasInside = hasInside || IsInside(give.path, path);
        if (give.path != path) {
            continue;
        }

        if (give.expression != ExchangeRigNone) {
            return Converted(give.expression, type);
        }

        if (isPlaced) {
            return PlaceInNodes(give.reading, type);
        }

        auto value = ReadFormula(give.reading, type, nodegraph::UnresolvedPinType);
        return value ? Converted(value.Value(), type) : Move(value);
    }

    if (!hasInside || depth > MaxDepth) {
        return expressions_.Constant(JsonValue(), type);
    }

    Array<uint32> fields(allocator_);
    ExchangeRigField field;
    for (usize index = 0; types_.FieldAt(type, index, field); ++index) {
        StringBuilder<96> place(allocator_);
        auto kept = path.IsEmpty() ? place.TryAppend(field.name)
                                   : place.TryAppendFormat("{}.{}", path, field.name);
        const auto value = kept ? ComposeGiven(gives, place.View(), field.type, isPlaced, depth + 1)
                                : Failed(kept.Error());
        kept = value ? fields.TryPushBack(value.Value()) : Result<void>::Failure(value.Error());
        if (!kept) {
            return Failed(kept.Error());
        }
    }

    return expressions_.Fields(type, fields.View());
}

Result<uint32> ExchangeRigAssembly::ComposeGives(uint32 pin,
                                                 Span<const ExchangeRigGive> gives) noexcept {
    ExchangeRigTypeRef type;
    (void)ExchangeRigTypeRef::Read(source_.Pins()[pin].json, type);
    return ComposeGiven(gives, StringView(), type, true, 0);
}

Result<void> ExchangeRigAssembly::SetGives(uint32 pin, Span<const ExchangeRigGive> gives) noexcept {
    bool isReady = true;
    for (const ExchangeRigGive& give : gives) {
        isReady = isReady && give.expression != ExchangeRigNone;
    }

    if (isReady) {
        const auto value = ComposeGives(pin, gives);
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        outputs_[pin] = value.Value();
        return Result<void>::Success();
    }

    const GiveRange range{static_cast<uint32>(gives_.Size()), static_cast<uint32>(gives.Size())};
    const auto inserted = givenPins_.Insert(pin, range);
    return inserted ? gives_.TryAppend(gives) : Result<void>::Failure(inserted.Error());
}

Result<void> ExchangeRigAssembly::WriteBackGives(uint32 pin,
                                                 Span<const ExchangeRigGive> gives) noexcept {
    const auto value = ComposeGives(pin, gives);
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    outputs_[pin] = value.Value();
    return computed_.TryPushBack(Computed{node_, pin, value.Value()});
}

Result<uint32> ExchangeRigAssembly::ReadGiven(uint32 pin) noexcept {
    const uint32 node = source_.NodeOf(pin);
    const ExchangeRigOwner owner = draft_.Owner();
    const uint32 reader = reader_;
    reader_ = node;
    SetOwner(node);

    ExchangeRigTypeRef type;
    (void)ExchangeRigTypeRef::Read(source_.Pins()[pin].json, type);
    const GiveRange range = *givenPins_.Find(pin);
    auto value =
        ComposeGiven(gives_.View().Slice(range.first, range.count), StringView(), type, false, 0);
    value = value ? expressions_.Settle(value.Value()) : Move(value);
    reader_ = reader;
    draft_.SetOwner(owner);
    if (value && outputs_[pin] == ExchangeRigNone) {
        outputs_[pin] = value.Value();
    }

    return value;
}

Result<bool> ExchangeRigAssembly::HoldOutput(uint32 pin, Array<uint32>& out) noexcept {
    const StringView name = source_.Pins()[pin].name;
    Array<ExchangeRigTypeRef> cells(allocator_);
    auto isKnown = CellsOf(name, cells);
    if (!isKnown || !isKnown.Value()) {
        return isKnown;
    }

    Placement value;
    value.node = node_;
    value.pin = pin;
    value.expression = outputs_[pin];
    value.isGiven = true;
    Array<Name> names(allocator_);
    Array<uint32> getters(allocator_);
    for (const ExchangeRigTypeRef& cell : cells) {
        const auto hidden = AddHidden(name, cell);
        const auto getter =
            hidden ? ReadHidden(hidden.Value(), cell) : Result<uint32>::Failure(hidden.Error());
        auto kept =
            getter ? names.TryPushBack(hidden.Value()) : Result<void>::Failure(getter.Error());
        kept = kept ? getters.TryPushBack(getter.Value()) : Move(kept);
        if (!kept) {
            return Result<bool>::Failure(kept.Error());
        }
    }

    ExchangeRigTypeRef type;
    (void)ExchangeRigTypeRef::Read(source_.Pins()[pin].json, type);
    const auto set = SetVariables(value, names.View(), cells.View(), false, out);
    const auto read =
        set ? expressions_.Compose(type, getters.View()) : Result<uint32>::Failure(set.Error());
    if (!read) {
        return Result<bool>::Failure(read.Error());
    }

    outputs_[pin] = read.Value();
    return isKnown;
}

} // namespace rocks::exchange_detail

#include <ControlRig/RigNodeRegistry.h>
#include <ControlRig/RigPinCountProperties.generated.h>
#include <ControlRigTools/ControlRigCallFunctionProperties.generated.h>
#include <ControlRigTools/ControlRigFunctionPinKey.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <ControlRigTools/ControlRigVariableLink.generated.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyWriter.h>

#include "ExchangeJsonRead.h"
#include "ExchangeRigFunctions.h"
#include "ExchangeRigRules.h"

// 함수의 시작과 끝과 함수를 부르는 노드의 규칙이다(Docs/Design/UnrealExchange 27.11절).

namespace rocks::exchange_detail {

namespace exchange_rig_function_rules {

using Problem = ExchangeRigNodeProblem;

constexpr StringView WrongPins = "the pins of its function differ from its own";
constexpr StringView WrongVariable =
    "a variable of its function is bound to a variable that does not match";

constexpr StringView SharedInput = "a variable is given to its function both as a value and as a "
                                   "variable; if the function changes "
                                   "the variable, the value changes in Unreal but not in Rocks";

Result<void> Failed(ErrorCode error) noexcept {
    return Result<void>::Failure(error);
}

// 핀 하나를 펼친 칸이다.
struct PinCells {
    explicit PinCells(Allocator& allocator) noexcept : cells(allocator), types(allocator) {
    }

    // 거짓이면 Rocks에 없는 타입이다.
    Result<bool> Read(const ExchangeRigAssembly& assembly,
                      const ExchangeRigTypeRef& type) noexcept {
        const auto isKnown = assembly.Types().Flatten(type, cells);
        return isKnown && isKnown.Value() ? assembly.Types().CellTypes(type, types)
                                          : (isKnown ? Result<bool>::Success(false)
                                                     : Result<bool>::Failure(isKnown.Error()));
    }

    nodegraph::PinTypeId PinType(usize cell) const noexcept {
        return RigPinTypeOf(ExchangeRigValueType(cells[cell].leaf), cells[cell].isArray);
    }

    Array<ExchangeRigCell> cells;
    Array<ExchangeRigTypeRef> types;
};

// 부르기 앞에서 숨은 변수에 담은 값 입력의 칸 하나다.
struct HeldInput {
    uint32 pin = 0;
    uint32 cell = 0;
    Name name;
};

// UE의 핀을 Rocks 노드 made의 핀에 맞추는 방법이다.
struct PinUse {
    uint32 made = 0;
    // 함수의 입력인지다.
    bool isInput = false;
    // made의 출력을 UE의 핀이 읽는다. 거짓이면 UE 핀의 값을 made에 놓는다.
    bool isRead = false;
    // 읽은 값을 이어진 변수에 되적는다.
    bool isWrittenBack = false;
    // nullptr이 아니면 그 안에 같은 핀이 있어야 한다.
    const Array<ControlRigFunctionPinRecord>* pins = nullptr;
    // 여기 있는 입력은 숨은 변수에서 읽는다.
    Span<const HeldInput> held = {};
};

// UE 핀 pin의 칸 cell을 made의 핀 key에 놓는다.
Result<void> PlaceInput(ExchangeRigAssembly& assembly, uint32 pin, uint32 cell,
                        const ExchangeRigTypeRef& type, const PinUse& use,
                        StringView key) noexcept {
    for (const HeldInput& held : use.held) {
        if (held.pin != pin || held.cell != cell) {
            continue;
        }

        const auto value = assembly.ReadHidden(held.name, type);
        const auto port = value ? assembly.Draft().Port(use.made, key)
                                : Result<ExchangeRigPort>::Failure(value.Error());
        return port ? assembly.PlaceExpression(value.Value(), port.Value()) : Failed(port.Error());
    }

    return assembly.Input(assembly.Source().Pins()[pin].name, use.made, key, cell);
}

// 함수 function의 핀 pin(지금 노드의 핀의 번호)을 맞춘다. 거짓이면 맞지 않는다.
Result<bool> MapPin(ExchangeRigAssembly& assembly, StringView function, uint32 pin,
                    const PinUse& use) noexcept {
    Allocator& allocator = assembly.GetAllocator();
    const ExchangeRigSourcePin& source = assembly.Source().Pins()[pin];
    ExchangeRigTypeRef type;
    PinCells cells(allocator);
    const auto isKnown = ExchangeRigTypeRef::Read(source.json, type) ? cells.Read(assembly, type)
                                                                     : Result<bool>::Success(false);
    if (!isKnown || !isKnown.Value()) {
        // 함수를 읽을 때 뺀 핀이다. 이 핀을 읽는 노드가 실패한다.
        return isKnown ? Result<bool>::Success(true) : Result<bool>::Failure(isKnown.Error());
    }

    Array<uint32> values(allocator);
    for (uint32 cell = 0; cell < cells.cells.Size(); ++cell) {
        const auto id = ExchangeRigFunctions::PinId(
            function, source.name, cells.cells[cell].path.View(), use.isInput, allocator);
        if (!id) {
            return Result<bool>::Failure(id.Error());
        }

        bool isFound = use.pins == nullptr;
        for (usize index = 0; use.pins != nullptr && index < use.pins->Size(); ++index) {
            const ControlRigFunctionPinRecord& record = (*use.pins)[index];
            isFound = isFound || (record.id == id.Value() &&
                                  record.type.PinType(assembly.Draft().Catalog().PinTypes()) ==
                                      cells.PinType(cell));
        }

        if (!isFound) {
            return Result<bool>::Success(false);
        }

        const ControlRigFunctionPinKey key(id.Value());
        auto done = Result<void>::Success();
        if (use.isRead) {
            const auto value = assembly.Value(use.made, key.View(), cells.types[cell]);
            done = value ? values.TryPushBack(value.Value()) : Failed(value.Error());
        } else {
            done = PlaceInput(assembly, pin, cell, cells.types[cell], use, key.View());
        }

        if (!done) {
            return Result<bool>::Failure(done.Error());
        }
    }

    auto done = Result<void>::Success();
    if (use.isRead) {
        done = use.isWrittenBack ? assembly.WriteBack(source.name, values.View())
                                 : assembly.Output(source.name, values.View());
    }

    return done ? Result<bool>::Success(true) : Result<bool>::Failure(done.Error());
}

// 지금 노드가 시작이나 끝일 때 값 핀을 모두 잇는다.
Result<void> MapBoundary(ExchangeRigAssembly& assembly, uint32 graph, uint32 made,
                         bool isInput) noexcept {
    const ExchangeRigSourceNode& node = assembly.Node();
    const StringView function = assembly.Functions().NameOf(graph);
    for (uint32 pin = node.firstPin; pin < node.firstPin + node.pinCount; ++pin) {
        const ExchangeRigSourcePin& source = assembly.Source().Pins()[pin];
        if (source.isExecute || source.isOuterVariable) {
            continue;
        }

        const auto mapped = MapPin(assembly, function, pin,
                                   PinUse{.made = made, .isInput = isInput, .isRead = isInput});
        if (!mapped) {
            return Failed(mapped.Error());
        }
    }

    return Result<void>::Success();
}

// 끝에 닿지 않는 함수는 값을 적지 않은 끝을 먼저 지난다. 본문은 그 뒤의 갈래다. 갈래의 노드를 준다.
Result<uint32> AddDefaultOutput(ExchangeRigAssembly& assembly, uint32 graph,
                                uint32 entry) noexcept {
    nodegraph::NodePropertyWriter writer(assembly.GetAllocator(),
                                         GeneratedType<RigPinCountProperties>::Schema());
    const auto written = writer.WriteInteger("count", 2);
    const auto properties =
        written ? writer.Finish() : Result<Array<uint8>>::Failure(written.Error());
    const auto sequence = properties
                              ? assembly.Add(ControlRigSequenceNodeKey, properties.Value().View())
                              : Result<uint32>::Failure(properties.Error());
    const auto output = sequence ? assembly.Add(ControlRigFunctionOutputNodeKey,
                                                assembly.Functions().OutputProperties(graph))
                                 : Result<uint32>::Failure(sequence.Error());
    if (!output) {
        return Result<uint32>::Failure(output.Error());
    }

    auto done = assembly.Draft().Connect(entry, "Then", sequence.Value(), "Execute");
    done = done ? assembly.Draft().Connect(sequence.Value(), "Then0", output.Value(), "Execute")
                : Move(done);
    return done ? Result<uint32>::Success(uint32(sequence.Value()))
                : Result<uint32>::Failure(done.Error());
}

// --- 바깥 변수 ---

// 함수가 쓰는 바깥 변수의 칸 하나와 이 rig에서 그 자리에 쓸 변수다.
struct VariableLink {
    Name inner;
    Name outer;
    nodegraph::PinTypeId type = nodegraph::UnresolvedPinType;
};

struct Binding {
    explicit Binding(Allocator& allocator) noexcept
        : links(allocator), before(allocator), after(allocator) {
    }

    // 다른 rig의 함수에 넘길 것이다. 같은 rig의 함수면 바꿔칠 것이다.
    Array<VariableLink> links;
    bool isSwapped = false;
    // 부르기 앞과 뒤의 실행 노드다.
    Array<uint32> before;
    Array<uint32> after;
};

bool IsSameText(StringView left, StringView right) noexcept {
    return left.ByteCount() == right.ByteCount() &&
           left.StartsWith(right, StringComparison::IgnoreAsciiCase);
}

// inner가 outer의 안쪽 자리면 남은 자리를 rest에 둔다.
bool FindRest(StringView inner, StringView outer, StringView& rest) noexcept {
    if (inner.ByteCount() <= outer.ByteCount() ||
        !inner.StartsWith(outer, StringComparison::IgnoreAsciiCase) ||
        inner.SliceBytes(outer.ByteCount(), 1) != ".") {
        return false;
    }

    rest = inner.SliceBytes(outer.ByteCount() + 1, inner.ByteCount() - outer.ByteCount() - 1);
    return true;
}

// 함수가 든 rig에서 바깥 변수 pin의 칸의 이름이다. 그런 변수가 없으면 이름이 비어 있다.
Result<Name> InnerNameOf(ExchangeRigAssembly& assembly, const ExchangeRigSourcePin& pin,
                         const PinCells& cells, usize cell, bool isOwn) noexcept {
    NamePool& names = assembly.Draft().Catalog().Names();
    if (isOwn) {
        const auto name = names.TryIntern(pin.name);
        if (!name) {
            return name.Error() == ErrorCode::InvalidArgument ? Result<Name>::Success(Name())
                                                              : Result<Name>::Failure(name.Error());
        }

        const Span<const ControlRigVariable> own =
            assembly.Variables().Find(ExchangeRigNone, name.Value()).cells;
        return Result<Name>::Success(own.Size() == cells.cells.Size() ? own[cell].name : Name());
    }

    // 다른 rig의 변수에도 같은 규칙(ExchangeRigNames)으로 이름을 붙였다.
    StringBuilder<128> text(assembly.GetAllocator());
    const StringView path = cells.cells[cell].path.View();
    auto written =
        path.IsEmpty() ? text.TryAppend(pin.name) : text.TryAppendFormat("{}.{}", pin.name, path);
    String base(assembly.GetAllocator());
    written = written ? base.TryAssign(text.View()) : Move(written);
    if (written) {
        const auto replaced = base.TryReplace("/", "_");
        written = replaced ? Result<void>::Success() : Failed(replaced.Error());
    }

    return written ? names.TryIntern(base.View()) : Result<Name>::Failure(written.Error());
}

// rig 변수의 성분 하나를 부르기 앞에서 숨은 변수에 담는다. cell은 그 성분을 담은 변수이고 part는 그
// 안의 자리다. 거짓이면 그런 성분이 없다.
Result<bool> KeepPart(ExchangeRigAssembly& assembly, Name cell, nodegraph::PinTypeId whole,
                      const ExchangeRigTypeRef& cellType, StringView part, StringView pin,
                      VariableLink& link, Binding& out) noexcept {
    const auto getter = assembly.Variables().AddNode(assembly.Draft(), ControlRigGetVariableNodeKey,
                                                     cell, whole, true);
    const auto value = getter ? assembly.Value(getter.Value(), "Value", cellType, true)
                              : Result<uint32>::Failure(getter.Error());
    const auto inside = value ? assembly.Expressions().Descend(value.Value(), part)
                              : Result<uint32>::Failure(value.Error());
    if (!inside) {
        return Result<bool>::Failure(inside.Error());
    }

    const ExchangeRigTypeRef type = assembly.Expressions()[inside.Value()].type;
    if (assembly.Expressions().PinTypeOf(type) != link.type) {
        return Result<bool>::Success(false);
    }

    const auto name = assembly.Variables().AddHidden(
        assembly.Draft(), assembly.Draft().Owner().name, pin, link.type, true);
    if (!name) {
        return Result<bool>::Failure(name.Error());
    }

    link.outer = name.Value();
    auto done = assembly.SetVariables(inside.Value(), Span<const Name>(&link.outer, 1),
                                      Span<const ExchangeRigTypeRef>(&type, 1), out.before);
    done = done ? assembly.AddCopied() : Move(done);
    done = done ? assembly.AddPrivateUse() : Move(done);
    return done ? Result<bool>::Success(true) : Result<bool>::Failure(done.Error());
}

// 핀 pin의 바깥 변수를 이 rig의 path에 묶는다. 거짓이면 맞는 변수가 없다. isOwn이면 같은 rig의
// 함수다. mayKeepPart면 변수의 성분도 담아서 넘긴다.
Result<bool> BindVariable(ExchangeRigAssembly& assembly, const ExchangeRigSourcePin& pin,
                          StringView path, bool isOwn, bool mayKeepPart, Binding& out) noexcept {
    Allocator& allocator = assembly.GetAllocator();
    NamePool& names = assembly.Draft().Catalog().Names();
    ExchangeRigTypeRef type;
    PinCells inner(allocator);
    auto isKnown = ExchangeRigTypeRef::Read(pin.json, type) ? inner.Read(assembly, type)
                                                            : Result<bool>::Success(false);
    if (!isKnown || !isKnown.Value()) {
        return isKnown;
    }

    StringView root = path;
    StringView rest;
    if (!path.Split(".", root, rest)) {
        root = path;
        rest = StringView();
    }

    const auto name = names.TryIntern(root);
    if (!name) {
        return name.Error() == ErrorCode::InvalidArgument ? Result<bool>::Success(false)
                                                          : Result<bool>::Failure(name.Error());
    }

    // 같은 rig의 같은 이름이면 부르는 쪽의 지역 변수와 상관없이 rig의 변수다.
    const uint32 function = assembly.Draft().Owner().function;
    const bool isLocal = function != ExchangeRigNone && !(isOwn && IsSameText(path, pin.name)) &&
                         !assembly.Variables().Find(function, name.Value()).cells.IsEmpty();
    const ExchangeRigTypeRef outerType =
        assembly.Variables().Find(ExchangeRigNone, name.Value()).type;
    PinCells outer(allocator);
    isKnown = isLocal ? Result<bool>::Success(false) : outer.Read(assembly, outerType);
    if (!isKnown || !isKnown.Value()) {
        return isKnown;
    }

    // 변수를 더하면 무효이므로 베낀다.
    Array<Name> outerNames(allocator);
    for (const ControlRigVariable& cell :
         assembly.Variables().Find(ExchangeRigNone, name.Value()).cells) {
        if (auto kept = outerNames.TryPushBack(cell.name); !kept) {
            return Result<bool>::Failure(kept.Error());
        }
    }

    if (outerNames.Size() != outer.cells.Size()) {
        return Result<bool>::Success(false);
    }

    // path가 가리키는 칸들이다.
    Array<uint32> chosen(allocator);
    for (uint32 cell = 0; cell < outer.cells.Size(); ++cell) {
        const StringView place = outer.cells[cell].path.View();
        StringView inside;
        if (rest.IsEmpty() || IsSameText(place, rest) || FindRest(place, rest, inside)) {
            if (auto kept = chosen.TryPushBack(cell); !kept) {
                return Result<bool>::Failure(kept.Error());
            }

            continue;
        }

        const bool isInside = place.IsEmpty() || FindRest(rest, place, inside);
        if (!mayKeepPart || !isInside || inner.cells.Size() != 1) {
            continue;
        }

        VariableLink link;
        link.type = inner.PinType(0);
        const auto source = InnerNameOf(assembly, pin, inner, 0, isOwn);
        if (!source) {
            return Result<bool>::Failure(source.Error());
        }

        link.inner = source.Value();
        auto isKept = KeepPart(assembly, outerNames[cell], outer.PinType(cell), outer.types[cell],
                               place.IsEmpty() ? rest : inside, pin.name, link, out);
        if (isKept && isKept.Value()) {
            const auto kept = out.links.TryPushBack(link);
            return kept ? Move(isKept) : Result<bool>::Failure(kept.Error());
        }

        return isKept;
    }

    if (chosen.Size() != inner.cells.Size()) {
        return Result<bool>::Success(false);
    }

    for (usize cell = 0; cell < chosen.Size(); ++cell) {
        VariableLink link;
        link.type = inner.PinType(cell);
        link.outer = outerNames[chosen[cell]];
        if (link.type != outer.PinType(chosen[cell])) {
            return Result<bool>::Success(false);
        }

        const auto source = InnerNameOf(assembly, pin, inner, cell, isOwn);
        if (!source) {
            return Result<bool>::Failure(source.Error());
        }

        if (source.Value().IsNone()) {
            return Result<bool>::Success(false);
        }

        link.inner = source.Value();
        if (auto kept = out.links.TryPushBack(link); !kept) {
            return Result<bool>::Failure(kept.Error());
        }
    }

    return Result<bool>::Success(true);
}

// 바꿔칠 때 베끼는 변수다. UE의 rig 변수거나 숨은 변수다.
struct CopyPlace {
    Name name;
    bool isRig = false;
};

// 변수 from을 to에 베끼는 노드를 out에 더한다.
Result<void> CopyVariable(ExchangeRigAssembly& assembly, const CopyPlace& from, const CopyPlace& to,
                          nodegraph::PinTypeId type, Array<uint32>& out) noexcept {
    ExchangeRigDraft& draft = assembly.Draft();
    const auto getter = assembly.Variables().AddNode(draft, ControlRigGetVariableNodeKey, from.name,
                                                     type, from.isRig);
    const auto setter = getter ? assembly.Variables().AddNode(draft, ControlRigSetVariableNodeKey,
                                                              to.name, type, to.isRig)
                               : Result<uint32>::Failure(getter.Error());
    if (!setter) {
        return Failed(setter.Error());
    }

    auto done = draft.Connect(getter.Value(), "Value", setter.Value(), "Value");
    return done ? out.TryPushBack(setter.Value()) : Move(done);
}

// 같은 rig의 함수는 자기 이름의 변수를 쓴다. 부르는 동안 그 변수에 묶은 변수의 값을 둔다.
Result<void> SwapVariables(ExchangeRigAssembly& assembly, Binding& binding) noexcept {
    const auto keep = [&](StringView pin, nodegraph::PinTypeId type) noexcept {
        return assembly.Variables().AddHidden(assembly.Draft(), assembly.Draft().Owner().name, pin,
                                              type);
    };
    Array<Name> values(assembly.GetAllocator());
    Array<Name> saved(assembly.GetAllocator());
    auto done = Result<void>::Success();
    for (const VariableLink& link : binding.links) {
        const auto value = keep("Bound", link.type);
        const auto old = value ? keep("Saved", link.type) : Result<Name>::Failure(value.Error());
        done = old ? values.TryPushBack(value.Value()) : Failed(old.Error());
        done = done ? saved.TryPushBack(old.Value()) : Move(done);
        if (!done) {
            return done;
        }
    }

    // 묶은 변수가 함수의 다른 변수일 수 있으므로 모두 담은 뒤에 적는다.
    const usize count = binding.links.Size();
    const auto copyAll = [&](auto&& from, auto&& to, Array<uint32>& out) noexcept {
        for (usize index = 0; index < count && done; ++index) {
            done = CopyVariable(assembly, from(index), to(index), binding.links[index].type, out);
        }
    };
    const auto value = [&](usize index) noexcept { return CopyPlace{values[index], false}; };
    const auto old = [&](usize index) noexcept { return CopyPlace{saved[index], false}; };
    const auto inner = [&](usize index) noexcept {
        return CopyPlace{binding.links[index].inner, true};
    };
    const auto outer = [&](usize index) noexcept {
        return CopyPlace{binding.links[index].outer, true};
    };
    copyAll(outer, value, binding.before);
    copyAll(inner, old, binding.before);
    copyAll(value, inner, binding.before);
    copyAll(inner, value, binding.after);
    copyAll(old, inner, binding.after);
    copyAll(value, outer, binding.after);
    return done;
}

// 바꿔치기가 이어진 입력의 값을 바꾸지 않도록 부르기 앞에서 모두 숨은 변수에 담는다. 담는 노드를
// line에 더한다.
Result<void> HoldInputs(ExchangeRigAssembly& assembly, Array<HeldInput>& held,
                        Array<uint32>& line) noexcept {
    Allocator& allocator = assembly.GetAllocator();
    const ExchangeRigSourceNode& node = assembly.Node();
    for (uint32 pin = node.firstPin; pin < node.firstPin + node.pinCount; ++pin) {
        const ExchangeRigSourcePin& source = assembly.Source().Pins()[pin];
        if (source.isExecute || source.isOuterVariable ||
            source.direction == ExchangeRigPinDirection::Output || !assembly.IsLinked(pin)) {
            continue;
        }

        ExchangeRigTypeRef type;
        PinCells cells(allocator);
        const auto isKnown = ExchangeRigTypeRef::Read(source.json, type)
                                 ? cells.Read(assembly, type)
                                 : Result<bool>::Success(false);
        if (!isKnown) {
            return Failed(isKnown.Error());
        }

        if (!isKnown.Value()) {
            continue;
        }

        Array<Name> names(allocator);
        for (uint32 cell = 0; cell < cells.types.Size(); ++cell) {
            const auto name = assembly.AddHidden(source.name, cells.types[cell]);
            auto kept = name ? names.TryPushBack(name.Value()) : Failed(name.Error());
            kept = kept ? held.TryPushBack(HeldInput{pin, cell, name.Value()}) : Move(kept);
            if (!kept) {
                return kept;
            }
        }

        const auto set = assembly.SetVariables(pin, names.View(), cells.types.View(), false, line);
        if (!set) {
            return Failed(set.Error());
        }
    }

    return Result<void>::Success();
}

// 함수의 바깥 변수를 모두 묶는다. 거짓이면 노드를 실패로 적었다.
Result<bool> BindVariables(ExchangeRigAssembly& assembly, const ExchangeRigCallee& callee,
                           bool isOwn, Binding& out) noexcept {
    const auto fail = [&](StringView reason) noexcept {
        const auto failed = assembly.Fail(Problem::Type, reason);
        return failed ? Result<bool>::Success(false) : Result<bool>::Failure(failed.Error());
    };
    const ExchangeRigSourceNode& node = assembly.Node();
    for (const ExchangeRigSourcePin& pin : assembly.Source().PinsOf(node)) {
        if (!pin.isOuterVariable) {
            continue;
        }

        StringView path;
        (void)ReadString(Member(pin.json, "boundVariable"), path);
        if (path.IsEmpty() && !isOwn) {
            return fail("a variable that its function needs is not bound");
        }

        const bool isSame = isOwn && (path.IsEmpty() || IsSameText(path, pin.name));
        auto isBound = BindVariable(assembly, pin, isSame ? pin.name : path, isOwn,
                                    !isOwn && !callee.isPure, out);
        if (!isBound) {
            return isBound;
        }

        if (!isBound.Value()) {
            return fail(WrongVariable);
        }

        if (!isOwn || isSame) {
            continue;
        }

        // 부르는 함수가 UE에서 쓰지 않던 변수를 쓰게 된다.
        out.isSwapped = true;
        const uint32 function = assembly.Draft().Owner().function;
        if (function != ExchangeRigNone && !assembly.Functions().UsesVariable(function, pin.name)) {
            if (auto noted = assembly.AddPrivateUse(); !noted) {
                return Result<bool>::Failure(noted.Error());
            }
        }
    }

    if (!out.isSwapped) {
        // 다른 에셋이면 속성에 적고, 같은 에셋이면 할 일이 없다.
        return Result<bool>::Success(true);
    }

    if (callee.isPure) {
        return fail("a function without execution pins cannot use other variables of its own rig");
    }

    for (usize index = 0; index < out.links.Size(); ++index) {
        for (usize other = 0; other < index; ++other) {
            if (out.links[index].outer == out.links[other].outer) {
                return fail("two variables of its function are bound to the same variable");
            }
        }
    }

    const auto swapped = SwapVariables(assembly, out);
    return swapped ? Result<bool>::Success(true) : Result<bool>::Failure(swapped.Error());
}

// 부르는 노드의 속성이다.
Result<Array<uint8>> WriteCall(ExchangeRigAssembly& assembly, const ExchangeRigCallee& callee,
                               Span<const VariableLink> links) noexcept {
    using Written = Result<Array<uint8>>;
    Allocator& allocator = assembly.GetAllocator();
    auto call = WriteControlRigFunctionCall(callee.rig, callee.nodes, allocator);
    if (!call || callee.rig == Guid{} || links.IsEmpty()) {
        return call;
    }

    Array<Array<uint8>> records(allocator);
    for (const VariableLink& link : links) {
        const auto inner = assembly.Draft().Catalog().Names().Acquire(link.inner);
        const auto outer = assembly.Draft().Catalog().Names().Acquire(link.outer);
        if (!inner || !outer) {
            return Written::Failure(inner ? outer.Error() : inner.Error());
        }

        nodegraph::NodePropertyWriter writer(allocator,
                                             GeneratedType<ControlRigVariableLink>::Schema());
        auto written = writer.WriteText("inner", inner.Value().View());
        written = written ? writer.WriteText("outer", outer.Value().View()) : Move(written);
        auto record = written ? writer.Finish() : Written::Failure(written.Error());
        const auto kept =
            record ? records.TryPushBack(Move(record.Value())) : Failed(record.Error());
        if (!kept) {
            return Written::Failure(kept.Error());
        }
    }

    const TypeSchema& schema = GeneratedType<ControlRigCallFunctionProperties>::Schema();
    auto reader = OpenRigNodeProperties(schema, call.Value().View(), allocator);
    if (!reader) {
        return Written::Failure(reader.Error());
    }

    const StringView changed[] = {"variables"};
    nodegraph::NodePropertyWriter writer(allocator, schema);
    auto written = writer.CopyFieldsExcept(reader.Value(), changed);
    written = written ? writer.WriteRecordArray("variables",
                                                GeneratedType<ControlRigVariableLink>::Schema(),
                                                records.View())
                      : Move(written);
    return written ? writer.Finish() : Written::Failure(written.Error());
}

} // namespace exchange_rig_function_rules

Result<void> WriteExchangeRigFunctionEntry(ExchangeRigAssembly& assembly) noexcept {
    using namespace exchange_rig_function_rules;

    const uint32 graph = assembly.Node().graph;
    const ExchangeRigFunctions& functions = assembly.Functions();
    const auto made =
        assembly.Add(ControlRigFunctionInputNodeKey, functions.InputProperties(graph));
    if (!made) {
        return Failed(made.Error());
    }

    if (auto mapped = MapBoundary(assembly, graph, made.Value(), true); !mapped) {
        return mapped;
    }

    if (functions.IsPure(graph)) {
        return Result<void>::Success();
    }

    const uint32 exit = assembly.FindExecutePin(true);
    if (!functions.NeedsDefaultOutput(graph)) {
        return assembly.Exit(exit, ExchangeRigNone, made.Value(), "Then");
    }

    const auto sequence = AddDefaultOutput(assembly, graph, made.Value());
    return sequence ? assembly.Exit(exit, ExchangeRigNone, sequence.Value(), "Then1")
                    : Failed(sequence.Error());
}

Result<void> WriteExchangeRigFunctionReturn(ExchangeRigAssembly& assembly) noexcept {
    using namespace exchange_rig_function_rules;

    const uint32 graph = assembly.Node().graph;
    const ExchangeRigFunctions& functions = assembly.Functions();
    if (!assembly.IsReached(assembly.NodeIndex())) {
        // UE에서도 돌지 않는다. 출력이 있으면 시작 노드가 기본값을 내는 끝을 만들었다.
        return Result<void>::Success();
    }

    const auto made =
        assembly.Add(ControlRigFunctionOutputNodeKey, functions.OutputProperties(graph));
    if (!made) {
        return Failed(made.Error());
    }

    auto done = functions.IsPure(graph) ? Result<void>::Success() : assembly.Enter(made.Value());
    return done ? MapBoundary(assembly, graph, made.Value(), false) : Move(done);
}

Result<void> WriteExchangeRigFunctionCall(ExchangeRigAssembly& assembly) noexcept {
    using namespace exchange_rig_function_rules;

    Allocator& allocator = assembly.GetAllocator();
    const ExchangeRigSourceNode& node = assembly.Node();
    ExchangeRigCallee callee(allocator);
    StringView reason;
    const auto isFound = assembly.Functions().FindCallee(assembly.NodeIndex(), callee, reason);
    if (!isFound) {
        return Failed(isFound.Error());
    }

    if (!isFound.Value()) {
        return assembly.Fail(Problem::MissingFunction, reason);
    }

    bool isPure = true;
    for (const ExchangeRigSourcePin& pin : assembly.Source().PinsOf(node)) {
        isPure = isPure && !pin.isExecute;
    }

    if (isPure != callee.isPure) {
        return assembly.Fail(Problem::MissingFunction, WrongPins);
    }

    Binding binding(allocator);
    const auto isBound = BindVariables(assembly, callee, callee.rig == Guid{}, binding);
    if (!isBound || !isBound.Value()) {
        return isBound ? Result<void>::Success() : Failed(isBound.Error());
    }

    const auto properties = WriteCall(assembly, callee, binding.links.View());
    const auto made = properties
                          ? assembly.Add(ControlRigCallFunctionNodeKey, properties.Value().View())
                          : Result<uint32>::Failure(properties.Error());
    if (!made) {
        return Failed(made.Error());
    }

    Array<HeldInput> held(allocator);
    auto done = Result<void>::Success();
    if (!isPure) {
        Array<uint32> line(allocator);
        done = binding.isSwapped ? HoldInputs(assembly, held, line) : Move(done);
        done = done ? line.TryAppend(binding.before.View()) : Move(done);
        done = done ? line.TryPushBack(made.Value()) : Move(done);
        done = done ? line.TryAppend(binding.after.View()) : Move(done);
        done = done ? assembly.Chain(line.View()) : Move(done);
    }

    StringView name;
    (void)ReadString(Member(Member(node.json, "function"), "name"), name);
    for (uint32 pin = node.firstPin; pin < node.firstPin + node.pinCount && done; ++pin) {
        const ExchangeRigSourcePin& source = assembly.Source().Pins()[pin];
        if (source.isExecute || source.isOuterVariable) {
            continue;
        }

        // 값을 모르는 핀에는 함수에 적힌 기본값이 남는다.
        const bool isTaken = source.direction != ExchangeRigPinDirection::Output;
        const bool isWritten =
            Member(source.json, "value").IsValid() || !assembly.Source().LinksInto(pin).IsEmpty();
        const bool isGiven = source.direction == ExchangeRigPinDirection::Output ||
                             source.direction == ExchangeRigPinDirection::IO;
        auto isMapped = Result<bool>::Success(true);
        if (isTaken && isWritten) {
            isMapped = MapPin(assembly, name, pin,
                              PinUse{.made = made.Value(),
                                     .isInput = true,
                                     .pins = &callee.inputs,
                                     .held = held.View()});
        }

        if (isMapped && isTaken && !isPure) {
            const auto mayChange = assembly.Functions().MayChangeInput(pin);
            done = mayChange ? Result<void>::Success() : Failed(mayChange.Error());
            if (mayChange && mayChange.Value()) {
                done = assembly.AddDifference(SharedInput);
            }
        }

        if (isMapped && isMapped.Value() && isGiven) {
            isMapped = MapPin(assembly, name, pin,
                              PinUse{.made = made.Value(),
                                     .isRead = true,
                                     .isWrittenBack = isTaken && !isPure,
                                     .pins = &callee.outputs});
        }

        if (!isMapped) {
            return Failed(isMapped.Error());
        }

        if (!isMapped.Value()) {
            return assembly.Fail(Problem::MissingFunction, WrongPins);
        }
    }

    return done;
}

} // namespace rocks::exchange_detail

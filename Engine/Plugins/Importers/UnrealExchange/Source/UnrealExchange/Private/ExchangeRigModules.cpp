#include "ExchangeRigModules.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <ControlRig/ControlRigModuleOrder.h>
#include <ControlRig/RigHierarchy.h>
#include <ControlRig/RigNodeContext.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>

#include "ExchangeJsonRead.h"
#include "ExchangeRigDraft.h"
#include "ExchangeRigValue.h"

namespace rocks::exchange_detail {

namespace exchange_rig_modules {

constexpr ExchangeControlRigRow Row = ExchangeControlRigRow::Modules;

// ControlRig::modules와 ControlRigModuleEntry의 목록들의 상한이다.
constexpr usize MaxModules = 256;
constexpr usize MaxItems = 4096;

constexpr StringView ModuleSeparator = "/";
// 덮어쓴 값의 경로에서 구조의 칸 사이다. 예: Settings->Axis
constexpr StringView FieldSeparator = "->";
constexpr StringView IndexStart = "[";

// path가 변수의 어디를 덮어썼는지다. out은 구조 안의 자리이고, 변수 전체면 비어 있다. 배열의 원소
// 하나를 덮어쓰면 배열의 길이도 바뀔 수 있으므로 배열까지만 적는다. 예: "Settings->Axis->X"는
// "Axis.X", "Settings->Items[2]->Weight"는 "Items"다.
Result<void> ReadOverriddenPlace(StringView path, StringBuilderBase& out) noexcept {
    out.Clear();
    StringView rest = path;
    const usize array = path.Find(IndexStart);
    if (path.Contains(IndexStart)) {
        rest = path.SliceBytes(0, array);
    }

    StringView field;
    StringView next;
    if (!rest.Split(FieldSeparator, field, next)) {
        return Result<void>::Success();
    }

    rest = next;
    while (rest.Split(FieldSeparator, field, next)) {
        if (auto added = out.TryAppendFormat("{}.", field); !added) {
            return added;
        }

        rest = next;
    }

    return out.TryAppend(rest);
}

// outer가 inner와 같거나 inner를 담은 자리인지다.
bool Holds(StringView outer, StringView inner) noexcept {
    return outer.IsEmpty() ||
           (inner.StartsWith(outer) && (inner.ByteCount() == outer.ByteCount() ||
                                        inner.SliceBytes(outer.ByteCount(), 1) == StringView(".")));
}

} // namespace exchange_rig_modules

ExchangeRigModules::Place ExchangeRigModules::Split(StringView path) noexcept {
    Place place;
    if (!path.Split(exchange_rig_modules::ModuleSeparator, place.module, place.name,
                    StringComparison::CaseSensitive, StringSearchDirection::FromEnd)) {
        place.name = path;
    }

    return place;
}

Result<void> ExchangeRigModules::WarnPart(const Source& source, StringView item,
                                          StringView reason) noexcept {
    Log::Warning(LogUnrealExchangeControlRig,
                 "Unreal Control Rig {Asset}: the module {Module}: {Item}: {Reason}",
                 context_.asset, source.text, item, reason);
    return context_.Warn(AssetDiagnosticCode::UnsupportedSetting,
                         static_cast<uint64>(exchange_rig_modules::Row), item);
}

Result<const ExchangeRigModules::Source*> ExchangeRigModules::FindModule(StringView text) noexcept {
    using Found = Result<const Source*>;
    const auto name = context_.names.TryFind(text);
    if (!name) {
        const bool isUnknown =
            name.Error() == ErrorCode::NotFound || name.Error() == ErrorCode::InvalidArgument;
        return isUnknown ? Found::Success(nullptr) : Found::Failure(name.Error());
    }

    const uint32* const index = byName_.Find(name.Value());
    return Found::Success(index != nullptr ? &sources_[*index] : nullptr);
}

Result<void> ExchangeRigModules::Read(JsonValue items) noexcept {
    using namespace exchange_rig_modules;

    const auto collect = [&](JsonValue item, usize) noexcept { return Collect(item); };
    auto done = context_.ForEach(items, Row, "data.modules", collect);
    for (usize index = 0; index < sources_.Size() && done; ++index) {
        done = FindParent(sources_[index]);
        done = done ? FindRig(sources_[index]) : Move(done);
    }

    done = done ? DropChildren() : Move(done);
    done = done ? Keep() : Move(done);
    for (usize index = 0; index < sources_.Size() && done; ++index) {
        const Source& source = sources_[index];
        if (source.isDropped) {
            continue;
        }

        const auto readOverride = [&](JsonValue item, usize) noexcept {
            return ReadOverride(source, item);
        };
        const auto readBinding = [&](JsonValue item, usize) noexcept {
            return ReadBinding(source, item);
        };
        done = context_.ForEach(Member(source.json, "overrides"), Row, source.text, readOverride);
        done =
            done ? context_.ForEach(Member(source.json, "bindings"), Row, source.text, readBinding)
                 : Move(done);
    }

    return done ? DropCycles() : Move(done);
}

Result<void> ExchangeRigModules::Collect(JsonValue item) noexcept {
    using namespace exchange_rig_modules;

    // 이름은 커넥터와 요소의 이름 앞에 붙는다. UE의 모듈 이름에도 '/'는 없다.
    Source source;
    source.json = item;
    if (!ReadString(Member(item, "name"), source.text) || source.text.IsEmpty() ||
        source.text.Contains(ModuleSeparator)) {
        return context_.CorruptRow(Row, "data.modules");
    }

    if (sources_.Size() == MaxModules) {
        return context_.WarnItem(Row, source.text,
                                 "the rig has too many modules; it is not imported");
    }

    const auto name = context_.names.TryIntern(source.text);
    if (!name) {
        return name.Error() == ErrorCode::InvalidArgument ? context_.CorruptRow(Row, "data.modules")
                                                          : Result<void>::Failure(name.Error());
    }

    source.name = name.Value();
    if (source.name.IsNone()) {
        return context_.CorruptRow(Row, "data.modules");
    }

    const auto inserted = byName_.Insert(source.name, static_cast<uint32>(sources_.Size()));
    if (!inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    return inserted.Value() == InsertOutcome::Inserted ? sources_.TryPushBack(source)
                                                       : context_.CorruptRow(Row, source.text);
}

Result<void> ExchangeRigModules::FindParent(Source& source) noexcept {
    using namespace exchange_rig_modules;

    StringView text;
    if (!OptString(Member(source.json, "parent"), text)) {
        return context_.CorruptRow(Row, source.text);
    }

    if (text.IsEmpty()) {
        return Result<void>::Success();
    }

    const auto parent = FindModule(text);
    if (!parent) {
        return Result<void>::Failure(parent.Error());
    }

    if (parent.Value() == nullptr) {
        // UE에서도 돌지 않는다.
        source.isDropped = true;
        return context_.WarnItem(Row, source.text,
                                 "its parent module is not in the rig; it is not imported");
    }

    source.parent = static_cast<uint32>(parent.Value() - sources_.Data());
    return Result<void>::Success();
}

Result<void> ExchangeRigModules::FindRig(Source& source) noexcept {
    using namespace exchange_rig_modules;

    const JsonValue reference = Member(source.json, "rig");
    bool isPresent = false;
    if (auto read =
            context_.DumpReference(reference, source.rig, isPresent, static_cast<uint64>(Row));
        !read) {
        return read;
    }

    if (source.isDropped) {
        return Result<void>::Success();
    }

    if (!source.rig.IsNull()) {
        // 하나라도 끼울 수 없으면 조립 rig 전체가 컴파일되지 않는다.
        const ExchangeControlRigModuleRig* const info = FindInfo(source.rig);
        const bool isUsable = info == nullptr || info->isUsable;
        const bool isTooLong = info != nullptr && source.text.ByteCount() + 1 + info->longestName >
                                                      RigNodeContext::MaxNameBytes;
        if (isUsable && !isTooLong) {
            return Result<void>::Success();
        }

        source.isDropped = true;
        return context_.WarnItem(
            Row, source.text,
            isUsable ? StringView("the names in it are too long; it is not imported")
                     : StringView("its rig cannot be opened or is not a rig module without "
                                  "problems; it is not imported"));
    }

    source.isDropped = true;
    if (!isPresent) {
        return context_.WarnItem(Row, source.text, "it has no rig; it is not imported");
    }

    StringView path;
    (void)ReadString(Member(reference, "objectPath"), path);
    Log::Warning(
        LogUnrealExchangeControlRig,
        "Unreal Control Rig {Asset}: the module {Module} is not imported; its rig {Rig} is "
        "not in the project",
        context_.asset, source.text, path);
    return context_.Warn(AssetDiagnosticCode::MissingUnrealDependency, static_cast<uint64>(Row),
                         path);
}

const ExchangeControlRigModuleRig* ExchangeRigModules::FindInfo(AssetId rig) const noexcept {
    for (const ExchangeControlRigModuleRig& info : rigs_) {
        if (info.id == rig) {
            return &info;
        }
    }

    return nullptr;
}

Result<void> ExchangeRigModules::DropChildren() noexcept {
    using namespace exchange_rig_modules;

    // 부모를 따라 뿌리까지 가지 못하면 뺀다. 뺀 모듈의 자식도 다시 뺀 것이 되므로 차례와 상관없다.
    for (Source& source : sources_) {
        if (source.isDropped) {
            continue;
        }

        uint32 above = source.parent;
        usize steps = 0;
        while (above != NoModule && !sources_[above].isDropped && steps < sources_.Size()) {
            above = sources_[above].parent;
            ++steps;
        }

        if (above == NoModule) {
            continue;
        }

        source.isDropped = true;
        const StringView reason =
            steps == sources_.Size()
                ? StringView("its parent modules form a loop; it is not imported")
                : StringView("a module above it is not imported, so it is not imported either");
        if (auto warned = context_.WarnItem(Row, source.text, reason); !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigModules::Keep() noexcept {
    Array<uint32> parents(context_.allocator);
    for (Source& source : sources_) {
        if (source.isDropped) {
            continue;
        }

        ExchangeControlRigModule module(out_.GetAllocator());
        module.name = source.name;
        module.rig = source.rig;
        if (source.parent != NoModule) {
            module.parent = sources_[source.parent].name;
        }

        source.index = static_cast<uint32>(out_.Size());
        if (auto added = out_.TryPushBack(Move(module)); !added) {
            return added;
        }
    }

    for (const Source& source : sources_) {
        if (source.isDropped) {
            continue;
        }

        const uint32 parent =
            source.parent != NoModule ? sources_[source.parent].index : RigHierarchy::NoModule;
        if (auto added = parents.TryPushBack(parent); !added) {
            return added;
        }
    }

    Array<uint32> order(context_.allocator);
    Array<uint32> cycles(context_.allocator);
    auto done = OrderControlRigModules(parents.View(), order, cycles);
    done = done ? places_.TryResize(order.Size()) : Move(done);
    for (uint32 place = 0; place < order.Size() && done; ++place) {
        places_[order[place]] = place;
    }

    return done;
}

Result<Name> ExchangeRigModules::CellName(StringView text, const ExchangeRigCell& cell) noexcept {
    return ExchangeRigNames::CellName(context_.names, context_.allocator, text, cell.path.View());
}

Result<void> ExchangeRigModules::ReadVariable(const Source& source, JsonValue item, StringView text,
                                              Array<ExchangeRigCell>& cells) noexcept {
    using namespace exchange_rig_modules;

    bool isPublic = true;
    if (text.IsEmpty() || !OptBool(Member(item, "isPublic"), isPublic)) {
        return context_.CorruptRow(Row, source.text);
    }

    if (!isPublic) {
        return WarnPart(source, text,
                        "the variable is not public, so the module does not take a value for it");
    }

    ExchangeRigTypeRef type;
    const auto isKnown = ExchangeRigTypeRef::Read(item, type) ? types_.Flatten(type, cells)
                                                              : Result<bool>::Success(false);
    if (!isKnown) {
        return Result<void>::Failure(isKnown.Error());
    }

    return isKnown.Value() ? Result<void>::Success()
                           : WarnPart(source, text, "Rocks rigs have no variable of this type");
}

Result<void> ExchangeRigModules::ReadOverride(const Source& source, JsonValue item) noexcept {
    using namespace exchange_rig_modules;

    StringView text;
    (void)ReadString(Member(item, "name"), text);
    Array<ExchangeRigCell> cells(context_.allocator);
    if (auto read = ReadVariable(source, item, text, cells); !read) {
        return read;
    }

    // 덮어쓴 칸만 적는다. 나머지는 모듈 rig의 기본값을 따른다. UE의 경로에는 칸의 표시 이름이 있을
    // 수 있다. 어느 칸인지 모르는 경로가 하나라도 있으면 값을 잃지 않게 모두 적는다.
    Array<bool> isChosen(context_.allocator);
    if (auto resized = isChosen.TryResize(cells.Size()); !resized) {
        return resized;
    }

    bool isKnown = Member(item, "paths").IsValid();
    StringBuilder<128> place(context_.allocator);
    const auto choose = [&](JsonValue path, usize) noexcept -> Result<void> {
        StringView overridden;
        if (!ReadString(path, overridden)) {
            return context_.CorruptRow(Row, source.text);
        }

        bool isFound = false;
        auto read = ReadOverriddenPlace(overridden, place);
        for (usize cell = 0; cell < cells.Size() && read; ++cell) {
            const StringView own = cells[cell].path.View();
            const bool isHeld = Holds(place.View(), own) || Holds(own, place.View());
            isChosen[cell] = isChosen[cell] || isHeld;
            isFound = isFound || isHeld;
        }

        isKnown = isKnown && isFound;

        return read;
    };
    if (auto read = context_.ForEach(Member(item, "paths"), Row, source.text, choose); !read) {
        return read;
    }

    Array<ControlRigModuleValue>& values = out_[source.index].values;
    ExchangeRigValueReader reader(context_.names, elementNames_);
    bool isExact = true;
    bool hasOldName = false;
    for (usize cell = 0; cell < cells.Size(); ++cell) {
        if (isKnown && !isChosen[cell]) {
            continue;
        }

        const auto name = CellName(text, cells[cell]);
        if (!name) {
            return name.Error() == ErrorCode::InvalidArgument
                       ? context_.CorruptRow(Row, source.text)
                       : Result<void>::Failure(name.Error());
        }

        ControlRigModuleValue value(values.GetAllocator());
        value.variable = name.Value();
        value.type = ExchangeRigValueType(cells[cell].leaf);
        value.isArray = cells[cell].isArray;
        const auto read = reader.Read(Member(item, "value"), cells[cell], value.value);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        isExact = isExact && read.Value();
        hasOldName = hasOldName || reader.HasOldName();
        if (values.Size() == MaxItems) {
            return context_.CorruptRow(Row, source.text);
        }

        if (auto added = values.TryPushBack(Move(value)); !added) {
            return added;
        }
    }

    auto warned = Result<void>::Success();
    if (!isExact) {
        warned = WarnPart(source, text,
                          "its value cannot be kept as it is; the nearest or default value is "
                          "used");
    }

    return warned && hasOldName ? WarnPart(source, text, ExchangeRigOldNameReason) : Move(warned);
}

Result<void> ExchangeRigModules::ReadBinding(const Source& source, JsonValue item) noexcept {
    using namespace exchange_rig_modules;

    StringView text;
    StringView from;
    (void)ReadString(Member(item, "variable"), text);
    if (!ReadString(Member(item, "source"), from) || from.IsEmpty()) {
        return context_.CorruptRow(Row, source.text);
    }

    Array<ExchangeRigCell> cells(context_.allocator);
    if (auto read = ReadVariable(source, item, text, cells); !read || cells.IsEmpty()) {
        return read;
    }

    // UE는 소스 하나를 찾지 못하면 그 모듈의 나머지 이음도 하지 않는다. 여기서는 그것만 뺀다.
    const Place place = Split(from);
    Name module;
    Span<const ControlRigVariable> own;
    if (place.module.IsEmpty()) {
        const auto name = context_.names.TryIntern(place.name);
        if (!name && name.Error() != ErrorCode::InvalidArgument) {
            return Result<void>::Failure(name.Error());
        }

        own = name ? variables_.Find(ExchangeRigNone, name.Value()).cells : own;
        if (own.Size() != cells.Size()) {
            return WarnPart(source, text,
                            "the rig has no variable to bind it to; the binding is not imported");
        }
    } else {
        const auto found = FindModule(place.module);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        if (found.Value() == nullptr || found.Value()->isDropped) {
            return WarnPart(source, text,
                            "it is bound to a module that is not in the rig; the binding is not "
                            "imported");
        }

        module = found.Value()->name;
    }

    Array<ControlRigModuleBinding>& bindings = out_[source.index].bindings;
    for (usize cell = 0; cell < cells.Size(); ++cell) {
        const auto variable = CellName(text, cells[cell]);
        const auto name = place.module.IsEmpty() ? Result<Name>::Success(Name(own[cell].name))
                                                 : CellName(place.name, cells[cell]);
        if (!variable || !name) {
            const ErrorCode error = variable ? name.Error() : variable.Error();
            return error == ErrorCode::InvalidArgument ? context_.CorruptRow(Row, source.text)
                                                       : Result<void>::Failure(error);
        }

        if (bindings.Size() == MaxItems) {
            return context_.CorruptRow(Row, source.text);
        }

        ControlRigModuleBinding binding;
        binding.variable = variable.Value();
        binding.sourceModule = module;
        binding.sourceVariable = name.Value();
        if (auto added = bindings.TryPushBack(binding); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

const ControlRigModuleBinding* ExchangeRigModules::FindBinding(Name module,
                                                               Name variable) const noexcept {
    const uint32* const source = module.IsNone() ? nullptr : byName_.Find(module);
    if (source == nullptr) {
        return nullptr;
    }

    for (const ControlRigModuleBinding& binding : out_[sources_[*source].index].bindings) {
        if (binding.variable == variable) {
            return &binding;
        }
    }

    return nullptr;
}

bool ExchangeRigModules::IsCycle(const ControlRigModuleBinding& first) const noexcept {
    // 두 배로 걷는 것이 하나를 앞지르면 first를 지나지 않는 고리에 들어간 것이다.
    const auto next = [&](const ControlRigModuleBinding* binding) noexcept {
        return binding != nullptr ? FindBinding(binding->sourceModule, binding->sourceVariable)
                                  : nullptr;
    };
    const ControlRigModuleBinding* slow = &first;
    const ControlRigModuleBinding* fast = next(&first);
    while (fast != nullptr && fast != &first && fast != slow) {
        slow = next(slow);
        fast = next(fast);
        if (fast == &first) {
            return true;
        }

        fast = next(fast);
    }

    return fast == &first;
}

Result<void> ExchangeRigModules::DropCycles() noexcept {
    for (const Source& source : sources_) {
        if (source.isDropped) {
            continue;
        }

        Array<ControlRigModuleBinding>& bindings = out_[source.index].bindings;
        for (usize index = 0; index < bindings.Size();) {
            if (!IsCycle(bindings[index])) {
                ++index;
                continue;
            }

            // 하나를 빼면 고리가 끊어진다.
            if (auto removed = bindings.TryRemoveAt(index); !removed) {
                return Result<void>::Failure(removed.Error());
            }

            if (auto warned = context_.WarnItem(
                    exchange_rig_modules::Row, source.text,
                    "one of its variables gets its own value through its bindings; the binding is "
                    "not imported");
                !warned) {
                return warned;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigModules::ReadConnections(JsonValue items) noexcept {
    const auto read = [&](JsonValue item, usize) noexcept { return ReadConnection(item); };
    return context_.ForEach(items, exchange_rig_modules::Row, "data.connections", read);
}

Result<void> ExchangeRigModules::ReadConnection(JsonValue item) noexcept {
    using namespace exchange_rig_modules;

    StringView text;
    bool isAfterConstruction = false;
    if (!ReadString(Member(Member(item, "connector"), "name"), text) || text.IsEmpty() ||
        !OptBool(Member(item, "isPostConstruction"), isAfterConstruction)) {
        return context_.CorruptRow(Row, "data.connections");
    }

    const Place place = Split(text);
    const auto found = FindModule(place.module);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (found.Value() == nullptr) {
        return context_.WarnItem(Row, text, "its module is not in the rig; it is not imported");
    }

    // 모듈을 뺄 때 이미 알렸다.
    if (found.Value()->isDropped) {
        return Result<void>::Success();
    }

    const uint32 index = found.Value()->index;
    ExchangeControlRigModule& module = out_[index];
    ControlRigModuleConnection connection(module.connections.GetAllocator());
    const auto name =
        ExchangeRigNames::CellName(context_.names, context_.allocator, place.name, StringView());
    if (!name) {
        return name.Error() == ErrorCode::InvalidArgument ? context_.CorruptRow(Row, text)
                                                          : Result<void>::Failure(name.Error());
    }

    connection.connector = name.Value();
    // 프로젝트의 rig가 묶음의 것과 다르면 프로젝트의 것이 맞다.
    if (const ExchangeControlRigModuleRig* const info = FindInfo(module.rig); info != nullptr) {
        isAfterConstruction = info->lateConnectors.Contains(connection.connector);
    }

    const auto readTarget = [&](JsonValue target, usize) noexcept {
        return ReadTarget(index, isAfterConstruction, target, text, connection.targets);
    };
    if (auto read = context_.ForEach(Member(item, "targets"), Row, text, readTarget);
        !read || connection.targets.IsEmpty()) {
        return read;
    }

    return module.connections.Size() < MaxItems ? module.connections.TryPushBack(Move(connection))
                                                : context_.CorruptRow(Row, text);
}

Result<void> ExchangeRigModules::ReadTarget(uint32 module, bool isAfterConstruction,
                                            JsonValue target, StringView connector,
                                            Array<ControlRigTarget>& out) noexcept {
    using namespace exchange_rig_modules;

    StringView kind;
    StringView text;
    ControlRigTarget read;
    if (!ReadString(Member(target, "type"), kind) || !ReadString(Member(target, "name"), text) ||
        text.IsEmpty()) {
        return context_.CorruptRow(Row, connector);
    }

    const auto name = context_.names.TryIntern(text);
    if (!name) {
        return name.Error() == ErrorCode::InvalidArgument ? context_.CorruptRow(Row, connector)
                                                          : Result<void>::Failure(name.Error());
    }

    // UE도 커넥터에는 잇지 않는다.
    if (!FindExchangeRigKind(kind, read.kind) || read.kind == RigElementKind::Connector ||
        name.Value().IsNone()) {
        return context_.WarnItem(Row, connector,
                                 "it is connected to something that is not an element of a Rocks "
                                 "rig; that target is not imported");
    }

    // '/'가 없는 이름은 바뀌지 않는다(28.4절).
    const Place place = Split(text);
    read.name = name.Value();
    if (place.module.IsEmpty()) {
        return out.TryPushBack(read);
    }

    const auto found = FindModule(place.module);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (found.Value() == nullptr || found.Value()->isDropped) {
        return context_.WarnItem(Row, connector,
                                 "it is connected to an element of a module that is not in the "
                                 "rig; that target is not imported");
    }

    // UE도 자기 모듈의 요소와 나중에 만드는 요소에는 잇지 않는다. Rocks에서는 조립 rig 전체의
    // 오류다.
    const uint32 owner = found.Value()->index;
    if (owner == module || (!isAfterConstruction && places_[owner] > places_[module])) {
        return context_.WarnItem(Row, connector,
                                 "it is connected to an element that its own module or a later "
                                 "module makes; that target is not imported");
    }

    return out.TryPushBack(read);
}

} // namespace rocks::exchange_detail

#include "RigProgramLinker.h"

#include <ControlRig/RigNodeContext.h>
#include <ControlRig/RigSettingsReader.h>
#include <ControlRig/RigValueComponent.h>
#include <Core/Containers/HashMap.h>
#include <Core/Move.h>
#include <Platform/Memory.h>

// 값과 노드를 연결한다. 명령의 구간은 RigProgramFlowLinker.cpp가 본다.
namespace rocks {

namespace {

Result<void> Corrupt() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
}

uint64 AlignUp(uint64 offset, uint32 alignment) noexcept {
    return (offset + alignment - 1) & ~static_cast<uint64>(alignment - 1);
}

template <typename T>
bool Fits(Span<const T> table, uint32 limit) noexcept {
    return table.Size() <= limit;
}

bool IsPropertyError(ErrorCode error) noexcept {
    return error == ErrorCode::InvalidArgument || error == ErrorCode::TypeMismatch ||
           error == ErrorCode::NotFound || error == ErrorCode::Overflow ||
           error == ErrorCode::CapacityExceeded;
}

// 속성의 내용이 잘못된 것은 파일이 잘못된 것이다. 할당 실패와 버전은 그대로 알린다.
Result<void> PropertyFailure(ErrorCode error) noexcept {
    return Result<void>::Failure(IsPropertyError(error) ? ErrorCode::CorruptData : error);
}

} // namespace

RigProgramLinker::RigProgramLinker(const RigProgramTables& tables, const RigNodeRegistry& registry,
                                   NamePool& names, RigProgram& program) noexcept
    : tables_(tables), registry_(registry), names_(names), program_(program),
      allocator_(program.nodes_.GetAllocator()), constantPlaces_(allocator_),
      workPlaces_(allocator_), variablePlaces_(allocator_), initials_(allocator_),
      owners_(allocator_), usedNodes_(allocator_), usedLoops_(allocator_), eventDepths_(allocator_),
      pins_(allocator_) {
}

Result<void> RigProgramLinker::Link() noexcept {
    if (!AreSizesValid()) {
        return Corrupt();
    }

    using Step = Result<void> (RigProgramLinker::*)() noexcept;
    constexpr Step Steps[] = {
        &RigProgramLinker::LinkConstants,    &RigProgramLinker::LinkWorks,
        &RigProgramLinker::LinkVariables,    &RigProgramLinker::FillInstanceImage,
        &RigProgramLinker::LinkEvents,       &RigProgramLinker::LinkNodes,
        &RigProgramLinker::LinkCopies,       &RigProgramLinker::LinkLoops,
        &RigProgramLinker::LinkInstructions, &RigProgramLinker::FindChanges,
    };
    for (const Step step : Steps) {
        if (auto done = (this->*step)(); !done) {
            return done;
        }
    }

    return Result<void>::Success();
}

bool RigProgramLinker::AreSizesValid() const noexcept {
    using Limits = RigProgramLimits;
    return Fits(tables_.instructions, Limits::Instructions) &&
           Fits(tables_.operands, Limits::Operands) && Fits(tables_.constants, Limits::Constants) &&
           Fits(tables_.numbers, Limits::Numbers) && Fits(tables_.names, Limits::Names) &&
           Fits(tables_.works, Limits::Works) && Fits(tables_.variables, Limits::Variables) &&
           Fits(tables_.nodes, Limits::Nodes) && Fits(tables_.copies, Limits::Copies) &&
           Fits(tables_.jumps, Limits::Jumps) && Fits(tables_.loops, Limits::Loops) &&
           Fits(tables_.events, Limits::Events);
}

Result<void> RigProgramLinker::PlaceValue(RigValueType type, bool isArray, uint32 constant,
                                          Place& place) noexcept {
    if (static_cast<uint32>(type) >= RigValueTypeCount) {
        return Corrupt();
    }

    place.isArray = isArray;
    place.location.type = type;
    if (isArray) {
        place.location.home = RigProgram::Home::InstanceArrays;
        place.location.offset = static_cast<uint32>(program_.instanceArrays_.Size());
        const uint32 start =
            constant == RigProgram::NoIndex ? constant : constantPlaces_[constant].location.offset;
        return program_.instanceArrays_.TryPushBack(RigProgram::ArrayStart{type, start});
    }

    // 표마다 한도가 있어 합이 uint32를 넘지 않는다.
    const RigValueLayout layout = RigValueLayoutOf(type);
    instanceBytes_ = AlignUp(instanceBytes_, layout.alignment);
    place.location.home = RigProgram::Home::Instance;
    place.location.offset = static_cast<uint32>(instanceBytes_);
    instanceBytes_ += layout.size;
    return initials_.TryPushBack(Initial{place.location.offset, type, constant});
}

Result<void> RigProgramLinker::LinkConstantArray(const RigProgramConstant& constant,
                                                 Place& place) noexcept {
    const uint32 width = RigValueLayoutOf(constant.type).numberCount;
    RigArray array(constant.type, allocator_);
    if (auto resized = array.Resize(constant.count); !resized) {
        return resized;
    }

    for (uint32 index = 0; index < constant.count; ++index) {
        const Span<const double> numbers(tables_.numbers.Data() + constant.firstNumber +
                                             static_cast<usize>(index) * width,
                                         width);
        if (!ReadRigValue(constant.type, numbers, tables_.names, array.At(index))) {
            return Corrupt();
        }
    }

    place.location.home = RigProgram::Home::ConstantArrays;
    place.location.offset = static_cast<uint32>(program_.constantArrays_.Size());
    return program_.constantArrays_.TryPushBack(Move(array));
}

Result<void> RigProgramLinker::LinkConstants() noexcept {
    if (auto reserved = constantPlaces_.TryReserve(tables_.constants.Size()); !reserved) {
        return reserved;
    }

    uint64 bytes = 0;
    uint64 readNumbers = 0;
    for (const RigProgramConstant& constant : tables_.constants) {
        if (static_cast<uint32>(constant.type) >= RigValueTypeCount ||
            constant.count > RigNodeContext::MaxArrayCount ||
            (!constant.isArray && constant.count != 1)) {
            return Corrupt();
        }

        const RigValueLayout layout = RigValueLayoutOf(constant.type);
        // 수로 적을 수 없는 타입의 배열은 비어 있다. 작은 파일이 큰 배열이 되지 않는다.
        if (layout.numberCount == 0 && constant.isArray && constant.count != 0) {
            return Corrupt();
        }

        const uint64 numberCount = static_cast<uint64>(constant.count) * layout.numberCount;
        // 여러 상수가 같은 수를 가리킬 수 있다. 작은 파일이 큰 메모리가 되지 않게 합도 본다.
        readNumbers += numberCount;
        if (constant.firstNumber + numberCount > tables_.numbers.Size() ||
            readNumbers > RigProgramLimits::Numbers) {
            return Corrupt();
        }

        Place place;
        place.isArray = constant.isArray;
        place.location.type = constant.type;
        if (constant.isArray) {
            if (auto linked = LinkConstantArray(constant, place); !linked) {
                return linked;
            }
        } else {
            bytes = AlignUp(bytes, layout.alignment);
            place.location.home = RigProgram::Home::Constants;
            place.location.offset = static_cast<uint32>(bytes);
            bytes += layout.size;
        }

        (void)constantPlaces_.TryPushBack(place);
    }

    if (auto resized = program_.constants_.TryResize((bytes + sizeof(Block) - 1) / sizeof(Block));
        !resized) {
        return resized;
    }

    uint8* const block = static_cast<uint8*>(static_cast<void*>(program_.constants_.Data()));
    for (usize index = 0; index < constantPlaces_.Size(); ++index) {
        const Place& place = constantPlaces_[index];
        if (place.isArray) {
            continue;
        }

        const Span<const double> numbers(tables_.numbers.Data() +
                                             tables_.constants[index].firstNumber,
                                         RigValueLayoutOf(place.location.type).numberCount);
        if (!ReadRigValue(place.location.type, numbers, tables_.names,
                          block + place.location.offset)) {
            return Corrupt();
        }
    }

    return Result<void>::Success();
}

Result<void> RigProgramLinker::LinkWorks() noexcept {
    if (auto reserved = workPlaces_.TryReserve(tables_.works.Size()); !reserved) {
        return reserved;
    }

    for (const RigProgramWork& work : tables_.works) {
        Place place;
        if (auto placed = PlaceValue(work.type, work.isArray, RigProgram::NoIndex, place);
            !placed) {
            return placed;
        }

        (void)workPlaces_.TryPushBack(place);
    }

    return Result<void>::Success();
}

Result<void> RigProgramLinker::LinkVariables() noexcept {
    if (auto reserved = variablePlaces_.TryReserve(tables_.variables.Size()); !reserved) {
        return reserved;
    }

    firstVariableByte_ = instanceBytes_;
    firstVariableArray_ = static_cast<uint32>(program_.instanceArrays_.Size());
    HashMap<Name, uint32> used(allocator_);
    uint64 initialNumbers = 0;
    for (const RigProgramVariable& variable : tables_.variables) {
        if (!variable.name.IsValid() || variable.name.IsNone() || used.Contains(variable.name) ||
            variable.initial >= constantPlaces_.Size()) {
            return Corrupt();
        }

        const Place& initial = constantPlaces_[variable.initial];
        if (initial.location.type != variable.type || initial.isArray != variable.isArray) {
            return Corrupt();
        }

        // 변수마다 처음 내용의 사본을 갖는다.
        initialNumbers += static_cast<uint64>(tables_.constants[variable.initial].count) *
                          RigValueLayoutOf(variable.type).numberCount;
        if (initialNumbers > RigProgramLimits::Numbers) {
            return Corrupt();
        }

        Place place;
        if (auto placed = PlaceValue(variable.type, variable.isArray, variable.initial, place);
            !placed) {
            return placed;
        }

        (void)variablePlaces_.TryPushBack(place);
        if (auto inserted = used.Insert(variable.name, 0u); !inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        const RigProgram::Variable linked{variable.name, variable.type, variable.isArray,
                                          variable.isPublic, place.location.offset};
        if (auto added = program_.variables_.TryPushBack(linked); !added) {
            return added;
        }
    }

    // Element 상수는 인스턴스에 사본을 둔다. 찾은 번호를 적어 두는 자리다.
    for (uint32 index = 0; index < constantPlaces_.Size(); ++index) {
        Place& place = constantPlaces_[index];
        if (place.isArray || place.location.type != RigValueType::Element) {
            continue;
        }

        Place copy;
        if (auto placed = PlaceValue(RigValueType::Element, false, index, copy); !placed) {
            return placed;
        }

        // 처음 내용을 채운 뒤에 사본을 가리키게 한다.
        initials_.Last().constant = index;
    }

    return Result<void>::Success();
}

Result<void> RigProgramLinker::FillInstanceImage() noexcept {
    if (auto resized =
            program_.instanceImage_.TryResize((instanceBytes_ + sizeof(Block) - 1) / sizeof(Block));
        !resized) {
        return resized;
    }

    uint8* const image = static_cast<uint8*>(static_cast<void*>(program_.instanceImage_.Data()));
    const uint8* const constants =
        static_cast<const uint8*>(static_cast<const void*>(program_.constants_.Data()));
    for (const Initial& initial : initials_) {
        FillRigValueDefaults(initial.type, image + initial.offset, 1);
        if (initial.constant != RigProgram::NoIndex) {
            platform::MemoryCopy(image + initial.offset,
                                 constants + constantPlaces_[initial.constant].location.offset,
                                 RigValueLayoutOf(initial.type).size);
        }
    }

    // 사본은 작업과 변수 뒤에 상수의 차례로 있다.
    usize next = initials_.Size();
    for (usize index = constantPlaces_.Size(); index != 0; --index) {
        Place& place = constantPlaces_[index - 1];
        if (!place.isArray && place.location.type == RigValueType::Element) {
            --next;
            place.location.home = RigProgram::Home::Instance;
            place.location.offset = initials_[next].offset;
        }
    }

    return Result<void>::Success();
}

bool RigProgramLinker::FindPlace(RigOperand operand, bool isWritten, Place& place) const noexcept {
    const Array<Place>* places = nullptr;
    switch (operand.Table()) {
    case RigOperandTable::Constant:
        places = isWritten ? nullptr : &constantPlaces_;
        break;
    case RigOperandTable::Work:
        places = &workPlaces_;
        break;
    case RigOperandTable::Variable:
        places = &variablePlaces_;
        break;
    case RigOperandTable::None:
        break;
    }

    if (places == nullptr || operand.Index() >= places->Size()) {
        return false;
    }

    place = (*places)[operand.Index()];
    return true;
}

Result<void> RigProgramLinker::ReadSettings(const RigProgramNode& source,
                                            RigProgram::Node& node) noexcept {
    const RigNodeType& type = node.registered.type;
    if (type.properties == nullptr) {
        return source.properties.IsEmpty() ? Result<void>::Success() : Corrupt();
    }

    auto properties = OpenRigNodeProperties(type, source.properties, allocator_);
    if (!properties) {
        return PropertyFailure(properties.Error());
    }

    if (type.readSettings == nullptr) {
        return Result<void>::Success();
    }

    auto memory = program_.settings_.TryAllocate(type.settingsSize, type.settingsAlign);
    if (!memory) {
        return Result<void>::Failure(memory.Error());
    }

    RigSettingsReader reader(properties.Value(), names_, program_.settings_);
    if (auto read = type.readSettings(reader, memory.Value()); !read) {
        return PropertyFailure(read.Error());
    }

    node.settings = memory.Value();
    return Result<void>::Success();
}

Result<void> RigProgramLinker::LinkNodes() noexcept {
    if (auto reserved = program_.nodes_.TryReserve(tables_.nodes.Size()); !reserved) {
        return reserved;
    }

    for (const RigProgramNode& source : tables_.nodes) {
        const RegisteredRigNode* const registered = registry_.Find(source.key);
        if (registered == nullptr) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        if (registered->type.version != source.version) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        RigProgram::Node node;
        node.registered = *registered;
        if (auto read = ReadSettings(source, node); !read) {
            return read;
        }

        (void)program_.nodes_.TryPushBack(Move(node));
    }

    return usedNodes_.TryResize(tables_.nodes.Size());
}

bool RigProgramLinker::IsPlaceShared(const RigProgram::Node& node, const Location& location,
                                     bool isWritten) const noexcept {
    const auto isSame = [&](const Location& other) noexcept {
        return other.home == location.home && other.offset == location.offset;
    };
    for (usize index = node.firstOutput; index < program_.outputs_.Size(); ++index) {
        if (isSame(program_.outputs_[index].location)) {
            return true;
        }
    }

    for (usize index = node.firstInput; isWritten && index < program_.inputs_.Size(); ++index) {
        if (isSame(program_.inputs_[index])) {
            return true;
        }
    }

    return false;
}

Result<void> RigProgramLinker::LinkCall(RigInstruction& instruction) noexcept {
    const uint32 index = instruction.first;
    if (index >= program_.nodes_.Size() || usedNodes_[index]) {
        return Corrupt();
    }

    usedNodes_[index] = true;
    const RigProgramNode& source = tables_.nodes[index];
    RigProgram::Node& node = program_.nodes_[index];
    const RigNodeType& type = node.registered.type;
    if (auto collected = CollectRigNodePins(type, source.properties, allocator_, pins_);
        !collected) {
        return PropertyFailure(collected.Error());
    }

    node.firstInput = static_cast<uint32>(program_.inputs_.Size());
    node.firstOutput = static_cast<uint32>(program_.outputs_.Size());
    bool isAnyAllowed = false;
    for (const RigValueType allowed : type.anyTypes) {
        isAnyAllowed = isAnyAllowed || allowed == source.anyType;
    }

    uint64 next = instruction.second;
    for (const RigNodePin& pin : pins_.View()) {
        if (pin.kind == RigPinKind::Execution) {
            continue;
        }

        const bool isAny = pin.kind == RigPinKind::Any;
        const bool isInput = pin.direction == RigPinDirection::Input;
        Place place;
        if (next >= tables_.operands.Size() || (isAny && !isAnyAllowed) ||
            !FindPlace(tables_.operands[static_cast<usize>(next)], !isInput, place) ||
            place.isArray != pin.isArray ||
            place.location.type != (isAny ? source.anyType : pin.type)) {
            return Corrupt();
        }

        ++next;
        // 결과를 쓰는 동안 읽는 값이 바뀌거나 배열이 옮겨지지 않도록, 쓰는 자리는 한 노드에서 한
        // 번만 나온다.
        if (IsPlaceShared(node, place.location, !isInput)) {
            return Corrupt();
        }

        auto added = isInput ? program_.inputs_.TryPushBack(place.location)
                             : program_.outputs_.TryPushBack(RigProgram::Output{
                                   place.location, pin.direction == RigPinDirection::Output});
        if (!added) {
            return added;
        }
    }

    node.inputCount = static_cast<uint32>(program_.inputs_.Size()) - node.firstInput;
    node.outputCount = static_cast<uint32>(program_.outputs_.Size()) - node.firstOutput;
    // 상태의 자리와 RigNodeContext::Iteration이 차례의 번호를 쓴다.
    for (uint32 loop = 0; loop < openLoopCount_; ++loop) {
        RigProgram::Loop& open = program_.loops_[openLoops_[loop].loop];
        open.needsSlice = open.needsSlice || type.stateSize != 0;
        open.needsDebugSlice = open.needsDebugSlice || type.isDebug;
    }

    if (type.stateSize == 0) {
        return Result<void>::Success();
    }

    node.state = static_cast<uint32>(program_.states_.Size());
    return program_.states_.TryPushBack(RigProgram::State{type.stateSize, type.stateUse});
}

Result<void> RigProgramLinker::LinkCopies() noexcept {
    using Mode = RigProgram::CopyMode;
    if (auto reserved = program_.copies_.TryReserve(tables_.copies.Size()); !reserved) {
        return reserved;
    }

    for (const RigProgramCopy& copy : tables_.copies) {
        Place source;
        Place target;
        if (!FindPlace(copy.source, false, source) || !FindPlace(copy.target, true, target) ||
            source.isArray != target.isArray) {
            return Corrupt();
        }

        RigProgram::Copy linked;
        if (source.isArray) {
            if (source.location.type != target.location.type ||
                copy.sourceComponent != RigValueComponent::Whole ||
                copy.targetComponent != RigValueComponent::Whole) {
                return Corrupt();
            }

            linked.source = source.location;
            linked.target = target.location;
            linked.mode = Mode::Array;
            (void)program_.copies_.TryPushBack(linked);
            continue;
        }

        RigComponentLayout from;
        RigComponentLayout to;
        if (!FindRigValueComponent(source.location.type, copy.sourceComponent, from) ||
            !FindRigValueComponent(target.location.type, copy.targetComponent, to)) {
            return Corrupt();
        }

        linked.source = source.location;
        linked.source.offset += from.offset;
        linked.target = target.location;
        linked.target.offset += to.offset;
        if (from.type == to.type && from.isSinglePrecision == to.isSinglePrecision) {
            linked.mode = Mode::Bytes;
            linked.size = from.isSinglePrecision ? sizeof(float) : RigValueLayoutOf(from.type).size;
        } else if (from.type == RigValueType::Float && to.type == RigValueType::Float) {
            linked.mode = from.isSinglePrecision ? Mode::SingleToDouble : Mode::DoubleToSingle;
        } else if (from.type == RigValueType::Bool && to.type == RigValueType::Int) {
            linked.mode = Mode::BoolToInt;
        } else if (from.type == RigValueType::Bool && to.type == RigValueType::Float) {
            linked.mode = to.isSinglePrecision ? Mode::BoolToSingle : Mode::BoolToFloat;
        } else if (from.type == RigValueType::Int && to.type == RigValueType::Float) {
            linked.mode = to.isSinglePrecision ? Mode::IntToSingle : Mode::IntToFloat;
        } else if (from.type == RigValueType::Quaternion && to.type == RigValueType::Rotator) {
            linked.mode = Mode::QuaternionToRotator;
        } else if (from.type == RigValueType::Rotator && to.type == RigValueType::Quaternion) {
            linked.mode = Mode::RotatorToQuaternion;
        } else {
            return Corrupt();
        }

        (void)program_.copies_.TryPushBack(linked);
    }

    return Result<void>::Success();
}

Result<void> RigProgramLinker::LinkLoops() noexcept {
    if (auto reserved = program_.loops_.TryReserve(tables_.loops.Size()); !reserved) {
        return reserved;
    }

    for (const RigProgramLoop& loop : tables_.loops) {
        Place source;
        if (!FindPlace(loop.source, false, source) ||
            (!source.isArray && source.location.type != RigValueType::Int)) {
            return Corrupt();
        }

        // 없는 결과는 건너뛰고, 있으면 타입을 본다.
        bool isValid = true;
        const auto place = [&](RigOperand operand, RigValueType type, Location& location) noexcept {
            if (operand.IsNone()) {
                return false;
            }

            Place found;
            isValid = isValid && FindPlace(operand, true, found) && !found.isArray &&
                      found.location.type == type;
            location = found.location;
            return true;
        };
        RigProgram::Loop linked;
        linked.source = source.location;
        linked.isArray = source.isArray;
        linked.hasIndex = place(loop.index, RigValueType::Int, linked.index);
        linked.hasRatio = place(loop.ratio, RigValueType::Float, linked.ratio);
        linked.hasElement = place(loop.element, source.location.type, linked.element);
        if (!isValid || (linked.hasElement && !source.isArray)) {
            return Corrupt();
        }

        (void)program_.loops_.TryPushBack(linked);
    }

    return usedLoops_.TryResize(tables_.loops.Size());
}

} // namespace rocks

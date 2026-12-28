#pragma once

#include <Base/Types.h>
#include <ControlRig/RigNodePinList.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRig/RigProgram.h>
#include <ControlRig/RigProgramLimits.h>
#include <ControlRig/RigProgramTables.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>

namespace rocks {

// RigProgramTables를 검사하면서 RigProgram을 채운다(Docs/Design/ControlRig 7.3절). 실행기가 확인
// 없이 읽어도 안전하도록 표의 모든 수를 확인한다.
class RigProgramLinker {
public:
    RigProgramLinker(const RigProgramTables& tables, const RigNodeRegistry& registry,
                     NamePool& names, RigProgram& program) noexcept;

    Result<void> Link() noexcept;

private:
    using Block = RigProgram::Block;
    using Location = RigProgram::Location;

    // 피연산자 하나를 찾은 것이다.
    struct Place {
        Location location;
        bool isArray = false;
    };

    // 인스턴스의 블록에 있는 값의 처음 내용이다. constant가 없으면 타입의 기본값이다.
    struct Initial {
        uint32 offset = 0;
        RigValueType type = RigValueType::Float;
        uint32 constant = RigProgram::NoIndex;
    };

    // 검사하는 중인 반복이다.
    struct OpenLoop {
        uint32 begin = 0;
        uint32 end = 0;
        uint32 loop = 0;
    };

    bool AreSizesValid() const noexcept;
    Result<void> LinkConstants() noexcept;
    Result<void> LinkConstantArray(const RigProgramConstant& constant, Place& place) noexcept;
    Result<void> LinkWorks() noexcept;
    Result<void> LinkVariables() noexcept;
    Result<void> FillInstanceImage() noexcept;
    Result<void> LinkEvents() noexcept;
    Result<void> LinkNodes() noexcept;
    Result<void> ReadSettings(const RigProgramNode& source, RigProgram::Node& node) noexcept;
    Result<void> LinkCopies() noexcept;
    Result<void> LinkLoops() noexcept;
    Result<void> LinkInstructions() noexcept;
    Result<void> LinkInstruction(uint32 index, uint32 event) noexcept;
    Result<void> LinkCall(RigInstruction& instruction) noexcept;
    // 이 노드가 이미 쓰는 자리이거나, 쓸 자리를 이미 읽는지다.
    bool IsPlaceShared(const RigProgram::Node& node, const Location& location,
                       bool isWritten) const noexcept;
    Result<void> OpenLoopAt(uint32 index, const RigProgram::Event& event) noexcept;
    Result<void> AddCondition(uint32& operand, bool isSwitch) noexcept;
    bool AreJumpsValid(uint32 index, const RigProgram::Event& event) noexcept;
    bool AreEventCallsValid() noexcept;
    // RigProgram::ChangesWithoutInput를 정한다.
    Result<void> FindChanges() noexcept;
    // 이 자리가 변수인지다.
    bool IsVariable(const Location& location) const noexcept;
    // 프레임이 지난 것만으로 다른 결과를 남기는 명령인지다.
    bool ChangesByItself(const RigInstruction& instruction) const noexcept;

    // 인스턴스의 블록이나 배열 표에 자리를 잡는다.
    Result<void> PlaceValue(RigValueType type, bool isArray, uint32 constant,
                            Place& place) noexcept;
    // 거짓이면 가리킬 수 없는 피연산자다.
    bool FindPlace(RigOperand operand, bool isWritten, Place& place) const noexcept;

    const RigProgramTables& tables_;
    const RigNodeRegistry& registry_;
    NamePool& names_;
    RigProgram& program_;
    Allocator& allocator_;
    Array<Place> constantPlaces_;
    Array<Place> workPlaces_;
    Array<Place> variablePlaces_;
    Array<Initial> initials_;
    // 명령마다 그것을 둘러싼 가장 안쪽 LoopBegin의 번호다.
    Array<uint32> owners_;
    Array<bool> usedNodes_;
    Array<bool> usedLoops_;
    Array<uint32> eventDepths_;
    RigNodePinList pins_;
    OpenLoop openLoops_[RigProgramLimits::LoopDepth];
    uint32 openLoopCount_ = 0;
    uint64 instanceBytes_ = 0;
    // 인스턴스의 블록과 배열 표에서 변수가 시작하는 곳이다. 작업이 그 앞에 있다.
    uint64 firstVariableByte_ = 0;
    uint32 firstVariableArray_ = 0;
    // JumpTable들이 쓰는 항목의 합이다.
    uint64 jumpEntries_ = 0;
};

} // namespace rocks

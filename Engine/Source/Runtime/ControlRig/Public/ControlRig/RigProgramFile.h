#pragma once

#include <Base/Types.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRig/RigProgram.h>
#include <ControlRig/RigProgramTables.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>

// 프로그램의 바이트 형식이다(Docs/Design/ControlRig 8.3절).
namespace rocks {

// 표의 모양을 바꾸면 올린다. 쿠킹한 rig는 다시 컴파일해야 한다.
inline constexpr uint32 RigProgramFormatVersion = 1;

// 표를 바이트로 적는다. 같은 표는 같은 바이트다. out은 먼저 비운다. 표의 뜻은 보지 않는다.
//
// 오류: 표가 RigProgramLimits보다 큼 CapacityExceeded, names에 없는 이름은 NamePool::Acquire의
// 오류, 할당 실패.
ROCKS_CONTROLRIG_API Result<void> WriteRigProgram(const RigProgramTables& tables, NamePool& names,
                                                  Array<uint8>& out) noexcept;

// 바이트에서 읽은 표다. 모양만 본다: 앞 글자, 형식 버전, 개수의 상한, 종류를 적은 수의 범위. 뜻은
// RigProgram::Link가 본다.
//
// 사용 예:
//   RigProgramFile file(allocator);
//   if (auto read = file.Read(bytes, names); !read) { return read; }
//   auto linked = program.Link(file.Tables(), EngineRigNodes(), names);
class ROCKS_CONTROLRIG_API RigProgramFile {
public:
    explicit RigProgramFile(Allocator& allocator) noexcept;

    // 앞의 내용은 지운다. 노드의 키와 속성은 bytes를 가리키므로 Tables를 쓰는 동안 bytes가 있어야
    // 한다.
    //
    // 오류: 형식 버전이 다름 Unsupported, 그 밖의 잘못된 바이트 CorruptData, 이름이나 할당의 오류.
    // 실패하면 비어 있다.
    Result<void> Read(Span<const uint8> bytes, NamePool& names) noexcept;

    RigProgramTables Tables() const noexcept;

private:
    friend class RigProgramFileReader;

    void Clear() noexcept;

    Array<RigInstruction> instructions_;
    Array<RigOperand> operands_;
    Array<RigProgramConstant> constants_;
    Array<double> numbers_;
    Array<Name> names_;
    Array<RigProgramWork> works_;
    Array<RigProgramVariable> variables_;
    Array<RigProgramNode> nodes_;
    Array<RigProgramCopy> copies_;
    Array<RigProgramJump> jumps_;
    Array<RigProgramLoop> loops_;
    Array<RigProgramEvent> events_;
};

// bytes를 읽고 연결한 프로그램이다. bytes는 이 호출 동안만 있으면 된다. 게임 스레드에서 부른다.
// 오류: RigProgramFile::Read와 RigProgram::Link의 오류, 할당 실패.
ROCKS_CONTROLRIG_API Result<SharedPtr<const RigProgram>>
LoadRigProgram(Span<const uint8> bytes, const RigNodeRegistry& registry, NamePool& names,
               Allocator& allocator) noexcept;

} // namespace rocks

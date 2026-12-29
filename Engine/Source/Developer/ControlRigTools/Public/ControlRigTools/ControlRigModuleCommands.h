#pragma once

#include <Base/Compiler.h>
#include <ControlRig/RigElementKey.h>
#include <ControlRigTools/ControlRigModuleChange.h>
#include <ControlRigTools/ControlRigModuleEditContext.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

// 조립 rig의 모듈을 고치는 명령들이다(Docs/Design/ControlRig 18.10절).
//
// - rig는 ControlRig의 handle이고, 이미 읽으려고 빌렸어도 된다. 다만 저장하는 중이면 Busy다.
// - 고친 뒤 쓸 수 없게 된 연결, 값, 변수 잇기는 저절로 빼고 result에 적는다. 고치기 전부터 있던
//   잘못은 그대로 둔다.
// - 실패하면 에셋은 그대로이고 result는 비어 있다. 고친 뒤에는 다시 컴파일해야 한다.
// - 커넥터를 잇는 명령은 rig를 만들어 보므로, rig와 모듈 rig들이 컴파일되어 있고 목록에 오류가
//   없어야 한다. 아니면 NotReady다. FindControlRigConnectorTargets와 같다. 고치고 다시 컴파일하지
//   않은 rig는 알아내지 못하고 앞에 컴파일한 그래프로 본다. 부르기 전에 고친 rig를 컴파일한다.
// - 모든 명령의 오류: 모듈이 없음 NotFound, rig의 요소에 잘못이 있음 InvalidArgument, OutOfMemory,
//   이름 풀의 오류. 스레드: rig의 소유 스레드.
//
// 사용 예:
//   ControlRigModuleEditResult result(allocator);
//   const ControlRigModuleEditContext context{registry, access, names};
//   const RigElementKey chest{RigElementKind::Socket, chestName};
//   if (auto added = AddControlRigModule(context, rig, armRig, armName, chest, result); !added) {
//       return added;
//   }
//
//   for (const ControlRigModuleChange& change : result.changes) { ShowChange(change); }

// moduleRig를 새 모듈로 더한다. 이름이 이미 있으면 번호를 붙이고, 비어 있으면 "Module"이다. 고른
// 이름은 result.module이다. target의 이름이 비어 있지 않으면 기본 커넥터를 거기에 잇고 나머지를
// 저절로 잇는다. 비어 있으면 잇지 않은 뿌리 모듈이다.
//
// 오류: 모듈 rig가 없음 NotFound, 커넥터가 없는 rig이거나 조립 rig이거나 rig 자신이거나 이름에
// '/'가 있거나 target에 이을 수 없음 InvalidArgument, 바탕의 요소와 이름이 같아짐 AlreadyExists,
// 모듈이 RigHierarchy::MaxModules보다 많아지거나 이름이 너무 길어짐 CapacityExceeded, NotReady.
ROCKS_CONTROLRIGTOOLS_API Result<void>
AddControlRigModule(const ControlRigModuleEditContext& context, ObjectHandle rig,
                    ObjectHandle moduleRig, Name name, const RigElementKey& target,
                    ControlRigModuleEditResult& result) noexcept;

// 커넥터 하나를 targets에 잇는다. 앞에 이은 것은 바뀐다. 기본 커넥터면 이은 요소의 모듈을 부모로
// 삼고(바탕의 요소면 부모는 그대로다) 나머지 커넥터를 저절로 잇는다. 뒤에 도는 모듈이 Import
// Bones로 만드는 본이면, 이어지도록 모듈을 뿌리의 끝으로 옮기고 알린다.
//
// 오류: 커넥터가 없음 NotFound, targets가 비었거나 겹치거나 이을 수 없는 것이 있거나 하나만 잇는
// 커넥터에 여럿임 InvalidArgument, NotReady, CapacityExceeded(만들기가 명령의 한도에 걸렸다).
ROCKS_CONTROLRIGTOOLS_API Result<void>
ConnectControlRigModule(const ControlRigModuleEditContext& context, ObjectHandle rig, Name module,
                        Name connector, Span<const RigElementKey> targets,
                        ControlRigModuleEditResult& result) noexcept;

// 기본 커넥터를 이은 모듈의 나머지 커넥터를 저절로 잇는다(18.8절). 이미 이은 것은 아직 이을 수
// 있거나 지금 만들어지지 않는 요소면 그대로다. 기본 커넥터를 잇지 않았으면 아무 일도 하지 않는다.
// 오류: NotReady, CapacityExceeded.
ROCKS_CONTROLRIGTOOLS_API Result<void>
AutoConnectControlRigModule(const ControlRigModuleEditContext& context, ObjectHandle rig,
                            Name module, ControlRigModuleEditResult& result) noexcept;

// 커넥터 하나를 끊는다. 기본 커넥터면 그 모듈의 연결을 모두 끊고 뿌리로 옮긴다. 이은 것이 없으면
// 아무 일도 하지 않는다. 오류: 커넥터가 없음 NotFound.
ROCKS_CONTROLRIGTOOLS_API Result<void>
DisconnectControlRigModule(const ControlRigModuleEditContext& context, ObjectHandle rig,
                           Name module, Name connector,
                           ControlRigModuleEditResult& result) noexcept;

// 모듈과 자손을 뺀다. 남은 모듈이 뺀 것에 이은 연결과 변수 잇기도 끊는다.
ROCKS_CONTROLRIGTOOLS_API Result<void>
RemoveControlRigModule(const ControlRigModuleEditContext& context, ObjectHandle rig, Name module,
                       ControlRigModuleEditResult& result) noexcept;

// 모듈을 자손과 함께 parent의 아래로 옮긴다. parent가 비면 뿌리다. 같은 부모의 모듈 before의 바로
// 앞에 놓고, 비면 맨 뒤다. 차례만 바꿀 때는 지금 부모를 준다. 뒤에 돌게 된 모듈에 이은 연결을
// 끊는다.
//
// 오류: parent나 before가 없음 NotFound, parent가 자기나 자손임 CycleDetected, before가 자기이거나
// parent의 자식이 아님 InvalidArgument.
ROCKS_CONTROLRIGTOOLS_API Result<void>
MoveControlRigModule(const ControlRigModuleEditContext& context, ObjectHandle rig, Name module,
                     Name parent, Name before, ControlRigModuleEditResult& result) noexcept;

// 모듈의 이름을 바꾸고, 이 에셋에서 옛 이름을 적은 곳을 모두 고친다: 자식의 부모, 연결, 변수
// 잇기, 모듈에 준 값, 바탕의 변수와 요소의 메타데이터에 든 요소. 대소문자만 바꿔도 된다. 게임과
// 다른 에셋이 적은 이름은 고치지 못한다.
//
// 오류: 이름이 이미 있거나 바탕의 요소와 이름이 같아짐 AlreadyExists, 이름이 비었거나 '/'가 있음
// InvalidArgument, 이름이 너무 길어짐 CapacityExceeded.
ROCKS_CONTROLRIGTOOLS_API Result<void>
RenameControlRigModule(const ControlRigModuleEditContext& context, ObjectHandle rig, Name module,
                       Name name, ControlRigModuleEditResult& result) noexcept;

// 모듈의 rig를 바꾼다. 새 rig에 맞는 값, 변수 잇기, 연결만 지킨다. 연결은 이을 수 있는지도 다시
// 본다. 지금 만들어지지 않는 요소에 이은 것은 둔다. 컴파일되지 않은 rig가 있거나 목록에 전부터 있던
// 오류가 남아 있으면 커넥터가 있는지만 본다.
//
// 오류: 모듈 rig가 없음 NotFound, 커넥터가 없는 rig이거나 조립 rig이거나 rig 자신임
// InvalidArgument, 바탕의 요소와 이름이 같아짐 AlreadyExists, 이름이 너무 길어짐
// CapacityExceeded.
ROCKS_CONTROLRIGTOOLS_API Result<void>
ReplaceControlRigModule(const ControlRigModuleEditContext& context, ObjectHandle rig, Name module,
                        ObjectHandle moduleRig, ControlRigModuleEditResult& result) noexcept;

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks

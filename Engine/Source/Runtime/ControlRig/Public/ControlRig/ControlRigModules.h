#pragma once

#include <ControlRig/ControlRigModuleData.h>
#include <ControlRig/ControlRigModuleProblem.h>
#include <ControlRig/ControlRigModuleRig.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>

namespace rocks {

class ControlRig;
class ControlRigModuleRigs;
class RigHierarchy;
class RigNodeRegistry;

// ReadControlRigModules의 입력이다. 모두 부르는 동안 살아 있어야 한다.
struct ControlRigModulesInput {
    // 조립 rig다. 모듈의 목록은 보지 않는다.
    const ControlRig& rig;
    // 읽을 모듈의 목록이다. rig의 것이거나 편집기가 넣으려는 것이다.
    const ControlRigModuleRigs& modules;
    // rig의 요소로 만든 계층이다. 모듈의 요소는 없다.
    const RigHierarchy& hierarchy;
    // rig 자신의 변수다.
    Span<const ControlRigModuleRig::Variable> variables;
    NamePool& names;
    // 있으면 모듈 rig의 프로그램을 연결한다. 없으면 프로그램 대신 편집기의 변수 목록을 본다.
    // 저장하거나 쿠킹할 때 모듈 rig의 프로그램이 낡았어도 검사할 수 있다.
    const RigNodeRegistry* nodes = nullptr;
};

// 조립 rig의 모듈들을 도는 차례로 out에 담는다(Docs/Design/ControlRig 18.5·18.6절). 저장, 쿠킹,
// 로드가 이 하나를 쓰므로 규칙이 같다. problems에는 경고까지 모두 담는다. 두 배열의 앞 내용은
// 지운다.
//
// 오류: 오류인 잘못이 있으면 InvalidArgument, OutOfMemory, 이름 풀의 오류. 실패하면 out은 비어
// 있다. 스레드: rig의 소유 스레드.
ROCKS_CONTROLRIG_API Result<void>
ReadControlRigModules(const ControlRigModulesInput& input, Array<ControlRigModuleData>& out,
                      Array<ControlRigModuleProblem>& problems) noexcept;

} // namespace rocks

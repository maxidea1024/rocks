#pragma once

#include <Base/Types.h>
#include <ControlRig/ControlRigEventTarget.h>
#include <ControlRig/ControlRigModuleData.h>
#include <ControlRig/ControlRigModuleProblem.h>
#include <ControlRig/ControlRigModuleRig.h>
#include <ControlRig/RigConnections.h>
#include <ControlRig/RigHierarchy.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRig/RigProgram.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {

class ControlRig;
class ControlRigModuleRigs;

// rig 에셋 하나를 실행하는 데 필요한 자료다(Docs/Design/ControlRig 8.2절). 에셋 객체를 쥐지 않고,
// 만든 뒤 바꾸지 않으며, 같은 rig를 쓰는 캐릭터가 함께 쓴다.
struct ROCKS_CONTROLRIG_API ControlRigData {
    explicit ControlRigData(Allocator& allocator) noexcept
        : hierarchy(allocator), skeletonBones(allocator), connections(allocator),
          modules(allocator) {
    }

    // --- 변수 ---
    //
    // 조립 rig면 모든 모듈의 변수를 하나로 센다. 자기 변수가 앞이고, 모듈의 것은 도는 차례다.
    // 모듈의 변수의 이름은 앞에 모듈의 이름이 붙는다. 예: arm_l/speed

    uint32 VariableCount() const noexcept;
    // 번호는 VariableCount()보다 작다.
    ControlRigModuleRig::Variable Variable(uint32 variable) const noexcept;
    // 없으면 RigProgram::NoIndex다.
    uint32 FindVariable(Name name) const noexcept;
    // 변수를 가진 모듈이다. 자기 변수면 RigHierarchy::NoModule이다.
    uint32 ModuleOfVariable(uint32 variable) const noexcept;
    // 다른 변수에서 값을 받는지다. 이벤트를 돌 때마다 덮이므로 밖에서 써도 남지 않는다.
    bool ReceivesValue(uint32 variable) const noexcept;
    // 밖에서 값을 줄 수 있는지다: 공개 변수이고 다른 변수에서 받지 않는다.
    bool IsSettable(uint32 variable) const noexcept;

    // --- 이벤트 ---

    // text가 부르는 Named 이벤트다. 이벤트의 이름이면 그것을 가진 것이 모두 돌고, `모듈/이벤트`면
    // 그 모듈만 돈다. 없으면 IsFound가 거짓이다. 이름을 새로 만들지 않는다.
    //
    // 사용 예:
    //   if (const auto wave = rig.Rig().FindEvent("arm_l/Wave"); wave.IsFound()) {
    //       (void)rig.Execute(wave, input);
    //   }
    ControlRigEventTarget FindEvent(StringView text) const noexcept;
    ControlRigEventTarget FindEvent(Name name) const noexcept;

    // 입력, 변수, 컨트롤이 그대로여도 Forward의 결과가 달라질 수 있는지다
    // (RigProgram::ChangesWithoutInput). 모듈 하나라도 그러면 참이다.
    bool ChangesWithoutInput() const noexcept;

    // 자료를 읽은 에셋이다. 로그에 쓴다.
    AssetId asset;

    // 처음 자세의 계층이다. CopyFrom으로 사본을 만들어 쓴다. 변환을 읽는 함수는 안의 값을 고치므로
    // 이것을 직접 읽지 않는다. CopyFrom은 여러 스레드에서 함께 해도 된다.
    RigHierarchy hierarchy;

    // 스켈레톤에서 가져온 본의 번호다. 메시에 없으면 알릴 만한 것이다.
    Array<uint32> skeletonBones;

    // 조립 rig면 변수만 있고 이벤트가 없다.
    SharedPtr<const RigProgram> program;

    // 모듈 rig를 혼자 돌릴 때 커넥터가 이은 것이다(ControlRigConnector::previewTargets).
    RigConnections connections;

    // 조립 rig의 모듈이다. 도는 차례다. 보통 rig와 모듈 rig는 비어 있다.
    Array<ControlRigModuleData> modules;

private:
    // `모듈/이벤트`만 찾는다.
    ControlRigEventTarget FindModuleEvent(StringView text) const noexcept;
};

// rig에서 out을 만든다.
//
// 사용 예:
//   ControlRigData data(allocator);
//   if (auto read = ReadControlRigData(rig, names, data); !read) { return read; }
//   RigHierarchy hierarchy(allocator);
//   if (auto copied = hierarchy.CopyFrom(data.hierarchy); !copied) { return copied; }
//   RigProgramRunner runner(allocator);
//   if (auto created = runner.Create(*data.program, hierarchy); !created) { return created; }
//
// 오류: 프로그램이 비어 있음(컴파일하지 않음) NotReady, BuildRigHierarchy와 LoadRigProgram의 오류.
// 고칠 수 있는 까닭은 로그로 남긴다. 실패하면 out은 그대로다. 스레드: 게임 스레드.
//
// 조립 rig면 modules에 모듈 rig들을 연 것을 준다. 모듈 하나라도 읽지 못하면 InvalidArgument다.
// 다리가 빠진 채 도는 캐릭터를 만들지 않는다. 없는 커넥터나 변수를 적은 것처럼 그 항목만 쓰지 않는
// 잘못은 경고로 남기고 읽는다. moduleProblems가 있으면 모듈 목록의 잘못을 로그 대신 거기에 담는다.
// 편집기가 고치는 중인 목록을 읽을 때 쓴다.
ROCKS_CONTROLRIG_API Result<void>
ReadControlRigData(const ControlRig& rig, NamePool& names, ControlRigData& out,
                   const RigNodeRegistry& nodes = EngineRigNodes(),
                   const ControlRigModuleRigs* modules = nullptr,
                   Array<ControlRigModuleProblem>* moduleProblems = nullptr) noexcept;

} // namespace rocks

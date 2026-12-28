#pragma once

#include <Base/Types.h>
#include <ControlRig/RigHierarchy.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRig/RigProgram.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Object/AssetId.h>

namespace rocks {

class ControlRig;

// rig 에셋 하나를 실행하는 데 필요한 자료다(Docs/Design/ControlRig 8.2절). 에셋 객체를 쥐지 않고,
// 만든 뒤 바꾸지 않으며, 같은 rig를 쓰는 캐릭터가 함께 쓴다.
struct ControlRigData {
    explicit ControlRigData(Allocator& allocator) noexcept
        : hierarchy(allocator), skeletonBones(allocator) {
    }

    // 자료를 읽은 에셋이다. 로그에 쓴다.
    AssetId asset;

    // 처음 자세의 계층이다. CopyFrom으로 사본을 만들어 쓴다. 변환을 읽는 함수는 안의 값을 고치므로
    // 이것을 직접 읽지 않는다. CopyFrom은 여러 스레드에서 함께 해도 된다.
    RigHierarchy hierarchy;

    // 스켈레톤에서 가져온 본의 번호다. 메시에 없으면 알릴 만한 것이다.
    Array<uint32> skeletonBones;

    SharedPtr<const RigProgram> program;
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
ROCKS_CONTROLRIG_API Result<void>
ReadControlRigData(const ControlRig& rig, NamePool& names, ControlRigData& out,
                   const RigNodeRegistry& nodes = EngineRigNodes()) noexcept;

} // namespace rocks

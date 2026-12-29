#pragma once

#include <Base/Compiler.h>
#include <ControlRig/RigAxis.h>
#include <ControlRigTools/ControlRigModuleChange.h>
#include <ControlRigTools/ControlRigModuleEditContext.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

struct ControlRigModuleMirrorOptions {
    // 이름에서 찾아 바꿀 글자다. 대소문자를 구별한다. 예: "_l"과 "_r"
    StringView search;
    StringView replacement;
    // 거울에 수직인 축이다. 방향은 보지 않는다.
    RigAxis mirrorAxis = RigAxis::X;
    // 변환의 축 가운데 거울에 비친 방향이 아니라 오른손 좌표가 되게 정할 축이다.
    RigAxis flipAxis = RigAxis::Z;
};

// 모듈을 자손과 함께 거울에 비춰 베낀다(Docs/Design/ControlRig 18.10절). 새 모듈의 이름은
// result.module이고, 원래 것은 그대로다.
//
// - 이름의 글자를 바꾼다. 바뀌지 않거나 이미 있는 이름에는 번호를 붙인다.
// - 베낀 것들 사이의 연결과 변수 잇기는 베낀 것들을 가리킨다. 밖을 가리키는 것은 글자를 바꾼
//   이름이 있으면 그것이고, 없으면 그대로다. 받을 변수는 모듈과 변수의 이름을 함께 바꾼 것, 모듈만
//   바꾼 것, 변수만 바꾼 것의 차례로 찾는다. 여럿을 잇는 커넥터가 두 쪽을 모두 이었으면 그대로다.
// - 공개 변수 가운데 Vec3와 Transform인 것은 기본값까지 뒤집고 ValueMirrored로 알린다. 크기나
//   색을 담은 Vec3면 사람이 되돌린다. 다른 변수에서 받는 것과 뒤집어도 같은 것은 두고 알리지
//   않는다.
//
// 사용 예:
//   ControlRigModuleMirrorOptions options;
//   options.search = "_l";
//   options.replacement = "_r";
//   auto mirrored = MirrorControlRigModule(context, rig, armName, options, result);
//
// 오류: 모듈이 없음 NotFound, rig나 모듈 rig를 컴파일하지 않았거나 목록에 오류가 있음 NotReady,
// 모듈이나 명령이 너무 많거나 이름이 너무 길어짐 CapacityExceeded, 바탕의 요소와 이름이 같아짐
// AlreadyExists, 바꾼 이름에 '/'가 있음 InvalidArgument, OutOfMemory, 이름 풀의 오류. 실패하면
// 에셋은 그대로다. 스레드: rig의 소유 스레드.
ROCKS_CONTROLRIGTOOLS_API Result<void>
MirrorControlRigModule(const ControlRigModuleEditContext& context, ObjectHandle rig, Name module,
                       const ControlRigModuleMirrorOptions& options,
                       ControlRigModuleEditResult& result) noexcept;

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks

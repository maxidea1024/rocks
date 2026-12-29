#pragma once

#include <Base/Types.h>
#include <ControlRig/RigElementKey.h>

namespace rocks {

// 조립 rig를 만들면서 사람에게 알릴 일이다(Docs/Design/ControlRig 18.5·18.7절). 연결 한 번에 한
// 번만 알린다.
struct RigModuleNotice {
    enum class Kind : uint8 {
        // item은 커넥터다. 꼭 이어야 하는데 이은 것이 없거나 계층에 없다. 모듈이 돌지 않는다.
        Unconnected,
        // 만든 뒤에 잇는 커넥터가 그렇다. 모듈이 Construction까지만 돈다.
        UnconnectedLate,
        // item은 이미 있는 요소다. 모듈의 요소와 전체 이름이 같다. 모듈이 돌지 않는다.
        TakenName,
        // 요소가 RigHierarchy::MaxElements를 넘는다. 모듈이 돌지 않는다.
        TooManyElements,
        // item은 모듈의 본이다. 짧은 이름이 메시의 본과 같지만 메시를 움직이지 않는다.
        BoneNamedLikeMesh
    };

    Kind kind = Kind::Unconnected;
    uint32 module = 0;
    RigElementKey item;

    friend bool operator==(const RigModuleNotice&, const RigModuleNotice&) noexcept = default;
};

// 로그에 적을 영어 문장이다.
const char* DescribeRigModuleNotice(RigModuleNotice::Kind kind) noexcept;

} // namespace rocks

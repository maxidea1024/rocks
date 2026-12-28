#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

// User 객체 리더가 읽은 값이다(Docs/Design/Plume/09-DataPorts/09.15-Pu8f4ExportPort.ko.md 9.15.4절
// World 객체 값, PUD314).
// - handle: binding 공간과 같은 공간의 값(없거나 어긋나면 빈 handle).
// - wrongSpace: 빈 handle이 아닌 값이 다른 공간에 있었는가(읽는 쪽이 경고한다 — 조용히 버리지
//   않는다). 그 값은 stored다.
struct PlumeUserObjectValue {
    ObjectHandle handle;
    bool wrongSpace = false;
    ObjectHandle stored;
};

} // namespace rocks

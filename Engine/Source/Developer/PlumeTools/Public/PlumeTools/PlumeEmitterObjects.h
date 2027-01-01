#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

// 시스템 안 이미터와 그 버전 객체다(EnsurePlumeInnerEmitter — PlumeSystemAssembly.h의 결과).
struct PlumeEmitterObjects {
    ObjectHandle emitter;
    ObjectHandle version;
};

} // namespace rocks

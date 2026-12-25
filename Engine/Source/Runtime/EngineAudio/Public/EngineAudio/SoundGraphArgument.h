#pragma once

#include <Core/Memory/SharedPtr.h>
#include <SoundGraph/SoundGraphParameterValue.h>
#include <SoundGraph/SoundGraphTypes.h>

namespace rocks {

// SoundGraph 입력에 보낼 값 하나다. Float·Int·Bool·Time은 value에 다 들어가고 owner가 비어 있다.
// 문자열, 배열, clip, WaveTableBank는 owner가 내용을 쥐고 value가 그것을 가리킨다. owner는
// AudioEngineSubsystem::SharedValueAllocator로 만든다(제어 쪽이 마지막 참조를 놓을 수 있다).
struct SoundGraphArgument {
    soundgraph::SoundValue value;
    SharedPtr<const soundgraph::SoundGraphParameterValue> owner;
};

} // namespace rocks

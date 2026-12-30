#pragma once

#include <Tags/NativeTag.h>

// 확장 event의 태그다(Docs/Design/ModularGameplay 3.6절 — UE UGameFrameworkComponentManager의
// NAME_ReceiverAdded 등 다섯). 게임은 자기 태그를 정의해 SendExtensionEvent로 보내면 된다.
namespace rocks {

// AddReceiver가 그 클래스 단계의 컴포넌트를 붙인 뒤다("ActorExtension.ReceiverAdded").
ROCKS_DECLARE_TAG(ROCKS_MODULARGAMEPLAY_API, ExtensionReceiverAdded);
// RemoveReceiver가 그 단계의 컴포넌트를 떼도록 요청한 뒤다("ActorExtension.ReceiverRemoved").
ROCKS_DECLARE_TAG(ROCKS_MODULARGAMEPLAY_API, ExtensionReceiverRemoved);
// 새 처리기에 이미 있는 수신 Actor를 알린다("ActorExtension.ExtensionAdded").
ROCKS_DECLARE_TAG(ROCKS_MODULARGAMEPLAY_API, ExtensionHandlerAdded);
// 사라지는 처리기에 남은 수신 Actor를 알린다("ActorExtension.ExtensionRemoved").
ROCKS_DECLARE_TAG(ROCKS_MODULARGAMEPLAY_API, ExtensionHandlerRemoved);
// 엔진은 보내지 않는다. 게임이 "이 Actor는 확장할 준비가 됐다"를 알릴 때 함께 쓰는 이름이다
// ("ActorExtension.ActorReady").
ROCKS_DECLARE_TAG(ROCKS_MODULARGAMEPLAY_API, ExtensionActorReady);

} // namespace rocks

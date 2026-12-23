#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectAccessContext.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>

// Patch 호출 노드가 갖는 Patch 입력 기본값의 사본이다(Docs/Design/AudioSystem 3.60a.6절). 사본은
// SoundPatchPin::defaultValue의 SoundPinValue Record다. 갱신(쓰기), 핀 값 편집기(보이기), 핀
// 올리기(옮기기)가 함께 쓴다.
namespace rocks {

class ObjectRegistry;

} // namespace rocks

namespace rocks::soundgraph {

// pins마다의 사본 byte를 같은 순서로 out에 채운다(먼저 비운다). 출력, Audio·Trigger, 타입의 0인
// 기본값, 읽을 수 없는 입력 노드는 빈 byte다(속성 문제는 컴파일이 진단한다). 오류: 타입 조회,
// Record 저장, 할당 실패.
Result<void> CollectPatchPinDefaults(Span<const SoundPatchInterfacePin> pins,
                                     ObjectRegistry& registry, const ObjectAccessContext& access,
                                     Allocator& allocator, Array<Array<uint8>>& out) noexcept;

// patch를 부르는 노드의 속성 Record다: 에셋 id와 interface 사본(입력·출력, 기본값 포함). defaults는
// CollectPatchPinDefaults의 결과다(pins와 같은 순서). 오류: 타입 조회, Record 저장, 할당 실패.
Result<Array<uint8>> SavePatchCallProperties(Guid patch, Span<const SoundPatchInterfacePin> pins,
                                             Span<const Array<uint8>> defaults,
                                             ObjectRegistry& registry,
                                             const ObjectAccessContext& access,
                                             Allocator& allocator) noexcept;

// Patch 노드 node의 입력 핀 pin이 가진 사본이다(노드 속성 byte를 빌린다). 그 핀이 없거나 타입의
// 0이면 빈 Span이다. 오류: 속성을 읽을 수 없음.
Result<Span<const uint8>> FindPatchPinDefault(const nodegraph::GraphNode& node, StringView pin,
                                              Allocator& allocator) noexcept;

} // namespace rocks::soundgraph

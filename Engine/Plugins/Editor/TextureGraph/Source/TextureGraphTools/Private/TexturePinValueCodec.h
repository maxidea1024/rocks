#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphPinValue.h>
#include <NodeGraph/NodePropertyReader.h>
#include <TextureGraphTools/TextureGraphCatalog.h>
#include <TextureGraphTools/TextureNodePin.h>
#include <TextureGraphTools/TexturePinType.h>

// 핀 값과 저장 Record(TexturePinValue) 사이의 변환이다(Docs/Design/TextureGraph.ko.md 4.3절). 편집
// 화면(TextureGraphSchema)과 계산(TextureGraphEvaluator)이 같은 해석을 쓴다.
namespace rocks::texturegraph {

// 핀 형식의 편집기 종류다.
nodegraph::GraphPinValueKind TexturePinValueKind(TexturePinType type) noexcept;

// 저장 값이 없는 핀의 값이다. text는 표의 정적 data를 가리킨다.
nodegraph::GraphPinValue DefaultTexturePinValue(const TextureNodePin& pin) noexcept;

// record를 type의 값으로 읽는다. text는 record를 가리킨다. 오류: Record 손상과 형식 불일치
// CorruptData, 할당 실패.
Result<void> ReadTexturePinValue(Allocator& allocator, TexturePinType type,
                                 Span<const uint8> record, nodegraph::GraphPinValue& out) noexcept;

// ReadTexturePinValue와 같고, 이미 연 TexturePinValue를 읽는다.
Result<void> ReadTexturePinFields(nodegraph::NodePropertyReader& reader, TexturePinType type,
                                  nodegraph::GraphPinValue& out) noexcept;

// node의 pin번째 입력 핀 값이다. 저장 값이 없으면 표의 값이다. text는 node의 저장 값이나 표를
// 가리킨다. 오류는 ReadTexturePinValue와 같다.
Result<nodegraph::GraphPinValue> ReadTextureNodePin(Allocator& allocator,
                                                    const TextureGraphCatalog& catalog,
                                                    const nodegraph::GraphNode& node,
                                                    usize pin) noexcept;

// value를 type의 Record로 out 끝에 쓴다. 같은 값은 같은 byte다. 오류: Record 쓰기, 할당 실패.
Result<void> WriteTexturePinValue(Allocator& allocator, TexturePinType type,
                                  const nodegraph::GraphPinValue& value,
                                  Array<uint8>& out) noexcept;

} // namespace rocks::texturegraph

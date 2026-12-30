#pragma once

#include <Meta/TypeSchema.h>
#include <SoundGraphTools/SoundDocumentNodeType.h>

// 문서 노드 종류의 속성 struct다(등록·새 노드·제목이 같은 표를 쓴다).
namespace rocks::soundgraph {

// type의 속성 struct schema다. 속성이 없는 종류는 null이다.
const TypeSchema* SoundPropertiesSchema(const SoundDocumentNodeType& type) noexcept;

} // namespace rocks::soundgraph

#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::texturegraph {

class TextureGraphGpuQueue;

} // namespace rocks::texturegraph

namespace rocks::editor {

// 모든 노드를 GPU와 CPU로 계산해 비교한다(셸 self-test — Docs/Design/TextureGraph.ko.md 9장).
// 다르거나 계산하지 못한 노드는 Error 로그이고 거짓이다. 이 장치가 셰이더를 지원하지 않으면 Info
// 로그를 남기고 참이다.
bool CheckTextureGraphGpu(Allocator& allocator, texturegraph::TextureGraphGpuQueue& gpu) noexcept;

} // namespace rocks::editor

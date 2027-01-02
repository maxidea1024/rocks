#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <TextureGraphTools/TextureNodeOptions.h>

namespace rocks::texturegraph {

// Output 노드 하나의 설정이다(Docs/Design/TextureGraph.ko.md 6.2절).
struct TextureGraphOutput {
    explicit TextureGraphOutput(Allocator& allocator) noexcept : name(allocator) {
    }

    Guid node{};
    String name;
    TextureOutputKind kind = TextureOutputKind::Color;
    uint32 width = DefaultTextureOutputSize;
    uint32 height = DefaultTextureOutputSize;
};

} // namespace rocks::texturegraph

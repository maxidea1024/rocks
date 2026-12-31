#pragma once

#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Core/Memory/Allocator.h>
#include <NodeGraph/GraphDocument.h>
#include <Meta/Annotations.h>

// 텍스처 그래프 에셋이다(Docs/Design/TextureGraph.ko.md 3장, UE UTextureGraph 대응). 노드 그래프로
// 이미지를 만들고, 편집기가 출력 노드마다 Texture2D 에셋을 내보낸다. 게임은 내보낸 텍스처만
// 읽으므로 이 에셋에는 편집 문서만 있고 쿠킹한 에셋은 비었다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
namespace rocks {

ROCKS_CLASS()
class ROCKS_TEXTUREGRAPH_API TextureGraph final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit TextureGraph([[maybe_unused]] Allocator& allocator) noexcept
#if ROCKS_WITH_EDITOR_DATA
        : document(allocator), layout(allocator)
#endif
    {
    }

#if ROCKS_WITH_EDITOR_DATA
    // 노드 그래프 문서(도메인 `Texture`)와 그 배치다.
    ROCKS_PROPERTY(EditorOnly) nodegraph::GraphDocument document;
    ROCKS_PROPERTY(EditorOnly) nodegraph::GraphDocumentLayout layout;
#endif
};

} // namespace rocks

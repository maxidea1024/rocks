#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphDocument.h>
#include <TextureGraphTools/TextureGraphNodeRegistry.h>
#include <TextureGraphTools/TextureImageLoader.h>
#include <TextureGraphTools/TextureNodeType.h>

// 텍스처 그래프의 GPU 계산을 CPU 계산과 비교할 문서들이다(Docs/Design/TextureGraph.ko.md 9장). 창의
// 셸 self-test가 쓴다.
// 노드를 더하면 표(TextureNodeTypes)를 따라 시험도 저절로 는다.
//
// 노드마다 기본값, 바꾼 값, 첫 그림만 이은 것, 그리고 고르는 설정의 값마다 하나씩이다. 그림 입력은
// Texture 노드라 두 계산이 똑같은 화소를 읽는다. 마지막 하나는 여러 노드를 이은 그래프다.
namespace rocks::editor {

class TextureGraphCases {
public:
    struct Case {
        // null이면 여러 노드를 이은 그래프다.
        const texturegraph::TextureNodeType* type = nullptr;
        bool varied = false;
        bool firstImageOnly = false;
        // 값을 고르는 핀이다. IndexNone이면 기본값이다.
        usize choicePin = IndexNone;
        usize choice = 0;
    };

    explicit TextureGraphCases(Allocator& allocator) noexcept
        : allocator_(allocator), names_(allocator), nodes_(allocator, names_), cases_(allocator) {
    }

    Result<void> Initialize() noexcept;

    const Array<Case>& Cases() const noexcept {
        return cases_;
    }

    const texturegraph::TextureGraphNodeRegistry& Nodes() const noexcept {
        return nodes_;
    }

    // item의 문서를 document에 만들고 계산할 노드를 target에 쓴다.
    Result<void> Build(const Case& item, nodegraph::GraphDocument& document, Guid& target) noexcept;

private:
    Result<Guid> AddNode(nodegraph::GraphDocument& document, StringView type) noexcept;
    Result<void> Connect(nodegraph::GraphDocument& document, Guid from, Guid to,
                         StringView pin) noexcept;
    // index번째 시험 그림을 읽는 Texture 노드다.
    Result<Guid> AddImage(nodegraph::GraphDocument& document, usize index) noexcept;
    Result<void> SetValue(nodegraph::GraphDocument& document, usize node,
                          const texturegraph::TextureNodePin& pin,
                          const nodegraph::GraphPinValue& value) noexcept;
    Result<void> BuildChain(nodegraph::GraphDocument& document, Guid& target) noexcept;

    Allocator& allocator_;
    NamePool names_;
    texturegraph::TextureGraphNodeRegistry nodes_;
    Array<Case> cases_;
};

// 시험 그림들이다. 부드러운 색, 다른 주기의 부드러운 색, 색이 네 개인 도형이다.
class TextureGraphCaseImages final : public texturegraph::TextureImageLoader {
public:
    TextureGraphCaseImages(uint32 width, uint32 height) noexcept : width_(width), height_(height) {
    }

    Result<void> LoadTexture(AssetId texture, texturegraph::TextureImage& out) noexcept override;

private:
    uint32 width_;
    uint32 height_;
};

} // namespace rocks::editor

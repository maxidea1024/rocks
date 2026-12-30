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

// 텍스처 그래프의 GPU 계산을 CPU 계산과 비교할 문서들이다(Docs/Design/TextureGraph.ko.md 9장).
// 노드를 더하면 표(TextureNodeTypes)를 따라 시험도 저절로 는다.
//
// 노드마다 기본값, 바꾼 값, 첫 그림만 이은 것, 그리고 고르는 설정의 값마다 하나씩이다. 그림 입력은
// Texture 노드라 두 계산이 똑같은 화소를 읽는다. 마지막 하나는 여러 노드를 이은 그래프다.
namespace sandbox {

class TextureGraphCases {
public:
    struct Case {
        // null이면 여러 노드를 이은 그래프다.
        const rocks::texturegraph::TextureNodeType* type = nullptr;
        bool varied = false;
        bool firstImageOnly = false;
        // 값을 고르는 핀이다. IndexNone이면 기본값이다.
        rocks::usize choicePin = rocks::IndexNone;
        rocks::usize choice = 0;
    };

    explicit TextureGraphCases(rocks::Allocator& allocator) noexcept
        : allocator_(allocator), names_(allocator), nodes_(allocator, names_), cases_(allocator) {
    }

    rocks::Result<void> Initialize() noexcept;

    const rocks::Array<Case>& Cases() const noexcept {
        return cases_;
    }

    const rocks::texturegraph::TextureGraphNodeRegistry& Nodes() const noexcept {
        return nodes_;
    }

    // item의 문서를 document에 만들고 계산할 노드를 target에 쓴다.
    rocks::Result<void> Build(const Case& item, rocks::nodegraph::GraphDocument& document,
                              rocks::Guid& target) noexcept;

private:
    rocks::Result<rocks::Guid> AddNode(rocks::nodegraph::GraphDocument& document,
                                       rocks::StringView type) noexcept;
    rocks::Result<void> Connect(rocks::nodegraph::GraphDocument& document, rocks::Guid from,
                                rocks::Guid to, rocks::StringView pin) noexcept;
    // index번째 시험 그림을 읽는 Texture 노드다.
    rocks::Result<rocks::Guid> AddImage(rocks::nodegraph::GraphDocument& document,
                                        rocks::usize index) noexcept;
    rocks::Result<void> SetValue(rocks::nodegraph::GraphDocument& document, rocks::usize node,
                                 const rocks::texturegraph::TextureNodePin& pin,
                                 const rocks::nodegraph::GraphPinValue& value) noexcept;
    rocks::Result<void> BuildChain(rocks::nodegraph::GraphDocument& document,
                                   rocks::Guid& target) noexcept;

    rocks::Allocator& allocator_;
    rocks::NamePool names_;
    rocks::texturegraph::TextureGraphNodeRegistry nodes_;
    rocks::Array<Case> cases_;
};

// 시험 그림들이다. 부드러운 색, 다른 주기의 부드러운 색, 색이 네 개인 도형이다.
class TextureGraphCaseImages final : public rocks::texturegraph::TextureImageLoader {
public:
    TextureGraphCaseImages(rocks::uint32 width, rocks::uint32 height) noexcept
        : width_(width), height_(height) {
    }

    rocks::Result<void> LoadTexture(rocks::AssetId texture,
                                    rocks::texturegraph::TextureImage& out) noexcept override;

private:
    rocks::uint32 width_;
    rocks::uint32 height_;
};

} // namespace sandbox

#pragma once

#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/AssetId.h>
#include <TextureGraphTools/TextureImage.h>

namespace rocks::texturegraph {

// 노드가 가리키는 에셋을 읽는다(Docs/Design/TextureGraph.ko.md 6.1절). 편집기는 열린
// 에셋 세션에서 원본을 읽고, 시험은 만든 그림을 준다. 계산을 부른 스레드에서만 부른다.
class TextureImageLoader {
public:
    virtual ~TextureImageLoader() noexcept = default;

    // texture의 mip 0을 선형 RGBA로 out에 쓴다. 오류: 에셋이나 원본이 없으면 NotFound, 읽기와
    // 풀기의 오류, 할당 실패.
    virtual Result<void> LoadTexture(AssetId texture, TextureImage& out) noexcept = 0;

    // TextureGraph 에셋의 문서다. 다음 호출이나 문서의 편집까지 유효한 포인터를 돌려준다. 부르는
    // 쪽은 곧 사본을 만든다. 오류: 에셋이 없으면 NotFound, 여는 오류. 기본은 NotFound다.
    virtual Result<const nodegraph::GraphDocument*> LoadGraph(AssetId graph) noexcept {
        static_cast<void>(graph);
        return Result<const nodegraph::GraphDocument*>::Failure(ErrorCode::NotFound);
    }
};

} // namespace rocks::texturegraph

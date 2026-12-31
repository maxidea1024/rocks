#pragma once

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <TextureGraphTools/TextureImage.h>

namespace rocks::texturegraph {

// Texture 노드가 가리키는 에셋의 그림을 읽는다(Docs/Design/TextureGraph.ko.md 6.1절). 편집기는 열린
// 에셋 세션에서 원본을 읽고, 시험은 만든 그림을 준다. 계산을 부른 스레드에서만 부른다.
class TextureImageLoader {
public:
    virtual ~TextureImageLoader() noexcept = default;

    // texture의 mip 0을 선형 RGBA로 out에 쓴다. 오류: 에셋이나 원본이 없으면 NotFound, 읽기와
    // 풀기의 오류, 할당 실패.
    virtual Result<void> LoadTexture(AssetId texture, TextureImage& out) noexcept = 0;
};

} // namespace rocks::texturegraph

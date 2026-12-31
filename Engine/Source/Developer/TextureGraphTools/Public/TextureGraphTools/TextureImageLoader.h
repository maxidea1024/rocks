#pragma once

#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/AssetId.h>
#include <TextureGraphTools/TextureImage.h>
#include <TextureGraphTools/TextureNodeOptions.h>

namespace rocks::texturegraph {

// 구울 머티리얼이다(5.8절).
struct TextureMaterialRequest {
    // Material이나 MaterialInstance다. isFunction이면 MaterialFunction이다.
    AssetId asset{};
    bool isFunction = false;
    TextureMaterialAttribute attribute = TextureMaterialAttribute::BaseColor;
    // 함수의 몇 번째 출력인가다. 머티리얼이면 쓰지 않는다.
    uint32 output = 0;
    // 노드의 결과 크기다. 구운 그림은 이보다 작을 수 있다.
    uint32 width = 0;
    uint32 height = 0;
};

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

    // 머티리얼을 그린 선형 RGBA를 out에 쓴다. 오류: 아직 굽는 중이면 NotReady(뒤에 다시
    // 묻는다), 구울 수 없으면 Unsupported, 에셋이 없으면 NotFound, 할당 실패. 기본은 NotFound다.
    virtual Result<void> LoadMaterial(const TextureMaterialRequest& request,
                                      TextureImage& out) noexcept {
        static_cast<void>(request);
        static_cast<void>(out);
        return Result<void>::Failure(ErrorCode::NotFound);
    }
};

} // namespace rocks::texturegraph

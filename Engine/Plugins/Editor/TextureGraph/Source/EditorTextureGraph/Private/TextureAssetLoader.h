#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/AssetId.h>
#include <TextureGraphTools/TextureImage.h>
#include <TextureGraphTools/TextureImageLoader.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class MaterialBakery;

// 노드가 가리키는 에셋을 열린 에셋 세션에서 읽는다(Docs/Design/TextureGraph.ko.md 7.3절). 저장하지
// 않은 편집도 보인다. 닫힌 에셋은 잠깐 열었다 닫는다. 한 번 읽은 그림과 그래프는 쥐고 있어
// 미리보기가 편집마다 다시 풀지 않는다.
//
// 사용 예:
//   TextureAssetLoader loader(allocator, packages, 1024);
//   evaluator.SetLoader(&loader);
//   ... 프레임마다: if (loader.DropChanged()) { 모든 미리보기를 다시 만든다 }
//
// 수명: packages와 bakery는 이 값보다 오래 산다. 소유 스레드 전용이다.
class TextureAssetLoader final : public texturegraph::TextureImageLoader {
public:
    // maxSize보다 큰 그림은 그보다 작아질 때까지 반으로 줄여 쥔다. 0이면 줄이지 않는다.
    // bakery는 머티리얼을 굽는다. null이면 LoadMaterial이 Unsupported다.
    TextureAssetLoader(Allocator& allocator, EditorPackageSet& packages, uint32 maxSize,
                       MaterialBakery* bakery = nullptr) noexcept;

    // 오류: Texture2D가 아니거나 원본이 없으면 NotFound, 여는 오류, 풀기의 오류, 할당 실패.
    Result<void> LoadTexture(AssetId texture, texturegraph::TextureImage& out) noexcept override;

    // 읽은 사본이다. 다음 DropChanged나 Clear까지 유효하다. 오류: TextureGraph가 아니면 NotFound,
    // 여는 오류, 할당 실패.
    Result<const nodegraph::GraphDocument*> LoadGraph(AssetId graph) noexcept override;

    // 굽기를 시키고, 끝난 그림이면 준다. 줄이는 읽기(maxSize가 0이 아님)는 크기마다 따로 굽지 않고
    // 한 크기로 구워 나눠 쓴다. 오류: 굽는 중 NotReady, 구울 수 없음 Unsupported, 읽지 못함
    // NotFound, 할당 실패.
    Result<void> LoadMaterial(const texturegraph::TextureMaterialRequest& request,
                              texturegraph::TextureImage& out) noexcept override;

    // 마지막 LoadMaterial이 Unsupported를 낸 까닭이다(영어). 다음 LoadMaterial까지 유효하다.
    StringView MaterialProblem() const noexcept;

    // 읽은 뒤 바뀌었을 수 있는 것을 버린다. 버린 것이 있으면 참이다.
    bool DropChanged() noexcept;
    void Clear() noexcept;

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : image(allocator) {
        }

        AssetId asset{};
        // 읽을 때 열려 있던 패키지의 세대에 1을 더한 값이다. 닫혀 있었으면 0이다.
        uint64 generation = 0;
        texturegraph::TextureImage image;
    };

    struct GraphEntry {
        explicit GraphEntry(Allocator& allocator) noexcept : document(allocator) {
        }

        AssetId asset{};
        uint64 generation = 0;
        nodegraph::GraphDocument document;
    };

    // asset을 열고 읽는다. 닫혀 있던 에셋은 readOpened 뒤에 다시 닫는다.
    template <typename ReadOpened>
    Result<void> WithOpened(AssetId asset, const ReadOpened& readOpened) noexcept;
    uint64 GenerationOf(AssetId asset) const noexcept;
    Result<void> ReadOpened(AssetId asset, texturegraph::TextureImage& out) noexcept;
    Result<void> ReadGraph(AssetId asset, nodegraph::GraphDocument& out) noexcept;

    Allocator& allocator_;
    EditorPackageSet& packages_;
    uint32 maxSize_;
    MaterialBakery* bakery_;
    // 마지막으로 본 bakery의 revision이다.
    uint64 bakeryRevision_ = 0;
    Array<LinearColor> bakedColors_;
    // 마지막으로 본 색인의 revision이다. 저장과 임포트가 올린다.
    uint64 indexRevision_ = 0;
    Array<Entry> entries_;
    // 돌려준 문서의 자리가 바뀌지 않게 따로 할당한다.
    Array<UniquePtr<GraphEntry>> graphs_;
};

} // namespace rocks::editor

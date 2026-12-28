#pragma once

#include <AssetRuntime/DerivedAsset.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <LevelAssets/LevelAsset.h>
#include <Object/AssetId.h>

// 레벨 본문 노드가 내는 색인 태그를 모은다(Docs/Design/Terrain 3.10.4절 TN4d). 에셋 값은 글이
// 아니라 참조로 둔다 — 레벨 저장이 그 에셋을 Hard 의존으로 적고, 묶음 복제가 사본 id로 바꾼다.
//
// 스레드: 편집기 패키지 집합의 소유 스레드 전용이다.
namespace rocks {

class ROCKS_LEVELASSETSEDITOR_API LevelNodeTagSink {
public:
    explicit LevelNodeTagSink(Allocator& allocator) noexcept : tags_(allocator) {
    }

    // 글 값 태그를 더한다(같은 태그는 하나로 합친다). 오류: 빈 키·키 256 byte 초과·값 4 KiB
    // 초과·잘못된 UTF-8·파생 에셋 태그의 접두사로 시작하는 키 InvalidArgument, 할당 실패.
    Result<void> Add(StringView key, StringView value) noexcept;

    // 에셋 값 태그를 더한다(색인 태그 값은 36자 소문자 id다). 노드가 그 에셋을 쓴다는 뜻이라 레벨이
    // 그 에셋을 Hard로 참조한다(노드 값이 클래스 기본값이라 본문에 적히지 않아도).
    //
    // 사용 예: sink.AddAsset("PreviewMesh", component.previewMesh.asset);
    //
    // 오류: null id InvalidArgument, 키는 Add와 같다, 할당 실패.
    Result<void> AddAsset(StringView key, AssetId asset) noexcept;

    // 노드가 쓰는 파생 에셋의 레시피를 더한다(Docs/Design/AssetSystem 24.2절 — 색인 태그는
    // AssetTagSink::AddDerivedAsset과 같은 글이다). 레벨은 원본 에셋을 Hard로 참조하고, 쿠킹하면
    // 파생 에셋을 그 노드가 든 본문과 함께 읽는다(스트리밍 레벨이면 셀, 아니면 레벨).
    //
    // 사용 예: sink.AddDerivedAsset({"TerrainMaterial", material, "0:grass,1:rock"});
    //
    // 오류: CheckDerivedAssetRecipe의 오류, 색인 태그 값 상한(4 KiB) 초과 InvalidArgument, 할당
    // 실패.
    Result<void> AddDerivedAsset(const DerivedAssetRecipeView& recipe) noexcept;

    // 모은 태그다((key, value, asset id) 순·중복 없음).
    Span<const LevelNodeTag> Tags() const noexcept {
        return tags_.View();
    }

private:
    // indexed는 색인 태그에 적힐 글이다(형식 검사에만 쓴다).
    Result<void> Insert(StringView key, StringView value, AssetId asset,
                        StringView indexed) noexcept;

    Array<LevelNodeTag> tags_;
};

} // namespace rocks

#pragma once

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
    // 초과·잘못된 UTF-8 InvalidArgument, 할당 실패.
    Result<void> Add(StringView key, StringView value) noexcept;

    // 에셋 값 태그를 더한다(색인 태그 값은 36자 소문자 id다). 노드가 그 에셋을 쓴다는 뜻이라 레벨이
    // 그 에셋을 Hard로 참조한다(노드 값이 클래스 기본값이라 본문에 적히지 않아도).
    //
    // 사용 예: sink.AddAsset(material::TerrainMaterialTagKey, proxy.terrainMaterial.asset);
    //
    // 오류: null id InvalidArgument, 키는 Add와 같다, 할당 실패.
    Result<void> AddAsset(StringView key, AssetId asset) noexcept;

    // 모은 태그다((key, value, asset id) 순·중복 없음).
    Span<const LevelNodeTag> Tags() const noexcept {
        return tags_.View();
    }

private:
    Result<void> Insert(StringView key, StringView value, AssetId asset) noexcept;

    Array<LevelNodeTag> tags_;
};

} // namespace rocks

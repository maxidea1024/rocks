#pragma once

#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

struct LevelEditorMenuContext;

// 레벨에 놓을 수 있는 에셋 하나다(Docs/Design/RocksStrata 36.3절 25). 이동만 된다(String).
struct PlacementAsset {
    explicit PlacementAsset(Allocator& allocator) noexcept : path(allocator) {
    }

    // 에셋의 지금 이름이다(논리 경로의 마지막 이름 — 메뉴 글과 놓은 Actor의 label 바탕).
    StringView Name() const noexcept;

    // 지금 논리 경로다.
    String path;
    // 만들 Actor와 그 루트(isActorField면 Actor 자신)에서 에셋을 쓸 필드다. rootField는 종류를
    // 등록한 모듈의 문자열이라 찾은 자리에서만 쓴다.
    TypeId actor{};
    StringView rootField{};
    bool isActorField = false;
    // 에셋 종류의 아이콘이다(비면 Actor 클래스 아이콘을 쓴다).
    ui::VectorImageKey icon{};
};

// id 에셋을 찾는 길이다(배치 목록이 쓴다 — 시험은 자기 것을 준다). 오류는 FindPlacementAsset과
// 같다.
using PlacementAssetFinder = Delegate<Result<void>(AssetId, PlacementAsset&)>;

// id 에셋을 문맥의 에셋 색인과 종류 등록부에서 찾아 out을 채운다. 에셋을 열지 않는다.
// 오류: 에셋 세션이 열리지 않았거나 종류 등록부가 없으면 NotReady, 색인에 없으면 색인의 오류, 놓을
// 수 없는 종류면 Unsupported, 할당 실패.
Result<void> FindPlacementAsset(const LevelEditorMenuContext& context, AssetId id,
                                PlacementAsset& out) noexcept;

// Recent에 적는 에셋 이름(`asset:<id>`)인지다. `:`는 타입 도구 이름에, 첫 글자는 논리 경로에 없다.
// id로 적으므로 에셋을 옮기거나 이름을 바꿔도 같은 에셋을 가리킨다.
//
// 사용 예:
//   String name(allocator);
//   if (MakePlacementAssetName(id, name)) { recent.Push(name.View()); }
//   if (IsPlacementAssetName(view)) { auto id = ParsePlacementAssetName(view); }
bool IsPlacementAssetName(StringView name) noexcept;
// 오류: 할당 실패.
Result<void> MakePlacementAssetName(AssetId id, String& out) noexcept;
// 오류: 에셋 이름이 아니거나 id를 읽을 수 없으면 InvalidArgument.
Result<AssetId> ParsePlacementAssetName(StringView name) noexcept;

} // namespace rocks::editor

#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// flipbook 목록이 메시 에셋 경로를 읽고 찾는 인터페이스다(Docs/Design/Plume/10-Renderers/
// 10.17-Pu7dMeshPrep.ko.md 10.17.3절 — UE는 AssetRegistry로 찾는다). 편집기는 에셋 데이터베이스로,
// 시험은 표로 구현한다.
//
// 사용 예:
//   class DatabaseLookup final : public PlumeMeshFlipbookLookup { ... };
//   DatabaseLookup lookup(database);
//   auto rebuilt = PlumeRebuildMeshList(registry, access, renderer, lookup);
//
// 수명: PlumeRebuildMeshList 호출 동안 산다. 스레드: Registry 소유 스레드에서 부른다.
class PlumeMeshFlipbookLookup {
public:
    virtual ~PlumeMeshFlipbookLookup() noexcept = default;

    // mesh 에셋의 경로다(`/Game/Dir/Name` — 마지막 `/` 뒤가 에셋 이름). 오류: 경로를 알 수 없음은
    // 구현의 오류(NotFound 등)다.
    virtual Result<String> PathOf(ObjectHandle mesh) noexcept = 0;

    // path의 정적 메시다. 그런 에셋이 없으면 빈 handle(성공)이다. 오류는 찾기 자체의
    // 실패(입출력·할당) 뿐이다.
    virtual Result<ObjectHandle> Find(StringView path) noexcept = 0;
};

} // namespace rocks

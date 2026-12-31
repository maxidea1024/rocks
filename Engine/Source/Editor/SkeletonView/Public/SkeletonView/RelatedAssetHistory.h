#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 관련 에셋 줄이 있는 창에서 연 에셋의 목록이다(Docs/Design/MeshEditor 20.3절). 줄은 칸마다 후보
// 가운데 가장 최근에 연 것을 보인다. 에디터 전체에 하나이고 SkeletonViewModuleApi가 준다. 저장하지
// 않는다. 소유 스레드 전용이다.
//
// 사용 예:
//   history.Record(mesh);              // 창을 열었거나 줄에서 다른 에셋을 열었다
//   if (history.Number() != seen) {    // 다른 창이 적었다
//       seen = history.Number();
//   }
class ROCKS_SKELETONVIEW_API RelatedAssetHistory final {
public:
    // 기억하는 에셋의 수다. 넘치면 오래된 것을 뺀다.
    static constexpr usize MaxAssets = 256;

    explicit RelatedAssetHistory(Allocator& allocator) noexcept : assets_(allocator) {
    }

    RelatedAssetHistory(const RelatedAssetHistory&) = delete;
    RelatedAssetHistory& operator=(const RelatedAssetHistory&) = delete;

    // asset을 맨 앞에 적는다. 이미 있으면 앞으로 옮긴다. null이거나 이미 맨 앞이면 아무 일도
    // 없다. 자리를 더 잡지 못하면 Warning을 남기고 가장 오래된 것과 바꾼다.
    void Record(AssetId asset) noexcept;

    // 앞이 가장 최근이다. 다음 Record까지 유효하다.
    Span<const AssetId> Assets() const noexcept {
        return assets_.View();
    }

    // 맨 앞이 바뀔 때마다 오른다. 같은지 비교에만 쓴다.
    uint64 Number() const noexcept {
        return number_;
    }

private:
    Array<AssetId> assets_;
    uint64 number_ = 0;
};

} // namespace rocks::editor

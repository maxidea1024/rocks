#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::material {

// 글의 사본을 갖는 저장소다(Docs/Design/Terrain 14.6.1절). 번역 결과는 노드를 등록한 모듈보다 오래
// 살 수 있으므로 모듈의 문자열을 빌리지 않고 여기에 복사한다. 돌려준 view는 글을 더해도 옮겨지지
// 않고, Clear를 부르거나 저장소가 없어질 때까지 산다.
//
// 사용 예:
//   IrTextPool texts(allocator);
//   auto slot = texts.Store("Grass10");
//
// 스레드: 한 번에 한 스레드만 쓴다.
class ROCKS_MATERIALCOMPILER_API IrTextPool {
public:
    explicit IrTextPool(Allocator& allocator) noexcept : texts_(allocator) {
    }

    IrTextPool(const IrTextPool&) = delete;
    IrTextPool& operator=(const IrTextPool&) = delete;

    // text의 사본이다. 같은 글은 한 번만 갖고, 빈 글은 저장하지 않는다. 오류: 할당 실패.
    Result<StringView> Store(StringView text) noexcept;

    void Clear() noexcept {
        texts_.Clear();
    }

private:
    // 글마다 배열 하나다. 바깥 배열이 커져도 글의 주소는 그대로다.
    Array<Array<char>> texts_;
};

} // namespace rocks::material

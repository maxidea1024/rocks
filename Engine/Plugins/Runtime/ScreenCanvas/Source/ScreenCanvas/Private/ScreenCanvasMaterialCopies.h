#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <World/Materials/SceneMaterialRef.h>

namespace rocks {

class RuntimeMaterialStore;

// render target에 그리는 요청 하나가 쥐는 머티리얼 값의 사본이다(Docs/Design/ScreenCanvas 12.4절).
// 그리기가 줄에서 기다리는 동안 원본의 값을 바꾸거나 놓아도 부른 때의 값으로 그린다. 값을 바꾸지
// 않고 여러 번 그리면 사본 하나를 함께 쓴다.
//
// 스레드: World의 게임 스레드 전용이다. 수명: 저장소보다 먼저 없앤다. 줄의 요청은 저장소가 사는
// 동안 모두 끝난다(RenderTargetScene).
class ROCKS_SCREENCANVAS_API ScreenCanvasMaterialCopies {
public:
    explicit ScreenCanvasMaterialCopies(Allocator& allocator) noexcept : copies_(allocator) {
    }

    // 사본을 모두 놓는다.
    ~ScreenCanvasMaterialCopies() noexcept;
    ScreenCanvasMaterialCopies(const ScreenCanvasMaterialCopies&) = delete;
    ScreenCanvasMaterialCopies& operator=(const ScreenCanvasMaterialCopies&) = delete;

    // source의 지금 값을 담은 머티리얼이다. 이 객체가 사는 동안 유효하다. 부를 때마다 같은 store를
    // 준다. 오류: 모르는 번호나 놓은 머티리얼 NotFound, 할당 실패.
    Result<RuntimeMaterialId> Capture(RuntimeMaterialStore& store,
                                      RuntimeMaterialId source) noexcept;

    usize Count() const noexcept {
        return copies_.Size();
    }

private:
    struct Copy {
        RuntimeMaterialId source;
        // 담은 때의 원본의 판이다(RuntimeMaterialStore::Record::version).
        uint64 version = 0;
        RuntimeMaterialId copy;
    };

    RuntimeMaterialStore* store_ = nullptr;
    Array<Copy> copies_;
};

} // namespace rocks

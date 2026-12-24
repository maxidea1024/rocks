#pragma once

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::editor {

// 메시 편집기 창 하나의 미리보기 값이다(Docs/Design/MeshEditor 13.2절 MXD32). Details의 LOD Picker,
// viewport 툴바의 LOD 메뉴, 미리보기 장면이 같은 값을 본다. 저장하지 않고 실행 취소 대상이 아니다.
//
// 사용 예:
//   MeshPreviewState state(allocator);
//   auto handle = state.OnChanged().TryAddLambda([view]() noexcept { view->Refresh(); });
//   state.SetLod(1);                       // 듣는 쪽이 모두 다시 읽는다
//   state.SetLod(MeshPreviewState::AutoLod);
//   state.OnChanged().Remove(handle.Value());
//
// 수명: 창이 쥔다. 듣는 쪽은 창이 놓기 전에 등록을 푼다. UI 스레드 전용이다.
class MeshPreviewState final {
public:
    // 자동 LOD다(UE Auto — 화면 크기로 고른다).
    static constexpr int32 AutoLod = -1;

    explicit MeshPreviewState(Allocator& allocator) noexcept;

    MeshPreviewState(const MeshPreviewState&) = delete;
    MeshPreviewState& operator=(const MeshPreviewState&) = delete;

    // AutoLod 또는 LOD 번호다.
    int32 Lod() const noexcept {
        return lod_;
    }

    // LOD를 바꾸고 알린다(같으면 알리지 않는다). AutoLod보다 작은 값은 AutoLod다. LOD 수는 부르는
    // 쪽이 본다.
    void SetLod(int32 lod) noexcept;
    // LOD가 count개만 남았다. 고른 LOD가 없어졌으면 AutoLod로 돌아가고 알린다.
    void KeepLodBelow(uint32 count) noexcept;

    // 값이 바뀔 때마다 부른다.
    MulticastDelegate<void()>& OnChanged() noexcept {
        return changed_;
    }

private:
    int32 lod_ = AutoLod;
    MulticastDelegate<void()> changed_;
};

} // namespace rocks::editor

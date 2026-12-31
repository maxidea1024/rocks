#pragma once

#include <Core/Containers/Array.h>
#include <IgnisCore/Preview/BakePreviewEvent.h>

namespace rocks::ignis {

// 굽는 중의 미리보기를 보는 쪽과 잇는 통로다(Docs/Design/Ignis 14.20.3·14.20.5절). worker에서는
// 진행 보고의 확장 줄이고, 시험은 직접 구현한다.
//
// 스레드: 두 함수 모두 RunBake를 부른 스레드에서만 부른다.
class BakePreviewLink {
public:
    virtual ~BakePreviewLink() = default;

    // 미리보기 사건 하나를 알린다. 파일을 가리키는 사건이면 그 파일은 이미 다 써졌다. 받는 쪽은
    // 읽은 파일을 지운다. 지우지 않은 파일이 쌓이면 가운데 구간의 미리보기를 내지 않는다.
    virtual void Notify(const BakePreviewEvent& event) noexcept = 0;

    // 마지막으로 부른 뒤 먼저 구울 할당의 새 목록이 왔으면 allocations를 바꾸고 참을 돌려준다.
    // 번호는 BakeScene::allocations의 것이고 중요한 것부터다. 범위 밖의 번호와 겹친 번호는 버린다.
    virtual bool TakePriority(Array<uint32>& allocations) noexcept = 0;
};

} // namespace rocks::ignis

#pragma once

#include <Core/Delegate.h>

namespace rocks::editor {

class SkeletonModel;

// 뼈대의 모델을 쥔 쪽이다. 모델만 읽는 요소(본 고르는 판)가 받는다. 트리는 고르기와 보기 옵션까지
// 든 SkeletonTreeSource를 받는다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto heard = source->OnModelChanged().TryAddRaw(this, &Panel::Sync);
//   const uint32 item = source->Model().Find(ref);
class SkeletonModelSource {
public:
    SkeletonModelSource() noexcept = default;
    virtual ~SkeletonModelSource() noexcept = default;

    SkeletonModelSource(const SkeletonModelSource&) = delete;
    SkeletonModelSource& operator=(const SkeletonModelSource&) = delete;

    // 지금 모델이다. 읽을 에셋이 없으면 빈 모델이다.
    virtual const SkeletonModel& Model() const noexcept = 0;
    // 모델이 바뀔 때마다 부른다. 듣는 쪽은 없어지기 전에 뗀다.
    virtual MulticastDelegate<void()>& OnModelChanged() noexcept = 0;
};

} // namespace rocks::editor

#pragma once

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <SkeletonView/SkeletonTreeFilter.h>
#include <SkeletonView/SkeletonViewFlag.h>
#include <SkeletonView/SkeletonViewSettings.h>

namespace rocks::editor {

class SkeletonModel;
class SkeletonSelection;

// Skeleton Tree 탭이 읽고 고치는 것이다(Docs/Design/AnimationGraph 23.8.2절): 뼈대의 모델, 고른 것,
// 소켓 거르기, 보기 옵션. 고른 것과 소켓 거르기는 viewport도 함께 본다. 메시 편집기의 상태와
// 애니메이션 미리 보기가 구현한다. 창을 닫은 뒤에도 요소가 물을 수 있으므로, 그때는 마지막 모델이나
// 빈 모델을 답한다. 소유 스레드 전용이다.
//
// 사용 예:
//   const uint32 item = source.Model().Find(ref);
//   source.SetSocketFilter(SkeletonSocketFilter::Mesh);   // OnModelChanged로 알린다
class SkeletonTreeSource {
public:
    SkeletonTreeSource() noexcept = default;
    virtual ~SkeletonTreeSource() noexcept = default;

    SkeletonTreeSource(const SkeletonTreeSource&) = delete;
    SkeletonTreeSource& operator=(const SkeletonTreeSource&) = delete;

    virtual const SkeletonModel& Model() const noexcept = 0;
    virtual SkeletonSelection& Selection() noexcept = 0;

    virtual SkeletonSocketFilter SocketFilter() const noexcept = 0;
    // 바뀌면 OnModelChanged로 알린다.
    virtual void SetSocketFilter(SkeletonSocketFilter filter) noexcept = 0;

    // --- 사용자 설정 ---
    virtual SkeletonViewSettings Options() const noexcept = 0;
    // 설정에 쓸 수 있는지다.
    virtual bool CanEditOptions() const noexcept = 0;
    // flag를 뒤집어 저장한다. 쓰지 못한 까닭은 구현이 로그로 남긴다.
    virtual void ToggleOption(SkeletonViewFlag flag) noexcept = 0;

    // --- 알림 ---
    // 행에 보이는 값이나 소켓 거르기가 바뀔 때마다 오르는 번호다. OnModelChanged에서 번호가
    // 그대로면 행을 다시 만들지 않아도 된다(블렌드 프로필만 바뀌었을 때).
    virtual uint64 ItemsRevision() const noexcept = 0;
    // 모델이나 소켓 거르기가 바뀔 때마다 부른다. 고른 것은 그 앞에 새 모델에 맞춰져 있으므로, 듣는
    // 쪽은 고른 것도 다시 읽는다(없어진 것을 뺀 것은 따로 알리지 않는다).
    virtual MulticastDelegate<void()>& OnModelChanged() noexcept = 0;
};

} // namespace rocks::editor

#pragma once

#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 본 크기의 가장 작은 값이다(UE SetBoneDrawSize).
inline constexpr double MinBoneDrawSize = 0.001;

// 메시 에셋에 있는 본 크기를 Bones 메뉴의 숫자 칸이 고치는 길이다(Docs/Design/AnimationGraph
// 23.8.1절). 끄는 동안의 값은 화면에만 있고, 확정할 때 메시에 쓴다. 창마다 메시를 여는 법이 달라
// 창이 구현한다. UI 스레드 전용이다.
//
// 사용 예(숫자 칸):
//   size.CancelPreview();      // 칸을 만들 때
//   size.Preview(2.5);         // 끄는 동안
//   size.Commit(2.5);          // 놓을 때
class BoneDrawSizeControl {
public:
    BoneDrawSizeControl() noexcept = default;
    virtual ~BoneDrawSizeControl() noexcept = default;

    BoneDrawSizeControl(const BoneDrawSizeControl&) = delete;
    BoneDrawSizeControl& operator=(const BoneDrawSizeControl&) = delete;

    // 크기를 가진 메시다. 없으면 null이다. 고치기 시작한 뒤에 바뀌면 그 값은 새 메시의 것이 아니다.
    virtual ObjectHandle Mesh() const noexcept = 0;
    // 그릴 크기(cm)다.
    virtual double Value() const noexcept = 0;
    // 메시를 고칠 수 있는지다.
    virtual bool CanEdit() const noexcept = 0;

    // 메시를 고치지 않고 화면에만 보인다. MinBoneDrawSize보다 작으면 그 값이다.
    virtual void Preview(double size) noexcept = 0;
    // 메시의 값으로 돌아간다.
    virtual void CancelPreview() noexcept = 0;
    // 메시에 쓴다. 지금 값과 같거나 고칠 수 없으면 아무것도 쓰지 않는다. 쓰다 실패하면 Warning을
    // 남긴다. 어느 쪽이든 메시의 값으로 돌아간다.
    virtual void Commit(double size) noexcept = 0;
};

} // namespace rocks::editor

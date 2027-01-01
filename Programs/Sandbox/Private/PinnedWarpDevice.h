#pragma once

namespace sandbox {

// 이 프로세스의 WARP 장치가 고정한 판(PinnedWarp 모듈, Docs/Design/PinnedWarp.ko.md)을 쓰게 한다.
// 첫 D3D 장치를 만들기 전에 부른다. 올라온 파일과 판을 로그에 남긴다. 올리지 못하면 까닭을 Error로
// 남기고 false다. 그때 부른 쪽은 WARP 장치를 만들지 않는다(Windows의 판으로 넘어가지 않는다).
// Release와 Windows가 아닌 빌드에는 고정한 판이 없다. 그것을 로그에 남기고 true다.
bool PreparePinnedWarp() noexcept;

// WARP 장치를 만든 뒤에도 고정한 판 하나만 올라와 있는지다. PreparePinnedWarp가 판을 올리지 않는
// 구성이면 true다.
bool PinnedWarpInUse() noexcept;

} // namespace sandbox

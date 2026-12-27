#pragma once

namespace rocks {

class SkeletalMesh;
class Skeleton;

// 리타깃할 메시 하나와 그 뼈대다. 포인터는 부르는 동안만 쓴다.
struct ClipRetargetMesh {
    const SkeletalMesh* mesh = nullptr;
    // mesh의 뼈대다(SkeletalMesh::skeleton).
    const Skeleton* skeleton = nullptr;
};

} // namespace rocks

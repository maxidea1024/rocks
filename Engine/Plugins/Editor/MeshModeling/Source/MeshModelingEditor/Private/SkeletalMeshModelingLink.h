#pragma once

namespace rocks::editor {

class SkeletalMeshModeling;

// 확장보다 오래 살 수 있는 단추와 메뉴가 확장을 찾는 길이다. 확장이 부서지면 null이 된다.
struct SkeletalMeshModelingLink {
    SkeletalMeshModeling* modeling = nullptr;
};

} // namespace rocks::editor

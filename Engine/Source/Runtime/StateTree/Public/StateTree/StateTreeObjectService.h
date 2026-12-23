#pragma once

namespace rocks {

// template의 노드가 객체 접근에 바라는 서비스 하나다(Docs/Design/StateTree 12.2절). 컴파일이
// StateTreeBuildContext::RequireObjectService의 요구를 모아 만든다.
struct StateTreeObjectService {
    // 서비스 형식의 열쇠다(TypeKeyOf<T>() — 저장하지 않는다).
    const void* key = nullptr;
    // 로그에 쓰는 정적 이름이다.
    const char* name = "";
};

} // namespace rocks

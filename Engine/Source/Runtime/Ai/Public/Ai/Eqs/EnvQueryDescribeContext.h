#pragma once

namespace rocks {

class NamePool;
class World;

// 실행 시험이 자기를 설명할 때 받는 문맥이다(Docs/Design/AiRuntime 15.7.2절).
//
// 사용 예:
//   const EnvQueryDescribeContext context{.world = world, .names = query.Names()};
//   test.DescribeTo(context, text);
struct EnvQueryDescribeContext {
    // 형식과 충돌 채널의 이름을 찾는 World다.
    World& world;
    // 질의 에셋의 이름 pool이다(EnvQueryTemplate::Names). 매개변수 이름을 푼다. 없으면 "?"로 쓴다.
    NamePool* names = nullptr;
};

} // namespace rocks

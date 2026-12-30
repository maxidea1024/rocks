#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ConstructionContext;

// World::AddComponent의 만드는 방법이다(Docs/Design/Prefab 16.43.9절 MR7). 도구가 정한 이름으로
// 만들거나, 등록 hook이 볼 값을 미리 넣을 때 쓴다. 가리키는 것은 호출 동안만 살아 있으면 된다.
//
// 사용 예:
//   ComponentCreateOptions options;
//   options.name = "MeshBatch_7f3a";
//   options.prepare = [](ConstructionContext& context, ObjectHandle staged, void* user) noexcept {
//       const auto& record = *static_cast<const Array<uint8>*>(user);
//       return ApplyPartialRecord(allocator, context, staged, record.View(), references);
//   };
//   options.user = &record;
//   auto added = world.AddComponent(actor, type, options);
struct ComponentCreateOptions {
    // 비면 `<타입 도구 이름>_<n>`이다. 그 Actor의 다른 객체가 쓰는 이름이면 AlreadyExists다(파괴를
    // 요청한 객체도 회수 전까지 이름을 쥔다).
    StringView name;
    // 공개 전 컴포넌트에 값을 넣는다(null이면 부르지 않는다). 등록과 게임 hook보다 앞이고 생성
    // 트랜잭션 안이라 World를 바꿀 수 없다. 실패하면 컴포넌트가 생기지 않고 그 오류가 결과다.
    Result<void> (*prepare)(ConstructionContext& context, ObjectHandle staged,
                            void* user) noexcept = nullptr;
    void* user = nullptr;
};

} // namespace rocks

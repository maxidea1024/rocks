#pragma once

#include <Base/Compiler.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>

// 처음 값을 시험이 바꾸는 복제 타입이다(Docs/Design/GameNetworking 6.69절 — 접속 해시가 기본값만
// 다른 빌드를 가리는지 본다).
namespace rocks::world_fixture {

// 다음에 만드는 객체의 처음 값이다. 클래스 기본값 레코드는 타입을 등록한 동안 기억되므로, 저장하는
// 값을 바꾸면 TypeRegistry를 새로 만들어 본다.
struct ReplicaDefaults {
    // ReplicaDefaultsActor::level이다. 만들 때마다 levelStep만큼 커진다.
    int32 level = 0;
    int32 levelStep = 0;
    // InitSubobjectDefaults가 part에 주는 boost와 자리다.
    int32 boost = 0;
    double partHeight = 0.0;
    // ReplicaDefaultsPart의 생성자가 주는 boost다. ReplicaDefaultsActor의 part는 위의 값으로
    // 덮는다.
    int32 partBoost = 0;
    // 에디터 데이터에만 있는 필드다.
    int32 note = 0;
    // InitSubobjectDefaults가 값을 준 뒤 이 오류로 거절한다.
    ErrorCode refusal = ErrorCode::None;
};

// 끝나면 {}로 돌려놓는다.
ROCKS_WORLDTESTFIXTURES_API void SetReplicaDefaults(const ReplicaDefaults& defaults) noexcept;

ROCKS_CLASS()
class ReplicaDefaultsPart final : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_WORLDTESTFIXTURES_API explicit ReplicaDefaultsPart(Allocator& allocator) noexcept;

    ROCKS_PROPERTY(Replicated, Transient) int32 boost = 0;
};

ROCKS_CLASS()
class ReplicaDefaultsActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_WORLDTESTFIXTURES_API explicit ReplicaDefaultsActor(Allocator& allocator) noexcept;

    ROCKS_WORLDTESTFIXTURES_API static Result<void>
    InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

    ROCKS_PROPERTY(Replicated, Transient) int32 level = 0;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly) int32 note = 0;
#endif

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<ReplicaDefaultsPart> part;
};

} // namespace rocks::world_fixture

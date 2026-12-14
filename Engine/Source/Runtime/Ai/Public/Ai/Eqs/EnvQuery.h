#pragma once

#include <Ai/Eqs/EnvQueryOption.h>
#include <AssetRuntime/Package.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>

namespace rocks {

// EQS 질의 에셋이다(UE UEnvQuery — Docs/Design/AiRuntime 11.6절). option·생성기·시험은 이 에셋의
// 하위 객체다. 실행은 이 객체를 쥐지 않고 BuildEnvQueryTemplate·EnvQueryManager::AcquireTemplate이
// 만든 template을 쓴다. 질의 이름은 에셋 이름이다.
//
// 사용 예:
//   auto query = registry.NewObject<EnvQuery>(access, TypeIdOf<EnvQuery>(), package, "");
//   // 쓰기 Borrow 안에서 data.options에 EnvQueryOption 하위 객체를 넣는다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_AI_API EnvQuery final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQuery(Allocator& allocator) noexcept : options(allocator) {
    }

    // option이다(UE Options — 차례로 시도한다).
    ROCKS_PROPERTY(Edit, Category = "Query") ObjectRefArray<EnvQueryOption> options;
    // 클라이언트 빌드에 쿠킹하지 않는다(UE bStripFromClientBuilds — 서버·클라이언트 target 때
    // 쿠킹 규칙이 읽는다).
    ROCKS_PROPERTY(Edit, Category = "Query", Help = "Do not cook this query into client builds.")
    bool stripFromClientBuilds = false;
};

} // namespace rocks

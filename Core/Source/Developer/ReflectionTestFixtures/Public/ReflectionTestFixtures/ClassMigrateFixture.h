#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Meta/TypeSchema.h>
#include <Object/Object.h>
#include <Object/RuntimeTypeOps.h>

namespace rocks::reflection_fixture {

// 클래스 마이그레이션 fixture다(Docs/Design/Prefab/27-Pf7g0ClassMigrate.ko.md 16.35.3절). 생성
// 코드가 클래스가 직접 선언한 Migrate를 RuntimeTypeOps::migrate로 싣는지, graph 로드가 그 칸으로
// 옛 버전 노드를 올리는지, 리플렉션 파생은 기반 칸을 물려받지 않는지 본다
// (GeneratedClassMigrateTests).
//
// MigrateNode v1 Record는 count 값을 옛 필드 ID(LegacyCountFieldId)에 두었다. Migrate가 그 필드를
// 지금 count 필드 ID로 옮긴다(다른 필드는 그대로 옮기고 버전만 올린다).
ROCKS_CLASS(Version = 2)
struct MigrateNode : Object {
    ROCKS_GENERATED_BODY()

    // v1 Record에서 count를 담던 필드 ID다.
    static constexpr Guid LegacyCountFieldId{0x6d1c3a9e52f04b17ull, 0x9e0b4c27d81a35f6ull};

    // 정의는 Private/ClassMigrateFixture.cpp다(시험이 함수 주소를 생성 ops의 migrate와 비교하므로
    // Modular에서 주소가 하나여야 한다 — StructLeaf::Migrate와 같은 이유).
    ROCKS_REFLECTIONTESTFIXTURES_API static Result<Array<uint8>>
    Migrate(Allocator& allocator, TypeId type, uint32 from, uint32 to,
            Span<const uint8> source) noexcept;

    // 부른 수와 마지막 type 인자다(native 파생 노드면 파생 ID — 정의는 Private/FixtureState.cpp).
    // 시험 관찰용 예외다: migrate 계약(전역 상태 없음)을 일부러 어긴다. 시험은 노드 하나짜리
    // graph만 읽으므로 1단계 병렬 검증과 겹치지 않는다.
    ROCKS_REFLECTIONTESTFIXTURES_API static uint32 migrations;
    ROCKS_REFLECTIONTESTFIXTURES_API static TypeId lastType;
    ROCKS_PROPERTY() uint32 count = 0;
};

// private Migrate도 생성 ops가 연결한다(GeneratedType이 ROCKS_GENERATED_BODY의 friend다).
ROCKS_CLASS(Version = 2)
class MigrateHidden final : public Object {
    ROCKS_GENERATED_BODY()

public:
    // 생성 ops의 migrate 칸과 비교할 주소다.
    ROCKS_REFLECTIONTESTFIXTURES_API static RecordMigration MigrateAddress() noexcept;

    ROCKS_PROPERTY() uint32 value = 0;

private:
    ROCKS_REFLECTIONTESTFIXTURES_API static Result<Array<uint8>>
    Migrate(Allocator& allocator, TypeId type, uint32 from, uint32 to,
            Span<const uint8> source) noexcept;
};

// 자기 Version(3)을 가진 리플렉션 파생은 Migrate를 선언하지 않으면 칸이 비어 있다(기반 칸을
// 물려받지 않는다 — 기반 migrate의 버전 번호가 이 클래스 것이 아니다).
ROCKS_CLASS(Version = 3)
struct MigrateChild final : MigrateNode {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() uint32 extra = 0;
};

} // namespace rocks::reflection_fixture

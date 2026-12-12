#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedSet.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Meta/TypeSchema.h>
#include <World/Actor.h>
#include <WorldTestFixtures/PrefabOverrideFixture.h>

// 프리팹 override 마이그레이션 시험 대상이다(Docs/Design/Prefab/28-Pf7gOverrideMigration.ko.md
// 16.36.4절):
// - PrefabMigrateActor(v2): Migrate가 v1의 옛 count·markers 필드 ID를 지금 ID로 옮긴다(나머지
//   필드는 그대로 옮기고 버전만 올린다). count payload가 U32(4 byte)가 아니면 CorruptData다(손상
//   시험).
// - PrefabMigrateStaleActor(v2): Migrate를 선언하지 않는다(검토 시험).
namespace rocks::world_fixture {

ROCKS_CLASS(Version = 2)
class PrefabMigrateActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    // v1 Record에서 count·markers를 담던 필드 ID다.
    static constexpr Guid LegacyCountFieldId{0x504d4743ull, 0x6f756e7401ull};
    static constexpr Guid LegacyMarkersFieldId{0x504d474dull, 0x61726b7301ull};

    // clang-format off
    explicit PrefabMigrateActor(Allocator& allocator) noexcept
        : Actor(allocator), markers(allocator)
#if ROCKS_WITH_EDITOR_DATA
        , editorMarkers(allocator)
#endif
    {
    }
    // clang-format on

    // 정의는 Private/PrefabMigrateFixture.cpp다.
    ROCKS_WORLDTESTFIXTURES_API static Result<Array<uint8>>
    Migrate(Allocator& allocator, TypeId type, uint32 from, uint32 to,
            Span<const uint8> source) noexcept;

    // 부른 수다. 시험 관찰용 예외다: migrate 계약(전역 상태 없음)을 일부러 어긴다(ClassMigrate
    // fixture와 같다). 시험은 Game 스레드 spawn만 하므로 병렬로 불리지 않는다.
    ROCKS_WORLDTESTFIXTURES_API static uint32 migrations;

    ROCKS_PROPERTY() uint32 count = 0;
    ROCKS_PROPERTY() PrefabOverridePoint point;
    ROCKS_PROPERTY() OrderedSet<uint32> markers;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly) int32 note = 0;
    // EditorOnly key 단위 Set이다(Cooked 마이그레이션 입력에서 빠진다).
    ROCKS_PROPERTY(EditorOnly) OrderedSet<uint32> editorMarkers;
#endif
};

ROCKS_CLASS(Version = 2)
class PrefabMigrateStaleActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit PrefabMigrateStaleActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    ROCKS_PROPERTY() int32 value = 0;
};

} // namespace rocks::world_fixture

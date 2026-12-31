#include <AssetRuntime/AssetDiagnosticCode.h>
#include <ReflectionTestFixtures/SubobjectFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <LevelAssets/LevelBody.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>

// 레벨 본문 표·해석 시험이다(Docs/Design/LevelPackage/02-PackageFormat.ko.md 2.5절,
// 03-SaveLoad.ko.md 3.1절 LP2b). 본문은 선언 subobject를 가진 소유 객체(SubobjectOwner —
// body·arm·plain)를 graph v2 (NodeTable, Include, 기본값 차이)로 저장한 byte다. 표
// 만들기(DescribeLevelBody), 세 단계 해석의 왕복, 표 손상·버전·기본값 판정, 단계 순서·prepare를
// 본다.
using namespace rocks;
using reflection_fixture::SubobjectOwner;
using reflection_fixture::SubobjectOwnerChild;
using reflection_fixture::SubobjectPart;
using reflection_fixture::SubobjectScenePart;
namespace level_body_tests_file {

namespace {

constexpr TypeId UnknownType{0x1e7e1b0d, 0x5eed};

struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : allocator(allocator), types(allocator), source(allocator, types, {0x4c42, 1}),
          target(allocator, types, {0x4c42, 2}) {
    }

    ~Scene() noexcept {
        CHECK(source.Shutdown(source.OwnerAccess()));
        CHECK(target.Shutdown(target.OwnerAccess()));
        CHECK(types.Shutdown());
    }

    bool Start() noexcept {
        return GeneratedType<SubobjectPart>::Register(types) &&
               GeneratedType<SubobjectScenePart>::Register(types) &&
               GeneratedType<SubobjectOwner>::Register(types) &&
               GeneratedType<SubobjectOwnerChild>::Register(types);
    }

    // 소유 객체를 만들고(선언 subobject 셋) arm의 count를 7로 바꾼 뒤 baseline 기준으로 저장한다.
    bool SaveBody(GraphBaseline baseline, Array<uint8>& bytes) noexcept {
        const auto access = source.OwnerAccess();
        ConstructionContext transaction(source, access);
        auto owner = transaction.Create<SubobjectOwner>(TypeIdOf<SubobjectOwner>());
        ObjectHandle parts[MaxClassSubobjects];
        if (!owner || !transaction.CreateDeclaredSubobjects(owner.Value(), parts)) {
            return false;
        }

        auto committed = transaction.Commit();
        if (!committed) {
            return false;
        }

        ObjectHandle arm;
        {
            auto view = source.Resolve<SubobjectOwner>(access, committed.Value().Handle());
            if (!view) {
                return false;
            }

            arm = view.Value().Get().Value()->Arm();
        }

        {
            auto part = source.ResolveForWrite<SubobjectPart>(access, arm);
            if (!part) {
                return false;
            }

            part.Value().Get().Value()->count = 7;
        }

        ObjectGraphSaveOptions options;
        options.baseline = baseline;
        options.writeNodeTable = true;
        options.externals = GraphExternalPolicy::Include;
        if (baseline == GraphBaseline::Cooked) {
            options.policy.excludedFlags = static_cast<uint32>(FieldFlags::EditorOnly);
        }

        options.limits = MakeLevelGraphLimits();
        auto saved =
            SaveObjectGraph(allocator, source, access, committed.Value().Handle(), options);
        if (!saved) {
            return false;
        }

        bytes = Move(saved.Value());
        return true;
    }

    Result<UniquePtr<WorldBodyStage>> Begin(Span<const uint8> bytes, const WorldBodyTables& tables,
                                            const WorldBodyLoadOptions& options) noexcept {
        return BeginLevelBody(allocator, target, types, target.OwnerAccess(), bytes, tables,
                              options);
    }

    // 세 단계를 끝까지 한다. 성공하면 root의 arm count다(실패면 -1과 오류 코드).
    int32 Load(Span<const uint8> bytes, const WorldBodyTables& tables,
               const WorldBodyLoadOptions& options, ErrorCode& error) noexcept {
        error = ErrorCode::None;
        auto stage = Begin(bytes, tables, options);
        if (!stage) {
            error = stage.Error();
            return -1;
        }

        if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
            error = valid.Error();
            return -1;
        }

        ConstructionContext transaction(target, target.OwnerAccess());
        auto root = CommitLevelBody(*stage.Value(), transaction, {});
        if (!root) {
            error = root.Error();
            return -1;
        }

        auto view = target.Resolve<SubobjectOwner>(target.OwnerAccess(), root.Value().Handle());
        if (!view) {
            error = view.Error();
            return -1;
        }

        const ObjectHandle arm = view.Value().Get().Value()->Arm();
        auto part = target.Resolve<SubobjectPart>(target.OwnerAccess(), arm);
        if (!part) {
            error = part.Error();
            return -1;
        }

        return part.Value().Get().Value()->count;
    }

    Allocator& allocator;
    TypeRegistry types;
    ObjectRegistry source;
    ObjectRegistry target;
};

WorldBodyTables Tables(const WorldBodyDescription& description) noexcept {
    return WorldBodyTables{description.types.View(), description.subobjects.View()};
}

// 진단만 받는 hook이다(Editor 읽기 전용 해석에 필요하다).
struct QuietHooks final : FieldCodecHooks {};

} // namespace

// 본문 graph 한도는 이름 있는 상수이고 외부 참조는 0이다.
TEST(LevelBody_GraphLimits) {
    const ObjectGraphLimits limits = MakeLevelGraphLimits();
    CHECK(limits.maxObjects == MaxLevelObjects && MaxLevelObjects == 1u << 20);
    CHECK(limits.maxExternalReferences == 0);
    CHECK(limits.maxTotalFields == MaxLevelTotalFields);
    CHECK(limits.maxTotalElements == MaxLevelTotalElements);
    CHECK(limits.maxBytes == MaxLevelBodyBytes && limits.maxValueBytes == MaxLevelValueBytes);
    CHECK(limits.maxWork ==
          8 * (uint64{MaxLevelTotalFields} + uint64{MaxLevelTotalElements} + MaxLevelBodyBytes));
}

// 표 만들기와 왕복: 타입 행은 노드 타입마다 하나(TypeId 정렬 — 소유·scene 부품·부품), subobject
// 행은 선언 subobject마다 하나, 노드 수는 넷이다. Editor·Cooked 구성 모두 같은 표로 다시 읽으면
// 저장 값(arm 7)이 돌아온다.
TEST(LevelBody_DescribeAndRoundTrip) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Start());
        const GraphBaseline baselines[] = {GraphBaseline::Editor, GraphBaseline::Cooked};
        for (const GraphBaseline baseline : baselines) {
            const ClassDefaultsConfiguration configuration =
                baseline == GraphBaseline::Editor ? ClassDefaultsConfiguration::Editor
                                                  : ClassDefaultsConfiguration::Cooked;
            Array<uint8> body(allocator);
            REQUIRE(scene.SaveBody(baseline, body));
            WorldBodyDescription description(allocator);
            REQUIRE(DescribeLevelBody(allocator, scene.source, scene.types,
                                      scene.source.OwnerAccess(), body.View(), configuration,
                                      description));
            CHECK(description.objectCount == 4);
            REQUIRE(description.types.Size() == 3);
            for (usize index = 1; index < description.types.Size(); ++index) {
                const Guid& left = description.types[index - 1].type;
                const Guid& right = description.types[index].type;
                CHECK(left.high < right.high || (left.high == right.high && left.low < right.low));
            }

            for (const WorldBodyType& row : description.types) {
                CHECK(row.schemaVersion == 1);
                CHECK(row.classDefaults != ContentHash{});
            }

            REQUIRE(description.subobjects.Size() == 3);
            for (const WorldBodySubobject& row : description.subobjects) {
                CHECK(row.owner == TypeIdOf<SubobjectOwner>());
            }

            WorldBodyLoadOptions options;
            options.configuration = configuration;
            ErrorCode error = ErrorCode::None;
            CHECK(scene.Load(body.View(), Tables(description), options, error) == 7);
            CHECK(error == ErrorCode::None);
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 표 손상은 CorruptData·CorruptPackage다: 정렬 위반·없는 subobject Guid(1단계), 노드 타입이 표에
// 없음·쓰이지 않는 행·subobject 행 빠짐·노드 버전과 다른 행(2단계), 본문 byte 손상(2단계).
TEST(LevelBody_TableAndByteCorruption) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Start());
        Array<uint8> body(allocator);
        REQUIRE(scene.SaveBody(GraphBaseline::Editor, body));
        WorldBodyDescription description(allocator);
        REQUIRE(DescribeLevelBody(allocator, scene.source, scene.types, scene.source.OwnerAccess(),
                                  body.View(), ClassDefaultsConfiguration::Editor, description));
        WorldBodyLoadOptions options;
        options.configuration = ClassDefaultsConfiguration::Editor;
        AssetDiagnosticCode diagnostic = AssetDiagnosticCode::None;
        options.diagnostic = &diagnostic;
        auto expectCorrupt = [&](const Array<WorldBodyType>& types,
                                 const Array<WorldBodySubobject>& subobjects,
                                 Span<const uint8> bytes) noexcept {
            ErrorCode error = ErrorCode::None;
            diagnostic = AssetDiagnosticCode::None;
            CHECK(scene.Load(bytes, WorldBodyTables{types.View(), subobjects.View()}, options,
                             error) == -1);
            CHECK(error == ErrorCode::CorruptData);
            CHECK(diagnostic == AssetDiagnosticCode::CorruptPackage);
        };
        auto copyTypes = [&]() noexcept {
            Array<WorldBodyType> copy(allocator);
            CHECK(copy.TryAppend(description.types.View()));
            return copy;
        };
        auto copySubobjects = [&]() noexcept {
            Array<WorldBodySubobject> copy(allocator);
            CHECK(copy.TryAppend(description.subobjects.View()));
            return copy;
        };

        // 정렬 위반(두 행 바꿈).
        {
            Array<WorldBodyType> swapped = copyTypes();
            const WorldBodyType first = swapped[0];
            swapped[0] = swapped[1];
            swapped[1] = first;
            expectCorrupt(swapped, description.subobjects, body.View());
        }

        // 노드 타입이 표에 없음(행 하나 뺌).
        {
            Array<WorldBodyType> missing = copyTypes();
            REQUIRE(missing.TryRemoveAt(0));
            expectCorrupt(missing, description.subobjects, body.View());
        }

        // 쓰이지 않는 행: 등록됐지만 본문에 없는 타입 행을 정렬 자리에 더한다(Editor는 지문 차이를
        // 진단만 하므로 2단계까지 간다).
        {
            Array<WorldBodyType> extra = copyTypes();
            WorldBodyType unused;
            unused.type = TypeIdOf<SubobjectOwnerChild>();
            unused.schemaVersion = 1;
            usize at = 0;
            while (at < extra.Size() && (extra[at].type.high < unused.type.high ||
                                         (extra[at].type.high == unused.type.high &&
                                          extra[at].type.low < unused.type.low))) {
                ++at;
            }

            REQUIRE(extra.TryInsert(unused, at));
            expectCorrupt(extra, description.subobjects, body.View());
        }

        // subobject 행 빠짐(2단계)·없는 Guid(1단계).
        {
            Array<WorldBodySubobject> missing = copySubobjects();
            REQUIRE(missing.TryRemoveAt(0));
            expectCorrupt(description.types, missing, body.View());
            Array<WorldBodySubobject> unknown = copySubobjects();
            unknown[0].subobject = Guid{0x5eed, 0x5eed};
            Array<WorldBodySubobject> sorted(allocator);
            REQUIRE(sorted.TryPushBack(unknown[0]));
            expectCorrupt(description.types, sorted, body.View());
        }

        // 본문 byte 손상(뒤를 자름).
        {
            Array<uint8> truncated(allocator);
            REQUIRE(truncated.TryAppend(Span<const uint8>(body.Data(), body.Size() - 7)));
            expectCorrupt(description.types, description.subobjects, truncated.View());
        }

        CHECK(scene.target.Stats().liveObjects == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 버전·기본값 판정(2.5절): 모르는 타입 NotFound, 낮은 저장 버전 UnsupportedVersion, 높은 버전 —
// Cooked UnsupportedVersion·Editor hooks 없음 NewerVersion·Editor hooks 있음 읽기 전용, 기본값 지문
// 다름 — Cooked UnsupportedVersion·Editor 진단 뒤 계속(왕복 성공).
TEST(LevelBody_VersionAndDefaultsVerdicts) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Start());
        Array<uint8> body(allocator);
        REQUIRE(scene.SaveBody(GraphBaseline::Editor, body));
        WorldBodyDescription description(allocator);
        REQUIRE(DescribeLevelBody(allocator, scene.source, scene.types, scene.source.OwnerAccess(),
                                  body.View(), ClassDefaultsConfiguration::Editor, description));
        AssetDiagnosticCode diagnostic = AssetDiagnosticCode::None;
        auto begin = [&](const Array<WorldBodyType>& types, ClassDefaultsConfiguration config,
                         FieldCodecHooks* hooks) noexcept {
            WorldBodyLoadOptions options;
            options.configuration = config;
            options.hooks = hooks;
            options.diagnostic = &diagnostic;
            diagnostic = AssetDiagnosticCode::None;
            return scene.Begin(
                body.View(), WorldBodyTables{types.View(), description.subobjects.View()}, options);
        };
        auto edited = [&](auto&& change) noexcept {
            Array<WorldBodyType> copy(allocator);
            CHECK(copy.TryAppend(description.types.View()));
            change(copy[0]);
            return copy;
        };

        {
            Array<WorldBodyType> unknown(allocator);
            WorldBodyType row;
            row.type = UnknownType;
            row.schemaVersion = 1;
            REQUIRE(unknown.TryPushBack(row));
            auto stage = begin(unknown, ClassDefaultsConfiguration::Cooked, nullptr);
            CHECK(!stage && stage.Error() == ErrorCode::NotFound);
        }

        {
            auto lower = edited([](WorldBodyType& row) noexcept { row.schemaVersion = 0; });
            auto stage = begin(lower, ClassDefaultsConfiguration::Editor, nullptr);
            CHECK(!stage && stage.Error() == ErrorCode::Unsupported &&
                  diagnostic == AssetDiagnosticCode::UnsupportedVersion);
        }

        {
            auto higher = edited([](WorldBodyType& row) noexcept { row.schemaVersion = 2; });
            auto cooked = begin(higher, ClassDefaultsConfiguration::Cooked, nullptr);
            CHECK(!cooked && cooked.Error() == ErrorCode::Unsupported &&
                  diagnostic == AssetDiagnosticCode::UnsupportedVersion);
            auto bare = begin(higher, ClassDefaultsConfiguration::Editor, nullptr);
            CHECK(!bare && bare.Error() == ErrorCode::Unsupported &&
                  diagnostic == AssetDiagnosticCode::NewerVersion);
            QuietHooks hooks;
            auto readOnly = begin(higher, ClassDefaultsConfiguration::Editor, &hooks);
            REQUIRE(readOnly);
            CHECK(readOnly.Value()->ReadOnly());
            // 표 버전이 실제 노드 버전과 달라 2단계가 손상으로 본다.
            CHECK(ValidateWorldBody(*readOnly.Value()).Error() == ErrorCode::CorruptData);
        }

        {
            auto changed = edited([](WorldBodyType& row) noexcept {
                row.classDefaults = ContentHash{};
                row.classDefaults.bytes[0] = 1;
            });
            auto cooked = begin(changed, ClassDefaultsConfiguration::Cooked, nullptr);
            CHECK(!cooked && diagnostic == AssetDiagnosticCode::UnsupportedVersion);
            WorldBodyLoadOptions options;
            options.configuration = ClassDefaultsConfiguration::Editor;
            ErrorCode error = ErrorCode::None;
            CHECK(scene.Load(body.View(),
                             WorldBodyTables{changed.View(), description.subobjects.View()},
                             options, error) == 7);
            auto stage = begin(changed, ClassDefaultsConfiguration::Editor, nullptr);
            REQUIRE(stage);
            REQUIRE(stage.Value()->ChangedDefaultTypes().Size() == 1);
            CHECK(stage.Value()->ChangedDefaultTypes()[0] == changed[0].type);
            CHECK(!stage.Value()->ReadOnly());
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 단계 순서와 prepare: Validate 전 Commit·Validate 두 번은 InvalidArgument, prepare는 Commit 전에
// 노드 넷을 받고 그 실패는 공개하지 않는다(트랜잭션 소멸이 되돌린다).
TEST(LevelBody_StageOrderAndPrepare) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Start());
        Array<uint8> body(allocator);
        REQUIRE(scene.SaveBody(GraphBaseline::Editor, body));
        WorldBodyDescription description(allocator);
        REQUIRE(DescribeLevelBody(allocator, scene.source, scene.types, scene.source.OwnerAccess(),
                                  body.View(), ClassDefaultsConfiguration::Editor, description));
        WorldBodyLoadOptions options;
        options.configuration = ClassDefaultsConfiguration::Editor;
        struct Seen {
            usize nodes = 0;
            ErrorCode fail = ErrorCode::None;
        } seen;
        WorldBodyPrepare prepare;
        prepare.user = &seen;
        prepare.prepare = [](ConstructionContext&, Span<const ObjectHandle> nodes,
                             void* user) noexcept -> Result<void> {
            auto& state = *static_cast<Seen*>(user);
            state.nodes = nodes.Size();
            return state.fail == ErrorCode::None ? Result<void>::Success()
                                                 : Result<void>::Failure(state.fail);
        };

        {
            auto stage = scene.Begin(body.View(), Tables(description), options);
            REQUIRE(stage);
            ConstructionContext transaction(scene.target, scene.target.OwnerAccess());
            CHECK(CommitLevelBody(*stage.Value(), transaction, prepare).Error() ==
                  ErrorCode::InvalidArgument);
            REQUIRE(ValidateWorldBody(*stage.Value()));
            CHECK(stage.Value()->NodeCount() == 4);
            CHECK(ValidateWorldBody(*stage.Value()).Error() == ErrorCode::InvalidArgument);
        }

        {
            seen.fail = ErrorCode::Busy;
            auto stage = scene.Begin(body.View(), Tables(description), options);
            REQUIRE(stage && ValidateWorldBody(*stage.Value()));
            {
                ConstructionContext transaction(scene.target, scene.target.OwnerAccess());
                CHECK(CommitLevelBody(*stage.Value(), transaction, prepare).Error() ==
                      ErrorCode::Busy);
            }

            CHECK(seen.nodes == 4);
            REQUIRE(scene.target.Collect(scene.target.OwnerAccess()));
            CHECK(scene.target.Stats().liveObjects == 0 &&
                  scene.target.Stats().reservedObjects == 0);
        }

        {
            seen.fail = ErrorCode::None;
            seen.nodes = 0;
            auto stage = scene.Begin(body.View(), Tables(description), options);
            REQUIRE(stage && ValidateWorldBody(*stage.Value()));
            ConstructionContext transaction(scene.target, scene.target.OwnerAccess());
            auto root = CommitLevelBody(*stage.Value(), transaction, prepare);
            REQUIRE(root);
            CHECK(seen.nodes == 4);
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace level_body_tests_file

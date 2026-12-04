#include <Base/Compiler.h>
#include <ReflectionTestFixtures/ArrayFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/NativeClass.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>

// 리플렉션 base를 둔 native 파생의 객체 그래프 저장·로드 시험이다(ReflectionFoundations 9.1절 B8a,
// LevelPackage 3.6절 LP1). native 파생은 자기 C++ 상태를 metadata에 두지 않으므로
// completeFieldLayout = false이지만, 영속 상태를 더하지 않는 계약이라 조상 배치 선언
// (ancestorFieldLayout)으로 조상 필드만 저장·복원한다(파생 C++ 멤버는 생성자 값). 스키마 버전은
// 조상 것이다. 두 선언이 모두 없는 손 함수표 등록은 저장·로드가 Unsupported다. 등록·필드·경로·
// Trace는 ObjectRuntime 시험(NativeReflectedBaseTests)이 본다.
using namespace rocks;
namespace native_derived_graph_tests_file {

using reflection_fixture::ArrayOwner;
using reflection_fixture::WorldChild;
using reflection_fixture::WorldFixture;

namespace {

class NativeWorldSaver final : public WorldFixture {
    ROCKS_NATIVE_TYPE(NativeWorldSaver, WorldFixture, 0xdc37788ae31d48edull, 0x83e13f6e08b135aaull)

public:
    // 생성자가 조상 필드의 초기값을 바꾼다(노드 Record는 클래스 기본값 차이가 아니라 전체 값이라
    // 저장 값이 그대로 돌아와야 한다).
    NativeWorldSaver() noexcept {
#if ROCKS_WITH_EDITOR_DATA
        note = ConstructedNote;
#endif
    }

    static constexpr int32 ConstructedNote = 3;
    int32 runtimeOnly = 0;
};

// NativeWorldSaver를 다른 ID로 수동 등록하는 별칭이다(같은 native 타입·빌린 필드·생성 Trace).
constexpr TypeId SaverLayoutId{0x90d21ad8e18542f1ull, 0xb306a68e5cfdf4cfull};

// 손 함수표의 배치 선언이다.
enum class SaverLayout : uint8 {
    None,     // 둘 다 없음(저장·로드 Unsupported)
    Complete, // completeFieldLayout
    Ancestor  // ancestorFieldLayout(RegisterNativeClass와 같은 선언)
};

// RegisterNativeClass<NativeWorldSaver>와 배치 선언·스키마 버전만 다르게 등록한다.
Result<TypeRegistrationToken> RegisterSaverLayout(TypeRegistry& types, SaverLayout layout,
                                                  uint32 version = 1) noexcept {
    TypeSchema schema;
    schema.id = SaverLayoutId;
    schema.version = version;
    schema.name = Span<const char>("NativeWorldSaverLayout", 22);
    schema.baseType = TypeIdOf<WorldFixture>();
    schema.flags = static_cast<uint32>(TypeFlags::WorldOnly);
    schema.fields = GeneratedType<WorldFixture>::Schema().fields;
    RuntimeTypeOps ops = MakeRuntimeTypeOps<NativeWorldSaver>();
    ops.fields = GeneratedType<WorldFixture>::Ops().fields;
    ops.nativeBaseType = NativeTypeKey<WorldFixture>();
    ops.trace = [](const Object& object, TraceVisitor& visitor) noexcept {
        GeneratedType<WorldFixture>::Trace(static_cast<const WorldFixture&>(object), visitor);
    };
    ops.completeFieldLayout = layout == SaverLayout::Complete;
    ops.ancestorFieldLayout = layout == SaverLayout::Ancestor;
    return types.Register(schema, Move(ops));
}

} // namespace

TEST(NativeReflectedBase_GraphSaveUsesAncestorLayout) {
    SystemAllocator allocator;
    TypeRegistry source(allocator);
    TypeRegistry target(allocator);
    {
        ModuleRegistration sourceModules(source, allocator);
        ModuleRegistration targetModules(target, allocator);
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(sourceModules));
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(targetModules));
        auto sourceToken = RegisterNativeClass<NativeWorldSaver>(source);
        auto targetToken = RegisterNativeClass<NativeWorldSaver>(target);
        REQUIRE(sourceToken && targetToken);
        {
            // 필드·codec은 빌린 생성 thunk이고, 완전한 배치가 아니라 조상 배치 선언이며, 스키마
            // 버전은 조상(WorldFixture — Version = 2) 것이다.
            auto lease = source.Acquire(ObjectTypeIdOf<NativeWorldSaver>());
            REQUIRE(lease);
            CHECK(!lease.Value().Ops().completeFieldLayout);
            CHECK(lease.Value().Ops().ancestorFieldLayout);
            CHECK(lease.Value().Schema().version == GeneratedType<WorldFixture>::Schema().version &&
                  lease.Value().Schema().version == 2);
            CHECK(lease.Value().Schema().fields.Size() == lease.Value().Ops().fields.Size());
            for (const RuntimeFieldOps& field : lease.Value().Ops().fields) {
                CHECK(field.encode != nullptr && field.decode != nullptr);
            }
        }

        Array<uint8> rooted(allocator);
        Array<uint8> reached(allocator);
        {
            ObjectRegistry objects(allocator, source, {0x4e53, 1});
            const auto access = objects.OwnerAccess();
            {
                auto native =
                    objects.NewObject<WorldFixture>(access, ObjectTypeIdOf<NativeWorldSaver>());
                auto owner = objects.NewObject<ArrayOwner>(access, TypeIdOf<ArrayOwner>());
                REQUIRE(native && owner);
                {
                    auto borrowed =
                        objects.Resolve<NativeWorldSaver>(access, native.Value().Handle());
                    REQUIRE(borrowed);
                    auto pointer = borrowed.Value().Get();
                    REQUIRE(pointer);
                    // 파생 C++ 멤버는 저장하지 않는다(로드 뒤 생성자 값). 조상 필드는 생성자
                    // 값(3)이 아닌 조상 기본값(0)으로 되돌려 저장한다 — 로드가 생성자 값으로 남기면
                    // 안 된다.
                    pointer.Value()->runtimeOnly = 9;
#if ROCKS_WITH_EDITOR_DATA
                    CHECK(pointer.Value()->note == NativeWorldSaver::ConstructedNote);
                    pointer.Value()->note = 0;
#endif
                }

                // native 파생 루트와, 생성 타입 그래프가 닿는 native 파생 객체 모두 저장된다.
                auto saved = SaveObjectGraph(allocator, objects, access, native.Value().Handle());
                REQUIRE(saved);
                rooted = Move(saved.Value());
                {
                    auto borrowed = objects.Resolve<ArrayOwner>(access, owner.Value().Handle());
                    REQUIRE(borrowed);
                    auto pointer = borrowed.Value().Get();
                    REQUIRE(pointer);
                    REQUIRE(objects.AddReference(access, owner.Value().Handle(),
                                                 pointer.Value()->required,
                                                 native.Value().Handle()));
                }

                auto owned = SaveObjectGraph(allocator, objects, access, owner.Value().Handle());
                REQUIRE(owned);
                reached = Move(owned.Value());
            }

            REQUIRE(objects.Shutdown(access));
        }

        {
            // 다른 등록 저장소의 RegisterNativeClass로 읽으면 같은 native 타입·조상 필드 값이다.
            ObjectRegistry objects(allocator, target, {0x4e53, 5});
            const auto access = objects.OwnerAccess();
            {
                auto loaded = LoadObjectGraph(allocator, objects, target, access, rooted.View());
                REQUIRE(loaded);
                auto borrowed = objects.Resolve<NativeWorldSaver>(access, loaded.Value().Handle());
                REQUIRE(borrowed);
                auto pointer = borrowed.Value().Get();
                REQUIRE(pointer);
                CHECK(pointer.Value()->runtimeOnly == 0);
#if ROCKS_WITH_EDITOR_DATA
                CHECK(pointer.Value()->note == 0);
#endif
                auto viaOwner = LoadObjectGraph(allocator, objects, target, access, reached.View());
                REQUIRE(viaOwner);
            }

            REQUIRE(objects.Shutdown(access));
        }

        REQUIRE(source.Unregister(sourceToken.Value()));
        REQUIRE(target.Unregister(targetToken.Value()));
        REQUIRE(sourceModules.Unregister());
        REQUIRE(targetModules.Unregister());
    }

    CHECK(source.Shutdown());
    CHECK(target.Shutdown());
}

// 원인은 레이아웃 선언이다: 같은 C++ 타입·같은 빌린 필드를 completeFieldLayout = true로 등록한
// 별칭은 저장되고, 그 그래프를 배치 선언이 없는 손 함수표 등록으로 로드하면 Unsupported, 완전한
// 배치나 조상 배치 선언이 있으면 값까지 복원된다. 조상 배치 노드도 스키마 버전 판정은 같다 —
// 저장 버전이 등록 버전보다 낮으면(클래스 마이그레이션 없음) Unsupported다.
TEST(NativeReflectedBase_GraphLoadIsUnsupportedWithoutLayout) {
    SystemAllocator allocator;
    TypeRegistry source(allocator);
    TypeRegistry target(allocator);
    {
        ModuleRegistration sourceModules(source, allocator);
        ModuleRegistration targetModules(target, allocator);
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(sourceModules));
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(targetModules));
        auto complete = RegisterSaverLayout(source, SaverLayout::Complete, 2);
        REQUIRE(complete);
        Array<uint8> graph(allocator);
        {
            ObjectRegistry objects(allocator, source, {0x4e53, 2});
            const auto access = objects.OwnerAccess();
            {
                auto saver = objects.NewObject<NativeWorldSaver>(access, SaverLayoutId);
                REQUIRE(saver);
                {
                    auto borrowed =
                        objects.Resolve<NativeWorldSaver>(access, saver.Value().Handle());
                    REQUIRE(borrowed);
                    auto pointer = borrowed.Value().Get();
                    REQUIRE(pointer);
#if ROCKS_WITH_EDITOR_DATA
                    pointer.Value()->note = 5;
#endif
                }

                auto saved = SaveObjectGraph(allocator, objects, access, saver.Value().Handle());
                REQUIRE(saved);
                graph = Move(saved.Value());
            }

            REQUIRE(objects.Shutdown(access));
        }

        {
            auto incomplete = RegisterSaverLayout(target, SaverLayout::None, 2);
            REQUIRE(incomplete);
            {
                ObjectRegistry objects(allocator, target, {0x4e53, 3});
                CHECK(
                    LoadObjectGraph(allocator, objects, target, objects.OwnerAccess(), graph.View())
                        .Error() == ErrorCode::Unsupported);
                CHECK(objects.Stats().liveObjects == 0);
                REQUIRE(objects.Shutdown(objects.OwnerAccess()));
            }

            REQUIRE(target.Unregister(incomplete.Value()));
        }

        {
            for (uint32 version = 2; version <= 3; ++version) {
                auto ancestor = RegisterSaverLayout(target, SaverLayout::Ancestor, version);
                REQUIRE(ancestor);
                {
                    ObjectRegistry objects(allocator, target, {0x4e53, 6});
                    {
                        auto loaded = LoadObjectGraph(allocator, objects, target,
                                                      objects.OwnerAccess(), graph.View());
                        CHECK(version == 2 ? static_cast<bool>(loaded)
                                           : loaded.Error() == ErrorCode::Unsupported);
                    }

                    REQUIRE(objects.Shutdown(objects.OwnerAccess()));
                }

                REQUIRE(target.Unregister(ancestor.Value()));
            }

            auto declared = RegisterSaverLayout(target, SaverLayout::Complete, 2);
            REQUIRE(declared);
            {
                ObjectRegistry objects(allocator, target, {0x4e53, 4});
                const auto access = objects.OwnerAccess();
                {
                    auto loaded = LoadObjectGraph(allocator, objects, target, access, graph.View());
                    REQUIRE(loaded);
                    auto borrowed =
                        objects.Resolve<NativeWorldSaver>(access, loaded.Value().Handle());
                    REQUIRE(borrowed);
                    auto pointer = borrowed.Value().Get();
                    REQUIRE(pointer);
#if ROCKS_WITH_EDITOR_DATA
                    CHECK(pointer.Value()->note == 5);
#endif
                }

                REQUIRE(objects.Shutdown(access));
            }

            REQUIRE(target.Unregister(declared.Value()));
        }

        REQUIRE(source.Unregister(complete.Value()));
        REQUIRE(sourceModules.Unregister());
        REQUIRE(targetModules.Unregister());
    }

    CHECK(source.Shutdown());
    CHECK(target.Shutdown());
}
} // namespace native_derived_graph_tests_file

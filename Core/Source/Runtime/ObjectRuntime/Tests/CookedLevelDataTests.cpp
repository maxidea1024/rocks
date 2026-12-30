#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/CookedLevelData.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ReflectionTestFixtures/CookedLevelFixture.generated.h>
#include <TestSupport/Test.h>
#include <string.h>

// 쿠킹 레벨 데이터 hook 시험이다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.6절 — TNR13b1):
// 생성 코드가 모든 빌드의 칸을 채우고(파생은 기반 hook), hook 유무(노드·타입 — 등록되지 않은 형
// NotFound), 노드 함수가 byte를 넘기고 hook 없음 NotFound(로그 없음)·hook 오류(Error 로그와 그
// 오류)·무효·낡은 handle 오류(로그 없음)이고, hook은 노드 함수가 연 접근 범위 안에서 불린다. 손
// 함수표의 빈 칸은 등록이 기반 사슬에서 물려받는다(3단).
using namespace rocks;
namespace cooked_level_data_tests_file {

namespace {

using reflection_fixture::CookedLevelHolder;
using reflection_fixture::CookedLevelHolderChild;
using reflection_fixture::CookedLevelHolderGrandchild;
using reflection_fixture::CookedLevelPlain;
using reflection_fixture::CookedLevelPoison;

// 이 시험에서 등록하지 않는 형이다.
constexpr TypeId UnregisteredCookedType{0x434f4f4b45440000ull, 0x99};

class CookedLevelLogSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        errors +=
            event.category == StringView("Object.CookedLevelData") && event.level == LogLevel::Error
                ? 1u
                : 0u;
        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 errors = 0;
};

// 시험 하나의 문맥이다: 로그 sink 설치, 타입 등록, 객체 만들기.
struct CookedLevelFixture {
    explicit CookedLevelFixture(SystemAllocator& allocator_) noexcept
        : allocator(allocator_), logs(logAllocator, LogConfig()), types(allocator_),
          registry(allocator_, types, {0x434f4f4b, 1}) {
    }

    static LogSystemConfig LogConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Trace;
        return config;
    }

    bool Start() noexcept {
        if (!logs.AddSink(sink) || !logs.Start()) {
            return false;
        }

        return GeneratedType<CookedLevelHolder>::Register(types) &&
               GeneratedType<CookedLevelHolderChild>::Register(types) &&
               GeneratedType<CookedLevelHolderGrandchild>::Register(types) &&
               GeneratedType<CookedLevelPlain>::Register(types);
    }

    template <class T>
    RootRef<T> Make() noexcept {
        auto created = registry.NewObject<T>(access, TypeIdOf<T>(), {}, {});
        return created ? Move(created.Value()) : RootRef<T>();
    }

    // handle의 CookedLevelHolder(파생 포함)다.
    CookedLevelHolder* Holder(ObjectHandle object) noexcept {
        auto borrowed = registry.Resolve<CookedLevelHolder>(access, object);
        if (!borrowed) {
            return nullptr;
        }

        auto target = borrowed.Value().Get();
        return target ? target.Value() : nullptr;
    }

    uint32 Errors() noexcept {
        logs.Pump();
        return sink.errors;
    }

    SystemAllocator& allocator;
    SystemAllocator logAllocator;
    CookedLevelLogSink sink;
    LogSystem logs;
    LogInstallScope installed{logs};
    TypeRegistry types;
    ObjectRegistry registry;
    ObjectAccessContext access = registry.OwnerAccess();
};

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    return left.Size() == right.Size() &&
           (left.Size() == 0 || memcmp(left.Data(), right.Data(), left.Size()) == 0);
}

} // namespace

// 생성 코드가 칸을 채우고 hook 유무는 노드·타입으로 같다. 등록되지 않은 형은 NotFound다.
TEST(CookedLevelData_HookPresence) {
    SystemAllocator allocator;
    CookedLevelFixture fixture(allocator);
    REQUIRE(fixture.Start());
    CHECK(GeneratedType<CookedLevelHolder>::Ops().readCookedLevelData != nullptr);
    CHECK(GeneratedType<CookedLevelPlain>::Ops().readCookedLevelData == nullptr);
    // 파생의 생성 코드도 기반 private hook을 본다(GeneratedType은 모든 리플렉션 형의 friend다).
    CHECK(GeneratedType<CookedLevelHolderChild>::Ops().readCookedLevelData != nullptr);
    CHECK(GeneratedType<CookedLevelHolderGrandchild>::Ops().readCookedLevelData != nullptr);
    auto grandchildType =
        TypeHasCookedLevelData(fixture.types, TypeIdOf<CookedLevelHolderGrandchild>());
    REQUIRE(grandchildType);
    CHECK(grandchildType.Value());
    RootRef<CookedLevelHolder> holder = fixture.Make<CookedLevelHolder>();
    RootRef<CookedLevelHolderChild> child = fixture.Make<CookedLevelHolderChild>();
    RootRef<CookedLevelPlain> plain = fixture.Make<CookedLevelPlain>();
    REQUIRE(!holder.Handle().IsNull() && !child.Handle().IsNull() && !plain.Handle().IsNull());
    auto hooked = HasCookedLevelData(fixture.registry, fixture.access, holder.Handle());
    auto childHooked = HasCookedLevelData(fixture.registry, fixture.access, child.Handle());
    auto plainHooked = HasCookedLevelData(fixture.registry, fixture.access, plain.Handle());
    REQUIRE(hooked && childHooked && plainHooked);
    CHECK(hooked.Value() && childHooked.Value() && !plainHooked.Value());

    auto typeHooked = TypeHasCookedLevelData(fixture.types, TypeIdOf<CookedLevelHolder>());
    auto typeChild = TypeHasCookedLevelData(fixture.types, TypeIdOf<CookedLevelHolderChild>());
    auto typePlain = TypeHasCookedLevelData(fixture.types, TypeIdOf<CookedLevelPlain>());
    REQUIRE(typeHooked && typeChild && typePlain);
    CHECK(typeHooked.Value() && typeChild.Value() && !typePlain.Value());
    CHECK(TypeHasCookedLevelData(fixture.types, UnregisteredCookedType).Error() ==
          ErrorCode::NotFound);
    CHECK(!HasCookedLevelData(fixture.registry, fixture.access, ObjectHandle{}));
    CHECK(fixture.Errors() == 0);
}

// 노드 함수: byte를 hook에 넘기고(빈 byte 포함), 파생은 기반 hook으로, hook 없음 NotFound(로그
// 없음), hook 오류는 그 오류와 Error 로그, 무효 handle은 그 오류다.
TEST(CookedLevelData_ReadNode) {
    SystemAllocator allocator;
    CookedLevelFixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<CookedLevelHolder> holder = fixture.Make<CookedLevelHolder>();
    RootRef<CookedLevelHolderChild> child = fixture.Make<CookedLevelHolderChild>();
    RootRef<CookedLevelPlain> plain = fixture.Make<CookedLevelPlain>();
    REQUIRE(!holder.Handle().IsNull() && !child.Handle().IsNull() && !plain.Handle().IsNull());

    const uint8 bytes[] = {0x11, 0x22, 0x33};
    REQUIRE(ReadNodeCookedLevelData(fixture.registry, fixture.access, holder.Handle(),
                                    Span<const uint8>(bytes, sizeof(bytes))));
    CookedLevelHolder* read = fixture.Holder(holder.Handle());
    REQUIRE(read != nullptr);
    CHECK(read->reads == 1 && SameBytes(read->cooked.View(), Span<const uint8>(bytes, 3)));
    // 시험은 접근 범위를 열지 않는다 — hook이 본 문맥은 노드 함수가 연 범위다.
    CHECK(read->scope == fixture.access.context);
    CHECK(!ObjectAccessScope::Current());
    REQUIRE(ReadNodeCookedLevelData(fixture.registry, fixture.access, holder.Handle(),
                                    Span<const uint8>()));
    CHECK(read->reads == 2 && read->cooked.IsEmpty());

    REQUIRE(ReadNodeCookedLevelData(fixture.registry, fixture.access, child.Handle(),
                                    Span<const uint8>(bytes, 1)));
    CookedLevelHolder* childRead = fixture.Holder(child.Handle());
    REQUIRE(childRead != nullptr);
    CHECK(childRead->reads == 1 &&
          SameBytes(childRead->cooked.View(), Span<const uint8>(bytes, 1)));

    RootRef<CookedLevelHolderGrandchild> grandchild = fixture.Make<CookedLevelHolderGrandchild>();
    REQUIRE(!grandchild.Handle().IsNull());
    REQUIRE(ReadNodeCookedLevelData(fixture.registry, fixture.access, grandchild.Handle(),
                                    Span<const uint8>(bytes, 2)));
    CookedLevelHolder* grandchildRead = fixture.Holder(grandchild.Handle());
    REQUIRE(grandchildRead != nullptr);
    CHECK(grandchildRead->reads == 1 &&
          SameBytes(grandchildRead->cooked.View(), Span<const uint8>(bytes, 2)));

    CHECK(ReadNodeCookedLevelData(fixture.registry, fixture.access, plain.Handle(),
                                  Span<const uint8>(bytes, sizeof(bytes)))
              .Error() == ErrorCode::NotFound);
    CHECK(fixture.Errors() == 0);

    const uint8 poison[] = {CookedLevelPoison, 0x01};
    CHECK(ReadNodeCookedLevelData(fixture.registry, fixture.access, holder.Handle(),
                                  Span<const uint8>(poison, sizeof(poison)))
              .Error() == ErrorCode::CorruptData);
    CHECK(read->reads == 3 && read->cooked.IsEmpty());
    CHECK(fixture.Errors() == 1);

    CHECK(!ReadNodeCookedLevelData(fixture.registry, fixture.access, ObjectHandle{},
                                   Span<const uint8>(bytes, sizeof(bytes))));
}

// 회수된 노드(낡은 handle)는 유무·읽기 모두 같은 조회 오류이고 로그가 없다(호출자가 알린다).
TEST(CookedLevelData_StaleNode) {
    SystemAllocator allocator;
    CookedLevelFixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<CookedLevelHolder> holder = fixture.Make<CookedLevelHolder>();
    REQUIRE(!holder.Handle().IsNull());
    const ObjectHandle stale = holder.Handle();
    holder.Reset();
    REQUIRE(fixture.registry.Collect(fixture.access));

    auto hooked = HasCookedLevelData(fixture.registry, fixture.access, stale);
    const uint8 bytes[] = {0x11};
    auto read = ReadNodeCookedLevelData(fixture.registry, fixture.access, stale,
                                        Span<const uint8>(bytes, sizeof(bytes)));
    REQUIRE(!hooked && !read);
    CHECK(hooked.Error() == read.Error());
    CHECK(fixture.Errors() == 0);
}

// 등록: 손 함수표의 빈 칸은 기반에서 물려받고(사슬을 따라 — 중간 형이 물려받은 칸을 손자가
// 받는다), 기반도 비면 비어 있다. 생성 칸은 파생도 채우므로 칸을 비운 함수표로 본다.
TEST(CookedLevelData_HookInheritance) {
    SystemAllocator allocator;
    TypeRegistry fresh(allocator);
    REQUIRE(fresh.Register(GeneratedType<CookedLevelHolder>::Schema(),
                           GeneratedType<CookedLevelHolder>::Ops()));
    RuntimeTypeOps bare = GeneratedType<CookedLevelHolderChild>::Ops();
    bare.readCookedLevelData = nullptr;
    REQUIRE(fresh.Register(GeneratedType<CookedLevelHolderChild>::Schema(), bare));
    auto base = fresh.Acquire(TypeIdOf<CookedLevelHolder>());
    auto derived = fresh.Acquire(TypeIdOf<CookedLevelHolderChild>());
    REQUIRE(base && derived);
    CHECK(base.Value().Ops().readCookedLevelData != nullptr);
    CHECK(derived.Value().Ops().readCookedLevelData == base.Value().Ops().readCookedLevelData);
    RuntimeTypeOps bareGrandchild = GeneratedType<CookedLevelHolderGrandchild>::Ops();
    bareGrandchild.readCookedLevelData = nullptr;
    REQUIRE(fresh.Register(GeneratedType<CookedLevelHolderGrandchild>::Schema(), bareGrandchild));
    auto grandchild = fresh.Acquire(TypeIdOf<CookedLevelHolderGrandchild>());
    REQUIRE(grandchild);
    CHECK(grandchild.Value().Ops().readCookedLevelData == base.Value().Ops().readCookedLevelData);

    TypeRegistry empty(allocator);
    RuntimeTypeOps bareBase = GeneratedType<CookedLevelHolder>::Ops();
    bareBase.readCookedLevelData = nullptr;
    REQUIRE(empty.Register(GeneratedType<CookedLevelHolder>::Schema(), bareBase));
    REQUIRE(empty.Register(GeneratedType<CookedLevelHolderChild>::Schema(), bare));
    auto emptyDerived = empty.Acquire(TypeIdOf<CookedLevelHolderChild>());
    REQUIRE(emptyDerived);
    CHECK(emptyDerived.Value().Ops().readCookedLevelData == nullptr);
}

} // namespace cooked_level_data_tests_file

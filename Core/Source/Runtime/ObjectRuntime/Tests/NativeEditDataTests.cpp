#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <ReflectionTestFixtures/EditFixture.generated.h>
#include <ReflectionTestFixtures/NativeEditFixture.generated.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/NativeEditData.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// native 편집 데이터 블록 시험이다(Docs/Design/ChangeNotification.ko.md CN-D30, Docs/Design/
// RocksStrata/40-PeerRequests.ko.md 40.6절 — NP1): 왕복(hook 있는 노드만 레코드), 빈 블록, 손상
// (판·잘림·남는 byte·색인 범위·형 이름 다름·read hook 없음 — CorruptData와 Error 로그), hook 쓰기
// 실패(out 크기 그대로)·읽기 실패(나머지 레코드는 읽고 첫 오류), 상속(파생이 기반 짝을 물려받음),
// 손 함수표의 짝 하나 InvalidArgument.
using namespace rocks;
namespace native_edit_data_tests_file {

#if ROCKS_WITH_EDITOR_DATA
namespace {

using reflection_fixture::EditTarget;
using reflection_fixture::NativeEditHolder;
using reflection_fixture::NativeEditHolderChild;
using reflection_fixture::NativeEditHolderVersion;

// 블록 머리에서 레코드 수가 있는 byte 위치다(판 uint32 다음).
constexpr usize NativeEditRecordCountAt = 4;

class NativeEditLogSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        errors +=
            event.category == StringView("Object.NativeEditData") && event.level == LogLevel::Error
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
struct NativeEditFixture {
    explicit NativeEditFixture(SystemAllocator& allocator_) noexcept
        : allocator(allocator_), logs(logAllocator, LogConfig()), types(allocator_),
          registry(allocator_, types, {0x4e454454, 1}) {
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

        return GeneratedType<EditTarget>::Register(types) &&
               GeneratedType<NativeEditHolder>::Register(types) &&
               GeneratedType<NativeEditHolderChild>::Register(types);
    }

    template <class T>
    RootRef<T> Make() noexcept {
        auto created = registry.NewObject<T>(access, TypeIdOf<T>(), {}, {});
        return created ? Move(created.Value()) : RootRef<T>();
    }

    // handle의 NativeEditHolder(파생 포함)다.
    NativeEditHolder* Holder(ObjectHandle object) noexcept {
        auto borrowed = registry.Resolve<NativeEditHolder>(access, object);
        if (!borrowed) {
            return nullptr;
        }

        auto target = borrowed.Value().Get();
        return target ? target.Value() : nullptr;
    }

    // holder의 payload를 bytes로 채운다.
    bool Fill(ObjectHandle object, Span<const uint8> bytes) noexcept {
        NativeEditHolder* holder = Holder(object);
        if (holder == nullptr) {
            return false;
        }

        holder->payload.Clear();
        return static_cast<bool>(holder->payload.TryAppend(bytes));
    }

    // 지금까지 남은 Object.NativeEditData Error 수다(Manual 로그를 비운 뒤).
    uint32 Errors() noexcept {
        logs.Pump();
        return sink.errors;
    }

    // 지금 등록된 T의 스키마 이름이다(블록 레코드의 형 이름).
    template <class T>
    StringView TypeName() noexcept {
        auto lease = types.Acquire(TypeIdOf<T>());
        if (!lease) {
            return StringView();
        }

        const Span<const char> name = lease.Value().Schema().name;
        return StringView(name.Data(), name.Size());
    }

    SystemAllocator& allocator;
    SystemAllocator logAllocator;
    NativeEditLogSink sink;
    LogSystem logs;
    LogInstallScope installed{logs};
    TypeRegistry types;
    ObjectRegistry registry;
    ObjectAccessContext access = registry.OwnerAccess();
};

bool Equal(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

bool PushUint32(Array<uint8>& out, uint32 value) noexcept {
    const uint8 bytes[] = {static_cast<uint8>(value), static_cast<uint8>(value >> 8),
                           static_cast<uint8>(value >> 16), static_cast<uint8>(value >> 24)};
    return static_cast<bool>(out.TryAppend(Span<const uint8>(bytes, sizeof(bytes))));
}

uint32 ReadUint32At(const Array<uint8>& block, usize at) noexcept {
    return static_cast<uint32>(block[at]) | (static_cast<uint32>(block[at + 1]) << 8) |
           (static_cast<uint32>(block[at + 2]) << 16) | (static_cast<uint32>(block[at + 3]) << 24);
}

// 손으로 만드는 레코드 하나다(손상 시험).
struct HandRecord {
    uint32 index = 0;
    StringView type;
    Span<const uint8> data;
};

bool BuildBlock(Array<uint8>& out, Span<const HandRecord> records) noexcept {
    if (!PushUint32(out, 1) || !PushUint32(out, static_cast<uint32>(records.Size()))) {
        return false;
    }

    for (const HandRecord& record : records) {
        const Span<const uint8> name(reinterpret_cast<const uint8*>(record.type.Data()),
                                     record.type.ByteCount());
        if (!PushUint32(out, record.index) || !PushUint32(out, static_cast<uint32>(name.Size())) ||
            !out.TryAppend(name) || !PushUint32(out, static_cast<uint32>(record.data.Size())) ||
            !out.TryAppend(record.data)) {
            return false;
        }
    }

    return true;
}

ErrorCode ErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

} // namespace

// hook 있는 형(기반·파생)과 없는 형이 섞인 노드: 레코드는 hook 있는 노드만(노드 순서), 블록은 out의
// 기존 byte 뒤에 붙고, Apply가 각 hook에 자기 byte를 돌려준다(hook 없는 노드는 손대지 않는다).
TEST(NativeEditData_RoundTripsHookedNodesOnly) {
    SystemAllocator allocator;
    NativeEditFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto plain = fixture.Make<EditTarget>();
    auto holder = fixture.Make<NativeEditHolder>();
    auto child = fixture.Make<NativeEditHolderChild>();
    REQUIRE(!plain.Handle().IsNull() && !holder.Handle().IsNull() && !child.Handle().IsNull());
    const uint8 first[] = {1, 2, 3};
    const uint8 second[] = {9};
    REQUIRE(fixture.Fill(holder.Handle(), first));
    REQUIRE(fixture.Fill(child.Handle(), second));
    const ObjectHandle nodes[] = {plain.Handle(), holder.Handle(), child.Handle()};

    Array<uint8> block(allocator);
    const uint8 prefix[] = {0xaa, 0xbb};
    REQUIRE(block.TryAppend(Span<const uint8>(prefix, sizeof(prefix))));
    REQUIRE(AppendNativeEditData(fixture.registry, fixture.access, nodes, block));
    REQUIRE(block.Size() > sizeof(prefix));
    CHECK(block[0] == 0xaa && block[1] == 0xbb);
    CHECK(ReadUint32At(block, sizeof(prefix)) == 1);
    CHECK(ReadUint32At(block, sizeof(prefix) + NativeEditRecordCountAt) == 2);
    // 첫 레코드는 노드 1(holder)이다.
    CHECK(ReadUint32At(block, sizeof(prefix) + NativeEditRecordCountAt + 4) == 1);

    fixture.Holder(holder.Handle())->payload.Clear();
    fixture.Holder(child.Handle())->payload.Clear();
    const Span<const uint8> recorded = block.View().Slice(sizeof(prefix), block.Size() - 2);
    REQUIRE(ApplyNativeEditData(fixture.registry, fixture.access, nodes, recorded));
    CHECK(Equal(fixture.Holder(holder.Handle())->payload.View(), first));
    CHECK(Equal(fixture.Holder(child.Handle())->payload.View(), second));
    CHECK(fixture.Holder(holder.Handle())->reads == 1);
    CHECK(fixture.Holder(child.Handle())->reads == 1);
    CHECK(fixture.Errors() == 0);
}

// hook 있는 노드가 없으면 블록은 0 byte이고, 빈 블록 Apply는 아무것도 부르지 않고 성공한다.
TEST(NativeEditData_EmptyBlockWhenNoHookedNodes) {
    SystemAllocator allocator;
    NativeEditFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto plain = fixture.Make<EditTarget>();
    auto holder = fixture.Make<NativeEditHolder>();
    const ObjectHandle plainNodes[] = {plain.Handle()};
    Array<uint8> block(allocator);
    REQUIRE(AppendNativeEditData(fixture.registry, fixture.access, plainNodes, block));
    CHECK(block.Size() == 0);
    REQUIRE(AppendNativeEditData(fixture.registry, fixture.access, {}, block));
    CHECK(block.Size() == 0);

    const ObjectHandle holderNodes[] = {holder.Handle()};
    REQUIRE(ApplyNativeEditData(fixture.registry, fixture.access, holderNodes, {}));
    CHECK(fixture.Holder(holder.Handle())->reads == 0);
    CHECK(fixture.Errors() == 0);
}

// 블록 형식 손상: 판 다름·머리 잘림·레코드 잘림·남는 byte는 CorruptData와 Error 로그다(머리가
// 깨지면 hook을 부르지 않는다).
TEST(NativeEditData_CorruptBlocksAreRejected) {
    SystemAllocator allocator;
    NativeEditFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto holder = fixture.Make<NativeEditHolder>();
    const uint8 payload[] = {4, 5};
    REQUIRE(fixture.Fill(holder.Handle(), payload));
    const ObjectHandle nodes[] = {holder.Handle()};
    Array<uint8> block(allocator);
    REQUIRE(AppendNativeEditData(fixture.registry, fixture.access, nodes, block));

    Array<uint8> version(allocator);
    REQUIRE(version.TryAppend(block.View()));
    version[0] = 2;
    CHECK(ErrorOf(ApplyNativeEditData(fixture.registry, fixture.access, nodes, version.View())) ==
          ErrorCode::CorruptData);
    CHECK(ErrorOf(ApplyNativeEditData(fixture.registry, fixture.access, nodes,
                                      block.View().Slice(0, 6))) == ErrorCode::CorruptData);
    CHECK(ErrorOf(ApplyNativeEditData(fixture.registry, fixture.access, nodes,
                                      block.View().Slice(0, block.Size() - 1))) ==
          ErrorCode::CorruptData);
    CHECK(fixture.Holder(holder.Handle())->reads == 0);
    CHECK(fixture.Errors() == 3);

    // 남는 byte: 레코드는 읽고 오류를 돌려준다.
    Array<uint8> extra(allocator);
    REQUIRE(extra.TryAppend(block.View()));
    REQUIRE(extra.TryPushBack(0));
    CHECK(ErrorOf(ApplyNativeEditData(fixture.registry, fixture.access, nodes, extra.View())) ==
          ErrorCode::CorruptData);
    CHECK(fixture.Holder(holder.Handle())->reads == 1);
    CHECK(Equal(fixture.Holder(holder.Handle())->payload.View(), payload));
    CHECK(fixture.Errors() == 4);
}

// 레코드가 노드와 맞지 않음: 같은 이름이지만 read hook 없음·지금 형 이름이 기록과 다름·색인 범위
// 밖은 CorruptData이고 그 레코드만 건너뛴다(다른 레코드는 읽는다).
TEST(NativeEditData_MismatchedRecordsAreSkipped) {
    SystemAllocator allocator;
    NativeEditFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto plain = fixture.Make<EditTarget>();
    auto holder = fixture.Make<NativeEditHolder>();
    auto child = fixture.Make<NativeEditHolderChild>();
    const ObjectHandle nodes[] = {plain.Handle(), holder.Handle(), child.Handle()};
    const uint8 good[] = {NativeEditHolderVersion, 8};
    const uint8 last[] = {NativeEditHolderVersion, 6};
    const StringView holderName = fixture.TypeName<NativeEditHolder>();
    const StringView plainName = fixture.TypeName<EditTarget>();
    REQUIRE(!holderName.IsEmpty() && !plainName.IsEmpty());
    const HandRecord records[] = {
        {0, plainName, good}, {1, holderName, last}, {2, holderName, good}, {7, holderName, good}};
    Array<uint8> block(allocator);
    REQUIRE(BuildBlock(block, records));
    CHECK(ErrorOf(ApplyNativeEditData(fixture.registry, fixture.access, nodes, block.View())) ==
          ErrorCode::CorruptData);
    CHECK(fixture.Holder(child.Handle())->reads == 0);
    CHECK(fixture.Holder(holder.Handle())->reads == 1);
    CHECK(Equal(fixture.Holder(holder.Handle())->payload.View(),
                Span<const uint8>(last + 1, sizeof(last) - 1)));
    CHECK(fixture.Errors() == 3);
}

// 색인이 늘지 않는 레코드(같은 노드 두 번·뒤로 감)는 CorruptData와 Error이고 건너뛴다(처음 것은
// 읽는다). 둘째 레코드가 잘리면 첫 레코드는 이미 읽었고 CorruptData다.
TEST(NativeEditData_OutOfOrderAndTruncatedRecords) {
    SystemAllocator allocator;
    NativeEditFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto first = fixture.Make<NativeEditHolder>();
    auto second = fixture.Make<NativeEditHolder>();
    const ObjectHandle nodes[] = {first.Handle(), second.Handle()};
    const uint8 one[] = {NativeEditHolderVersion, 1};
    const uint8 two[] = {NativeEditHolderVersion, 2};
    const StringView holderName = fixture.TypeName<NativeEditHolder>();
    REQUIRE(!holderName.IsEmpty());

    const HandRecord duplicate[] = {
        {1, holderName, one}, {1, holderName, two}, {0, holderName, two}};
    Array<uint8> block(allocator);
    REQUIRE(BuildBlock(block, duplicate));
    CHECK(ErrorOf(ApplyNativeEditData(fixture.registry, fixture.access, nodes, block.View())) ==
          ErrorCode::CorruptData);
    CHECK(fixture.Holder(second.Handle())->reads == 1);
    CHECK(Equal(fixture.Holder(second.Handle())->payload.View(), Span<const uint8>(one + 1, 1)));
    CHECK(fixture.Holder(first.Handle())->reads == 0);
    CHECK(fixture.Errors() == 2);

    const HandRecord ordered[] = {{0, holderName, one}, {1, holderName, two}};
    Array<uint8> truncated(allocator);
    REQUIRE(BuildBlock(truncated, ordered));
    CHECK(ErrorOf(ApplyNativeEditData(fixture.registry, fixture.access, nodes,
                                      truncated.View().Slice(0, truncated.Size() - 1))) ==
          ErrorCode::CorruptData);
    CHECK(fixture.Holder(first.Handle())->reads == 1);
    CHECK(Equal(fixture.Holder(first.Handle())->payload.View(), Span<const uint8>(one + 1, 1)));
    CHECK(fixture.Holder(second.Handle())->reads == 1);
    CHECK(fixture.Errors() == 3);
}

// Writer::Reserve가 크기 범위를 넘기면 CapacityExceeded이고 out은 그대로다.
TEST(NativeEditData_WriterReserveOverflow) {
    SystemAllocator allocator;
    Array<uint8> out(allocator);
    REQUIRE(out.TryPushBack(7));
    NativeEditDataWriter writer(out);
    CHECK(ErrorOf(writer.Reserve(NumericLimits<usize>::Max())) == ErrorCode::CapacityExceeded);
    CHECK(out.Size() == 1 && writer.Size() == 0);
    REQUIRE(writer.Reserve(16));
    const uint8 bytes[] = {1, 2};
    REQUIRE(writer.Write(Span<const uint8>(bytes, sizeof(bytes))));
    CHECK(writer.Size() == 2 && out.Size() == 3);
}

// 용도(40.8절 1): Append·Apply가 넘긴 용도를 writer·reader가 싣는다(기본 Undo).
TEST(NativeEditData_PurposeReachesHooks) {
    SystemAllocator allocator;
    NativeEditFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto holder = fixture.Make<NativeEditHolder>();
    const uint8 payload[] = {9};
    REQUIRE(fixture.Fill(holder.Handle(), payload));
    fixture.Holder(holder.Handle())->writePurpose = true;
    const ObjectHandle nodes[] = {holder.Handle()};

    Array<uint8> tryout(allocator);
    REQUIRE(AppendNativeEditData(fixture.registry, fixture.access, nodes, tryout,
                                 NativeEditDataPurpose::Tryout));
    REQUIRE(ApplyNativeEditData(fixture.registry, fixture.access, nodes, tryout.View(),
                                NativeEditDataPurpose::Tryout));
    const uint8 tryoutBytes[] = {static_cast<uint8>(NativeEditDataPurpose::Tryout), 9};
    CHECK(Equal(fixture.Holder(holder.Handle())->payload.View(), tryoutBytes));
    CHECK(fixture.Holder(holder.Handle())->readPurpose == NativeEditDataPurpose::Tryout);

    REQUIRE(fixture.Fill(holder.Handle(), payload));
    Array<uint8> undo(allocator);
    REQUIRE(AppendNativeEditData(fixture.registry, fixture.access, nodes, undo));
    REQUIRE(ApplyNativeEditData(fixture.registry, fixture.access, nodes, undo.View()));
    const uint8 undoBytes[] = {static_cast<uint8>(NativeEditDataPurpose::Undo), 9};
    CHECK(Equal(fixture.Holder(holder.Handle())->payload.View(), undoBytes));
    CHECK(fixture.Holder(holder.Handle())->readPurpose == NativeEditDataPurpose::Undo);

    Array<uint8> out(allocator);
    NativeEditDataWriter writer(out, NativeEditDataPurpose::Duplicate);
    CHECK(writer.Purpose() == NativeEditDataPurpose::Duplicate);
    NativeEditDataReader reader(out.View(), NativeEditDataPurpose::Duplicate);
    CHECK(reader.Purpose() == NativeEditDataPurpose::Duplicate);
    CHECK(fixture.Errors() == 0);
}

// 복제 쪽이 찾지 못한 노드(null handle)를 가리키는 레코드는 NotFound와 Error로 건너뛰고 다른
// 레코드는 읽는다(40.8절 2).
TEST(NativeEditData_NullNodeRecordIsNotFound) {
    SystemAllocator allocator;
    NativeEditFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto first = fixture.Make<NativeEditHolder>();
    auto second = fixture.Make<NativeEditHolder>();
    const uint8 one[] = {1};
    const uint8 two[] = {2};
    REQUIRE(fixture.Fill(first.Handle(), one));
    REQUIRE(fixture.Fill(second.Handle(), two));
    const ObjectHandle nodes[] = {first.Handle(), second.Handle()};
    Array<uint8> block(allocator);
    REQUIRE(AppendNativeEditData(fixture.registry, fixture.access, nodes, block));
    fixture.Holder(first.Handle())->payload.Clear();
    fixture.Holder(second.Handle())->payload.Clear();

    const ObjectHandle copy[] = {ObjectHandle{}, second.Handle()};
    CHECK(ErrorOf(ApplyNativeEditData(fixture.registry, fixture.access, copy, block.View())) ==
          ErrorCode::NotFound);
    CHECK(fixture.Holder(first.Handle())->reads == 0);
    CHECK(Equal(fixture.Holder(second.Handle())->payload.View(), two));
    CHECK(fixture.Errors() == 1);
}

// HasNativeEditData(40.8절 2): hook 있는 형·파생(기반 짝 물려받음)은 참, 없는 형은 거짓이고 죽은
// handle은 그 오류다.
TEST(NativeEditData_HasNativeEditDataFollowsHooks) {
    SystemAllocator allocator;
    NativeEditFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto plain = fixture.Make<EditTarget>();
    auto holder = fixture.Make<NativeEditHolder>();
    auto child = fixture.Make<NativeEditHolderChild>();
    auto hooked = [&](ObjectHandle node) noexcept {
        auto result = HasNativeEditData(fixture.registry, fixture.access, node);
        return result ? (result.Value() ? 1 : 0) : -1;
    };

    CHECK(hooked(plain.Handle()) == 0);
    CHECK(hooked(holder.Handle()) == 1);
    CHECK(hooked(child.Handle()) == 1);
    CHECK(hooked(ObjectHandle{}) == -1);
}

// write hook 실패: 오류를 돌려주고 out은 호출 전 크기다(앞 레코드·머리·실패한 hook이 붙인 byte 모두
// 되돌림).
TEST(NativeEditData_WriteFailureRestoresOutput) {
    SystemAllocator allocator;
    NativeEditFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto ok = fixture.Make<NativeEditHolder>();
    auto broken = fixture.Make<NativeEditHolder>();
    const uint8 payload[] = {1, 2};
    REQUIRE(fixture.Fill(ok.Handle(), payload));
    fixture.Holder(broken.Handle())->failWrite = ErrorCode::Unsupported;
    const ObjectHandle nodes[] = {ok.Handle(), broken.Handle()};
    Array<uint8> block(allocator);
    REQUIRE(block.TryPushBack(0x55));
    CHECK(ErrorOf(AppendNativeEditData(fixture.registry, fixture.access, nodes, block)) ==
          ErrorCode::Unsupported);
    CHECK(block.Size() == 1 && block[0] == 0x55);
    CHECK(fixture.Errors() == 1);
}

// read hook 실패: 그 객체는 형이 정한 빈 상태이고 나머지 레코드는 읽으며 첫 오류를 돌려준다.
TEST(NativeEditData_ReadFailureKeepsReadingAndReturnsFirstError) {
    SystemAllocator allocator;
    NativeEditFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto first = fixture.Make<NativeEditHolder>();
    auto second = fixture.Make<NativeEditHolder>();
    const uint8 stale[] = {3};
    REQUIRE(fixture.Fill(first.Handle(), stale));
    const ObjectHandle nodes[] = {first.Handle(), second.Handle()};
    const uint8 wrongVersion[] = {NativeEditHolderVersion + 1, 4};
    const uint8 fine[] = {NativeEditHolderVersion, 5};
    const StringView holderName = fixture.TypeName<NativeEditHolder>();
    const HandRecord records[] = {{0, holderName, wrongVersion}, {1, holderName, fine}};
    Array<uint8> block(allocator);
    REQUIRE(BuildBlock(block, records));
    CHECK(ErrorOf(ApplyNativeEditData(fixture.registry, fixture.access, nodes, block.View())) ==
          ErrorCode::CorruptData);
    CHECK(fixture.Holder(first.Handle())->reads == 1);
    CHECK(fixture.Holder(first.Handle())->payload.IsEmpty());
    CHECK(fixture.Holder(second.Handle())->reads == 1);
    CHECK(Equal(fixture.Holder(second.Handle())->payload.View(), Span<const uint8>(fine + 1, 1)));
    CHECK(fixture.Errors() == 1);
}

// 등록: 손 함수표에 짝 하나만 있으면 InvalidArgument이고, 파생 함수표의 짝이 둘 다 비면 기반 짝을
// 함께 물려받는다.
TEST(NativeEditData_HookPairInheritanceAndRegistration) {
    SystemAllocator allocator;
    TypeRegistry fresh(allocator);
    RuntimeTypeOps writeOnly = GeneratedType<NativeEditHolder>::Ops();
    writeOnly.editHooks.readNativeEditData = nullptr;
    auto rejected = fresh.Register(GeneratedType<NativeEditHolder>::Schema(), writeOnly);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    RuntimeTypeOps readOnly = GeneratedType<NativeEditHolder>::Ops();
    readOnly.editHooks.writeNativeEditData = nullptr;
    auto alsoRejected = fresh.Register(GeneratedType<NativeEditHolder>::Schema(), readOnly);
    CHECK(!alsoRejected && alsoRejected.Error() == ErrorCode::InvalidArgument);
    REQUIRE(fresh.Register(GeneratedType<NativeEditHolder>::Schema(),
                           GeneratedType<NativeEditHolder>::Ops()));

    RuntimeTypeOps bare = GeneratedType<NativeEditHolderChild>::Ops();
    bare.editHooks.writeNativeEditData = nullptr;
    bare.editHooks.readNativeEditData = nullptr;
    REQUIRE(fresh.Register(GeneratedType<NativeEditHolderChild>::Schema(), bare));
    auto base = fresh.Acquire(TypeIdOf<NativeEditHolder>());
    auto derived = fresh.Acquire(TypeIdOf<NativeEditHolderChild>());
    REQUIRE(base && derived);
    const RuntimeTypeOps::EditHookOps& baseHooks = base.Value().Ops().editHooks;
    const RuntimeTypeOps::EditHookOps& derivedHooks = derived.Value().Ops().editHooks;
    CHECK(baseHooks.writeNativeEditData != nullptr && baseHooks.readNativeEditData != nullptr);
    CHECK(derivedHooks.writeNativeEditData == baseHooks.writeNativeEditData);
    CHECK(derivedHooks.readNativeEditData == baseHooks.readNativeEditData);
}

// 노드 하나용 함수(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.3절): hook byte를 out 끝에
// 붙이고(앞 byte 그대로) 용도를 싣는다, 파생은 기반 짝으로, hook 없음은 둘 다 NotFound(out 그대로·
// 로그 없음), 무효 handle은 그 오류.
TEST(NativeEditData_NodeFunctionsRoundTrip) {
    SystemAllocator allocator;
    NativeEditFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto holder = fixture.Make<NativeEditHolder>();
    auto child = fixture.Make<NativeEditHolderChild>();
    auto plain = fixture.Make<EditTarget>();
    const uint8 payload[] = {7, 8};
    REQUIRE(fixture.Fill(holder.Handle(), payload));
    REQUIRE(fixture.Fill(child.Handle(), payload));
    fixture.Holder(holder.Handle())->writePurpose = true;

    Array<uint8> out(allocator);
    REQUIRE(out.TryPushBack(0x55));
    REQUIRE(WriteNodeNativeEditData(fixture.registry, fixture.access, holder.Handle(),
                                    NativeEditDataPurpose::LevelSave, out));
    const uint8 written[] = {0x55, NativeEditHolderVersion,
                             static_cast<uint8>(NativeEditDataPurpose::LevelSave), 7, 8};
    CHECK(Equal(out.View(), written));

    fixture.Holder(holder.Handle())->payload.Clear();
    REQUIRE(ReadNodeNativeEditData(fixture.registry, fixture.access, holder.Handle(),
                                   NativeEditDataPurpose::LevelSave, out.View().Slice(1, 4)));
    const uint8 read[] = {static_cast<uint8>(NativeEditDataPurpose::LevelSave), 7, 8};
    CHECK(Equal(fixture.Holder(holder.Handle())->payload.View(), read));
    CHECK(fixture.Holder(holder.Handle())->readPurpose == NativeEditDataPurpose::LevelSave);
    CHECK(fixture.Holder(holder.Handle())->reads == 1);

    Array<uint8> derived(allocator);
    REQUIRE(WriteNodeNativeEditData(fixture.registry, fixture.access, child.Handle(),
                                    NativeEditDataPurpose::Duplicate, derived));
    const uint8 derivedBytes[] = {NativeEditHolderVersion, 7, 8};
    CHECK(Equal(derived.View(), derivedBytes));
    fixture.Holder(child.Handle())->payload.Clear();
    REQUIRE(ReadNodeNativeEditData(fixture.registry, fixture.access, child.Handle(),
                                   NativeEditDataPurpose::Duplicate, derived.View()));
    CHECK(Equal(fixture.Holder(child.Handle())->payload.View(), payload));
    CHECK(fixture.Holder(child.Handle())->readPurpose == NativeEditDataPurpose::Duplicate);

    Array<uint8> none(allocator);
    REQUIRE(none.TryPushBack(0x66));
    CHECK(ErrorOf(WriteNodeNativeEditData(fixture.registry, fixture.access, plain.Handle(),
                                          NativeEditDataPurpose::LevelSave, none)) ==
          ErrorCode::NotFound);
    CHECK(none.Size() == 1 && none[0] == 0x66);
    CHECK(ErrorOf(ReadNodeNativeEditData(fixture.registry, fixture.access, plain.Handle(),
                                         NativeEditDataPurpose::LevelSave, none.View())) ==
          ErrorCode::NotFound);

    const ErrorCode nullWrite = ErrorOf(WriteNodeNativeEditData(
        fixture.registry, fixture.access, ObjectHandle{}, NativeEditDataPurpose::LevelSave, none));
    CHECK(nullWrite != ErrorCode::None && nullWrite != ErrorCode::NotFound);
    CHECK(none.Size() == 1);
    const ErrorCode nullRead =
        ErrorOf(ReadNodeNativeEditData(fixture.registry, fixture.access, ObjectHandle{},
                                       NativeEditDataPurpose::LevelSave, none.View()));
    CHECK(nullRead == nullWrite);
    CHECK(fixture.Errors() == 0);
}

// 노드 하나용 함수의 hook 실패: 쓰기는 그 오류·out 호출 전 크기(hook이 붙인 byte도 되돌림)·Error
// 하나, 읽기는 그 오류·형의 빈 상태·Error 하나.
TEST(NativeEditData_NodeFunctionsHookFailures) {
    SystemAllocator allocator;
    NativeEditFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto holder = fixture.Make<NativeEditHolder>();
    const uint8 payload[] = {1};
    REQUIRE(fixture.Fill(holder.Handle(), payload));
    fixture.Holder(holder.Handle())->failWrite = ErrorCode::Unsupported;

    Array<uint8> out(allocator);
    REQUIRE(out.TryPushBack(0x55));
    CHECK(ErrorOf(WriteNodeNativeEditData(fixture.registry, fixture.access, holder.Handle(),
                                          NativeEditDataPurpose::LevelSave, out)) ==
          ErrorCode::Unsupported);
    CHECK(out.Size() == 1 && out[0] == 0x55);
    CHECK(fixture.Errors() == 1);

    const uint8 wrongVersion[] = {NativeEditHolderVersion + 1, 2};
    CHECK(ErrorOf(ReadNodeNativeEditData(fixture.registry, fixture.access, holder.Handle(),
                                         NativeEditDataPurpose::LevelSave, wrongVersion)) ==
          ErrorCode::CorruptData);
    CHECK(fixture.Holder(holder.Handle())->payload.IsEmpty());
    CHECK(fixture.Holder(holder.Handle())->reads == 1);
    CHECK(fixture.Errors() == 2);
}

#endif

} // namespace native_edit_data_tests_file

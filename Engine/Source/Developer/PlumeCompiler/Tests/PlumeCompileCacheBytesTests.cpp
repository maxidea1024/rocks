#include <PlumeTestFixtures/PlumeCompileCacheTestEnv.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>

#include <Base/InitializerList.h>
#include <PlumeCompiler/PlumeCompileMessageBytes.h>
#include <PlumeCompiler/PlumeLiveConstantValues.h>
#include <Platform/Thread.h>
#include <PlumeCompiler/PlumeMemoryCompileCache.h>
#include <TestSupport/Test.h>

// PU4e4b byte 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md
// PU4e4b, 시험 목록 06.12.12절): 메시지 byte 왕복·손상, ApplyPlumeLiveConstantValues(값 찾기·
// 메시지·구역 없음·손상), 메모리 캐시(가장 오래 안 쓴 것부터 버림·예산보다 큰 원소·같은 키).
namespace rocks::plume_compiler_test {

namespace {

constexpr float BytesValueOne = 5.0f;
constexpr float BytesValueTwo = 6.0f;
constexpr float BytesValueOther = 7.0f;
constexpr int32 BytesIntValue = 4;
constexpr uint32 BytesLine = 3;
constexpr uint32 BytesColumn = 9;
constexpr uint64 BytesNodeHigh = 0x1122334455667788ull;
constexpr uint64 BytesNodeLow = 0x99aabbccddeeff00ull;
// 메시지 byte 자리(아래 BytesOneMessage — subject "Ab", pin "In"): 판·수·severity·code·subject
// 길이·subject 첫 byte·subject 채움 byte, 판 2 칸(node 16·pin 8·line·column 뒤 emitter 16 byte 다음
// role·callPath 수), 판 3 칸(callPath Guid 둘 뒤 detail 길이·suggestion 길이 — detail "Why"는 4
// byte로 채운다).
constexpr usize BytesVersionAt = 0;
constexpr usize BytesSeverityAt = 8;
constexpr usize BytesCodeAt = 12;
constexpr usize BytesSubjectLengthAt = 16;
constexpr usize BytesSubjectAt = 20;
constexpr usize BytesSubjectPaddingAt = 22;
constexpr usize BytesRoleAt = 72;
constexpr usize BytesPathCountAt = 76;
constexpr usize BytesDetailLengthAt = 112;
constexpr usize BytesSuggestionLengthAt = 120;
// 옛 판(1 — 위치 칸 없음)이다.
constexpr uint8 BytesOldVersion = 1;
constexpr uint8 BytesUnknownRole = 0x7F;
constexpr uint8 BytesUnknownCode = 0xEE;
constexpr uint8 BytesLongLength = 0xF0;
constexpr uint8 BytesNotUtf8 = 0xFF;
// 메모리 캐시 시험 원소 크기와 예산(원소 둘이 들어간다).
constexpr usize BytesEntryBytes = 40;
constexpr usize BytesSmallBudget = 100;
constexpr StringView BytesMessagesCorrupt = "Plume compile messages are corrupt: {Cause}";
// 동시 시험의 스레드 수와 스레드마다 원소 수다.
constexpr usize BytesThreads = 2;
constexpr uint8 BytesKeysPerThread = 32;
// 즉시 상수 구역 칸 크기(uint32)와 첫 원소 이름(Constants.A.Gravity.Accel — 25 byte, 4 정렬 28)
// 뒤 칸 자리: 타입 이름 "float"(5 byte, 4 정렬 8) → 기본값 길이·기본값 → 값 길이.
constexpr usize BytesWord = sizeof(uint32);
constexpr usize BytesValueLengthFromType = 16;
constexpr uint8 BytesWideLength = 8;
// 즉시 상수 이름 앞 "Constants.A."의 byte 수다.
constexpr usize BytesTwinPrefix = 12;
constexpr StringView BytesValuesCorrupt = "Plume live constant values were not applied: {Cause}";

ContentHash BytesKey(uint8 seed, uint8 lane = 0) noexcept {
    ContentHash key;
    key.bytes[0] = seed;
    key.bytes[1] = lane;
    return key;
}

// 한 스레드가 자기 lane 키를 Store한 뒤 Find한다. 실패 수를 센다.
struct BytesCacheWorker {
    static void Run(void* raw) noexcept {
        BytesCacheWorker& worker = *static_cast<BytesCacheWorker*>(raw);
        for (uint8 seed = 0; seed < BytesKeysPerThread; ++seed) {
            PlumeCompileCacheEntry entry;
            if (!entry.format.TryResize(static_cast<usize>(seed) + 1).IsOk() ||
                !worker.cache->Store(BytesKey(seed, worker.lane), entry)) {
                ++worker.failures;
            }
        }

        for (uint8 seed = 0; seed < BytesKeysPerThread; ++seed) {
            auto found = worker.cache->Find(BytesKey(seed, worker.lane));
            if (!found || !found.Value().HasValue() ||
                (*found.Value()).format.Size() != static_cast<usize>(seed) + 1) {
                ++worker.failures;
            }
        }
    }

    PlumeMemoryCompileCache* cache = nullptr;
    uint8 lane = 0;
    uint32 failures = 0;
};

PlumeCompileCacheEntry BytesEntry(usize formatBytes) noexcept {
    PlumeCompileCacheEntry entry;
    Need(entry.format.TryResize(formatBytes).IsOk(), "entry resize failed");
    return entry;
}

// Error 메시지 하나(subject "Ab", pin "In", node·line·column, emitter·role EmitterSpawn·callPath
// 둘, detail "Why"·suggestion "/Engine/X")다.
Array<PlumeCompileMessage> BytesOneMessage(ScriptEnv& env) noexcept {
    Array<PlumeCompileMessage> messages(TestAllocator());
    PlumeCompileMessage message(TestAllocator());
    message.code = PlumeCompileMessageCode::TypeMismatch;
    message.severity = PlumeCompileMessageSeverity(message.code);
    Need(message.subject.TryAppend("Ab").IsOk(), "subject failed");
    message.node = Guid{BytesNodeHigh, BytesNodeLow};
    message.pin = env.Intern("In");
    message.line = BytesLine;
    message.column = BytesColumn;
    message.emitter = Guid{BytesNodeLow, BytesNodeHigh};
    message.role = PlumeScriptRole::EmitterSpawn;
    Need(message.callPath.TryPushBack(Guid{BytesNodeHigh, BytesLine}).IsOk() &&
             message.callPath.TryPushBack(Guid{BytesNodeHigh, BytesColumn}).IsOk(),
         "call path failed");
    Need(message.detail.TryAppend("Why").IsOk() && message.suggestion.TryAppend("/Engine/X").IsOk(),
         "detail failed");
    Need(messages.TryPushBack(Move(message)).IsOk(), "message failed");
    return messages;
}

// 미리 메시지 하나가 든 out이 읽기 실패 뒤 그대로인가.
bool BytesReadRejects(ScriptEnv& env, const Array<uint8>& bytes) noexcept {
    Array<PlumeCompileMessage> out = BytesOneMessage(env);
    auto read = ReadPlumeCompileMessages(bytes.View(), env.registry.Names(), out);
    return !read && read.Error() == ErrorCode::CorruptData && out.Size() == 1 &&
           out[0].subject.View() == "Ab";
}

} // namespace

TEST(PlumeCompiler_CompileMessageBytesRoundTrip) {
    // 모든 칸(severity·code·subject·node·pin 이름 pool 글·line·column·emitter·role·callPath·
    // detail·suggestion)이 왕복하고 빈 목록도 된다.
    ScriptEnv env;
    const Array<PlumeCompileMessage> messages = BytesOneMessage(env);
    Array<uint8> bytes(TestAllocator());
    REQUIRE(
        static_cast<bool>(WritePlumeCompileMessages(messages.View(), env.registry.Names(), bytes)));
    Array<PlumeCompileMessage> read(TestAllocator());
    REQUIRE(static_cast<bool>(ReadPlumeCompileMessages(bytes.View(), env.registry.Names(), read)));
    CHECK(CacheSameMessages(read, messages));
    CHECK(read[0].pin == env.Intern("In"));
    CHECK(read[0].detail.View() == "Why" && read[0].suggestion.View() == "/Engine/X");

    Array<uint8> empty(TestAllocator());
    REQUIRE(static_cast<bool>(WritePlumeCompileMessages({}, env.registry.Names(), empty)));
    REQUIRE(static_cast<bool>(ReadPlumeCompileMessages(empty.View(), env.registry.Names(), read)));
    CHECK(read.IsEmpty());
}

TEST(PlumeCompiler_CompileMessageBytesCorrupt) {
    // 판 다름·모르는 code·role·severity가 code 수준과 다름·길이·callPath가 byte 밖·채움 byte·UTF-8·
    // 남는 byte는
    // CorruptData와 Error 로그이고 out은 그대로다.
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    ScriptEnv env;
    Array<uint8> good(TestAllocator());
    REQUIRE(static_cast<bool>(
        WritePlumeCompileMessages(BytesOneMessage(env).View(), env.registry.Names(), good)));
    struct Fault {
        usize at;
        uint8 value;
        StringView cause;
    };
    const Fault faults[] = {
        {BytesVersionAt, BytesOldVersion, "Cause=the version is not the current one;"},
        {BytesRoleAt, BytesUnknownRole, "Cause=a script role is not known;"},
        {BytesPathCountAt, BytesLongLength, "Cause=a call path runs past the bytes;"},
        {BytesCodeAt, BytesUnknownCode, "Cause=a message code is not known;"},
        {BytesSeverityAt, static_cast<uint8>(PlumeCompileSeverity::Warning),
         "Cause=a severity does not match its message code;"},
        {BytesSubjectLengthAt, BytesLongLength, "Cause=a length runs past the bytes;"},
        {BytesSubjectPaddingAt, 1, "Cause=a padding byte is not zero;"},
        {BytesSubjectAt, BytesNotUtf8, "Cause=text is not UTF-8;"},
        {BytesDetailLengthAt, BytesLongLength, "Cause=a length runs past the bytes;"},
        {BytesSuggestionLengthAt, BytesLongLength, "Cause=a length runs past the bytes;"}};
    for (const Fault& fault : faults) {
        Array<uint8> bytes(TestAllocator());
        REQUIRE(static_cast<bool>(bytes.TryAppend(good.View())));
        bytes[fault.at] = fault.value;
        // 길이 결함은 칸 셋이 같은 원인이라 앞선 수에 하나가 더해지는지 본다.
        const auto before = logs.CountWith(LogLevel::Error, BytesMessagesCorrupt, fault.cause);
        CHECK(BytesReadRejects(env, bytes));
        CHECK(logs.CountWith(LogLevel::Error, BytesMessagesCorrupt, fault.cause) == before + 1);
    }

    Array<uint8> trailing(TestAllocator());
    REQUIRE(static_cast<bool>(trailing.TryAppend(good.View())));
    REQUIRE(static_cast<bool>(trailing.TryPushBack(0)));
    CHECK(BytesReadRejects(env, trailing));
    CHECK(logs.CountWith(LogLevel::Error, BytesMessagesCorrupt,
                         "Cause=bytes remain after the messages;") == 1);
}

TEST(PlumeCompiler_ApplyLiveConstantValues) {
    // 같은 이름 다른 타입 값은 기본값과 LiveConstantTypeMismatch, 길이 다른 값은 기본값과
    // InvalidPinValue, 같은 이름 둘이면 같은 타입 첫 값, 형식에 없는 이름은 무시한다. 메시지는
    // messages 끝에 더하고, 덮어쓴 형식을 다시 읽으면 새 값이다.
    CacheScene scene;
    const Array<uint8> format = CacheFresh(scene.Request({}));
    REQUIRE(!format.IsEmpty());
    const Array<uint8> defaultBytes = FloatBytes({SystemAccelDefault});
    const Array<uint8> one = FloatBytes({BytesValueOne});
    const Array<uint8> two = FloatBytes({BytesValueTwo});
    const Array<uint8> other = FloatBytes({BytesValueOther});
    const Array<uint8> wide = FloatBytes({BytesValueOne, BytesValueTwo});
    const Array<uint8> intValue = IntBytes({BytesIntValue});

    Array<uint8> bytes(TestAllocator());
    REQUIRE(static_cast<bool>(bytes.TryAppend(format.View())));
    Array<PlumeCompileMessage> messages = BytesOneMessage(scene.env);
    const PlumeCompileConstant mismatched[] = {{CacheGravity, PlumeTypes::Int, intValue.View()},
                                               {CacheDrag, PlumeTypes::Float, wide.View()}};
    REQUIRE(static_cast<bool>(ApplyPlumeLiveConstantValues(bytes.View(), mismatched, messages)));
    CHECK(messages.Size() == 3);
    CHECK(messages[0].subject.View() == "Ab");
    CHECK(CacheHas(messages, PlumeCompileMessageCode::LiveConstantTypeMismatch, CacheGravity));
    CHECK(CacheHas(messages, PlumeCompileMessageCode::InvalidPinValue, CacheDrag));
    CHECK(CacheSameBytes(bytes.View(), format.View()));

    messages.Clear();
    const PlumeCompileConstant chosen[] = {
        {CacheGravity, PlumeTypes::Int, intValue.View()},
        {CacheGravity, PlumeTypes::Float, one.View()},
        {CacheGravity, PlumeTypes::Float, two.View()},
        {"Constants.A.Missing.Accel", PlumeTypes::Float, other.View()}};
    REQUIRE(static_cast<bool>(ApplyPlumeLiveConstantValues(bytes.View(), chosen, messages)));
    CHECK(messages.IsEmpty());
    CHECK(SystemSameBytes(CacheLiveValue(bytes.View(), CacheGravity), one));
    CHECK(SystemSameBytes(CacheLiveValue(bytes.View(), CacheDrag), defaultBytes));

    // 굽기 형식은 즉시 상수 구역이 없어 할 일이 없다.
    const Array<uint8> baked = CacheFresh(scene.Request({}, false));
    Array<uint8> bakedCopy(TestAllocator());
    REQUIRE(static_cast<bool>(bakedCopy.TryAppend(baked.View())));
    REQUIRE(static_cast<bool>(ApplyPlumeLiveConstantValues(bakedCopy.View(), chosen, messages)));
    CHECK(CacheSameBytes(bakedCopy.View(), baked.View()));
    CHECK(messages.IsEmpty());
}

TEST(PlumeCompiler_ApplyLiveConstantValuesCorrupt) {
    // 즉시 상수 구역이 손상이면(모르는 타입 이름·채움 byte) CorruptData와 Error 로그이고 format과
    // messages는 그대로다. 형식 틀이 아니면 틀 읽기 오류다.
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    CacheScene scene;
    const Array<uint8> format = CacheFresh(scene.Request({}));
    const Array<uint8> one = FloatBytes({BytesValueOne});
    const PlumeCompileConstant values[] = {{CacheGravity, PlumeTypes::Float, one.View()}};
    const usize typeAt = CacheFirstTypeNameAt(format.View());
    const usize sectionAt = CacheSectionAt(format.View(), PlumeCompiledSection::LiveConstants);
    // 첫 이름(Constants.A.Gravity.Accel — 25 byte)의 첫 채움 byte는 타입 이름 길이 칸 앞 3 byte다.
    constexpr usize nameTailPadding = 3;
    const usize paddingAt = typeAt - BytesWord - nameTailPadding;
    struct Fault {
        usize at;
        uint8 value;
        StringView cause;
    };
    const Fault faults[] = {
        {typeAt, 'Z', "Cause=a type name is not registered;"},
        {paddingAt, 1, "Cause=a padding byte is not zero;"},
        {sectionAt + BytesWord + BytesWord, BytesNotUtf8, "Cause=text is not UTF-8;"},
        {typeAt + BytesValueLengthFromType, BytesWideLength,
         "Cause=a live constant value size does not match its type;"},
        {sectionAt, 1, "Cause=bytes remain after the live constants;"},
        {sectionAt, 0, "Cause=an empty section is present;"}};
    for (const Fault& fault : faults) {
        Array<uint8> bytes(TestAllocator());
        REQUIRE(static_cast<bool>(bytes.TryAppend(format.View())));
        bytes[fault.at] = fault.value;
        Array<uint8> before(TestAllocator());
        REQUIRE(static_cast<bool>(before.TryAppend(bytes.View())));
        Array<PlumeCompileMessage> messages(TestAllocator());
        auto applied = ApplyPlumeLiveConstantValues(bytes.View(), values, messages);
        REQUIRE(!applied);
        CHECK(applied.Error() == ErrorCode::CorruptData);
        CHECK(CacheSameBytes(bytes.View(), before.View()));
        CHECK(messages.IsEmpty());
        CHECK(logs.CountWith(LogLevel::Error, BytesValuesCorrupt, fault.cause) == 1);
    }

    // 같은 길이 이름 둘(Grav·Drag)의 둘째를 첫째와 같게 바꾸면 이름 겹침이다.
    CacheScene twins("Grav", "Drag");
    Array<uint8> doubled(TestAllocator());
    REQUIRE(static_cast<bool>(doubled.TryAppend(CacheFresh(twins.Request({})).View())));
    // 이름은 다른 구역(이름표 등)에도 있어 즉시 상수 구역부터 찾는다. 앞 12 byte는
    // "Constants.A."다.
    const usize twinSectionAt = CacheSectionAt(doubled.View(), PlumeCompiledSection::LiveConstants);
    const usize dragAt =
        CacheFind(doubled.View(), "Constants.A.Drag.Accel", twinSectionAt) + BytesTwinPrefix;
    doubled[dragAt] = 'G';
    doubled[dragAt + 1] = 'r';
    doubled[dragAt + 2] = 'a';
    doubled[dragAt + 3] = 'v';
    Array<PlumeCompileMessage> twinMessages(TestAllocator());
    auto twinApplied = ApplyPlumeLiveConstantValues(doubled.View(), values, twinMessages);
    CHECK(!twinApplied);
    CHECK(logs.CountWith(LogLevel::Error, BytesValuesCorrupt,
                         "Cause=a live constant name appears twice;") == 1);

    uint8 junk[] = {1, 2, 3, 4};
    Array<PlumeCompileMessage> messages(TestAllocator());
    auto framed = ApplyPlumeLiveConstantValues(Span<uint8>(junk, sizeof(junk)), values, messages);
    CHECK(!framed);
    CHECK(framed.Error() == ErrorCode::CorruptData);
}

TEST(PlumeCompiler_MemoryCompileCache) {
    // 예산을 넘으면 가장 오래 안 쓴 원소부터 버리고(Find 적중이 차례를 올린다), 예산보다 큰 원소는
    // CapacityExceeded, 같은 키 Store는 바꾼다. Find는 사본이다.
    PlumeMemoryCompileCache cache(BytesSmallBudget);
    REQUIRE(static_cast<bool>(cache.Store(BytesKey(1), BytesEntry(BytesEntryBytes))));
    REQUIRE(static_cast<bool>(cache.Store(BytesKey(2), BytesEntry(BytesEntryBytes))));
    auto touched = cache.Find(BytesKey(1));
    REQUIRE(static_cast<bool>(touched));
    REQUIRE(touched.Value().HasValue());
    CHECK(touched.Value()->format.Size() == BytesEntryBytes);
    REQUIRE(static_cast<bool>(cache.Store(BytesKey(3), BytesEntry(BytesEntryBytes))));
    CHECK(cache.EntryCount() == 2);
    CHECK(cache.ByteCount() == 2 * BytesEntryBytes);
    CHECK(!cache.Find(BytesKey(2)).Value().HasValue());
    CHECK(cache.Find(BytesKey(1)).Value().HasValue());
    CHECK(cache.Find(BytesKey(3)).Value().HasValue());

    auto tooLarge = cache.Store(BytesKey(4), BytesEntry(BytesSmallBudget + 1));
    REQUIRE(!tooLarge);
    CHECK(tooLarge.Error() == ErrorCode::CapacityExceeded);
    CHECK(cache.EntryCount() == 2);

    REQUIRE(static_cast<bool>(cache.Store(BytesKey(1), BytesEntry(1))));
    CHECK(cache.EntryCount() == 2);
    CHECK(cache.ByteCount() == BytesEntryBytes + 1);
    CHECK(cache.Find(BytesKey(1)).Value()->format.Size() == 1);
}

TEST(PlumeCompiler_CompileMessageBytesPinAfterChecks) {
    // 손상 byte(남는 byte)를 거부하면 pin 글은 이름 pool에 들어가지 않는다(검사 뒤에 넣는다).
    ScriptEnv writer;
    Array<PlumeCompileMessage> messages = BytesOneMessage(writer);
    messages[0].pin = writer.Intern("PinOnlyInWriter");
    Array<uint8> bytes(TestAllocator());
    REQUIRE(static_cast<bool>(
        WritePlumeCompileMessages(messages.View(), writer.registry.Names(), bytes)));
    REQUIRE(static_cast<bool>(bytes.TryPushBack(0)));
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    ScriptEnv reader;
    Array<PlumeCompileMessage> out(TestAllocator());
    CHECK(!ReadPlumeCompileMessages(bytes.View(), reader.registry.Names(), out));
    CHECK(!reader.registry.Names().TryFind("PinOnlyInWriter"));
}

TEST(PlumeCompiler_MemoryCompileCacheThreads) {
    // 두 스레드가 서로 다른 키를 Store·Find해도 원소·크기가 맞다(결과는 순서와 무관 — 대기 없음).
    PlumeMemoryCompileCache cache(CacheBudget);
    BytesCacheWorker workers[BytesThreads];
    platform::Thread threads[BytesThreads];
    for (usize index = 0; index < BytesThreads; ++index) {
        workers[index].cache = &cache;
        workers[index].lane = static_cast<uint8>(index + 1);
        REQUIRE(threads[index].Start(BytesCacheWorker::Run, &workers[index]) ==
                platform::ThreadStatus::Success);
    }

    for (usize index = 0; index < BytesThreads; ++index) {
        REQUIRE(threads[index].Join() == platform::ThreadStatus::Success);
        CHECK(workers[index].failures == 0);
    }

    // 원소 크기 1..BytesKeysPerThread의 합이 스레드마다다.
    const usize perThread = static_cast<usize>(BytesKeysPerThread) * (BytesKeysPerThread + 1) / 2;
    CHECK(cache.EntryCount() == BytesThreads * BytesKeysPerThread);
    CHECK(cache.ByteCount() == BytesThreads * perThread);
}

} // namespace rocks::plume_compiler_test

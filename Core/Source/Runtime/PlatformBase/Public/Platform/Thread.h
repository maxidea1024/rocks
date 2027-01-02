#pragma once

#include <Platform/Sync.h>

namespace rocks::platform {

enum class ThreadStatus {
    Success,
    InvalidArgument,
    AlreadyJoinable,
    NotJoinable,
    SelfJoin,
    Busy,
    SystemError
};

// OS 스케줄러에 주는 상대 우선순위다(UE EThreadPriority의 일반 단계 대응). 실시간·time-critical
// 단계는 두지 않는다. OS별 대응:
// - Windows: THREAD_PRIORITY_LOWEST·BELOW_NORMAL·NORMAL·ABOVE_NORMAL·HIGHEST
// - macOS: SCHED_OTHER 범위의 최소·가운데·최대를 다섯 단계로 나눈 값(정책은 SCHED_OTHER 고정)
// - Android: nice 19·10·0·-4·-8(android.os.Process THREAD_PRIORITY_LOWEST·BACKGROUND·DEFAULT·
//   DISPLAY·URGENT_DISPLAY와 같은 값)
enum class ThreadPriority : uint8 {
    Lowest,
    BelowNormal,
    Normal,
    AboveNormal,
    Highest
};

// 스레드 이름의 최대 길이(UTF-8 byte, NUL 제외)다. 넘으면 Start가 InvalidArgument다.
inline constexpr usize MaxThreadNameBytes = 63;

// 스택 크기 상한(1 GiB)이다. 넘으면 Start가 InvalidArgument다.
inline constexpr usize MaxThreadStackBytes = usize{1} << 30;

// Thread::Start의 생성 옵션이다. 기본값은 이름 없음·보통 우선순위·플랫폼 기본 스택이다.
//
// 사용 예:
//   ThreadOptions options;
//   options.name = "RenderLane";
//   options.priority = ThreadPriority::AboveNormal;
//   options.stackBytes = 1024 * 1024;
//   thread.Start(Entry, &context, options);
//
// - name: NUL 종료 UTF-8이다. nullptr·빈 문자열이면 이름을 붙이지 않는다. Start가 복사하므로 호출이
//   끝나면 버려도 된다. 잘못된 UTF-8·MaxThreadNameBytes 초과는 InvalidArgument다.
//   디버거·프로파일러·크래시 보고에 보이는 진단용 이름이며, OS 한도가 더 짧으면(Android 15 byte)
//   문자 경계에서 자른다.
// - priority: 새 스레드가 entry를 부르기 전에 그 스레드에서 적용한다. 이름과 우선순위는 OS 힌트다.
//   OS가 거부해도(권한 부족 등) Start는 성공하고 스레드는 OS 기본값으로 실행한다.
// - stackBytes: 0이면 플랫폼 기본이다. 아니면 플랫폼 최소값·page 단위로 올려 예약한다(Windows는
//   예약 크기, POSIX는 pthread 스택 크기). MaxThreadStackBytes 초과는 InvalidArgument다. 예약할 수
//   없으면 SystemError이며 스레드를 만들지 않는다.
struct ThreadOptions {
    const char* name = nullptr;
    ThreadPriority priority = ThreadPriority::Normal;
    usize stackBytes = 0;
};

// native thread 하나의 join 소유권이다. entry/context는 Start 전에 준비하고 Join 성공까지 유지한다.
// 실행 함수는 noexcept이며 OS 종료 API로 wrapper를 건너뛰거나 thread를 강제 취소하지 않는다.
// Start 실패는 새 join 소유권을 만들지 않는다. Wait timeout/Join 실패는 소유권을 유지한다.
// Join 성공 뒤 재시작 가능하다. detach는 없고 joinable 상태 소멸은 Fatal로 수명 오류를 드러낸다.
// 동시 제어 요청은 gate로 중재한다. 진행 중 Join은 다른 Join/Start에 Busy/AlreadyJoinable을
// 반환한다. self Join은 SelfJoin이다. 객체 파괴는 모든 제어 호출이 끝난 뒤 수행한다.
class ROCKS_PLATFORMBASE_API Thread {
public:
    using Entry = void (*)(void*) noexcept;

    Thread() noexcept;
    ~Thread() noexcept;
    Thread(const Thread&) = delete;
    Thread& operator=(const Thread&) = delete;
    Thread(Thread&&) = delete;
    Thread& operator=(Thread&&) = delete;

    // options는 위 ThreadOptions 계약을 따른다. 옵션 검사 실패는 새 스레드를 만들지 않는다.
    ThreadStatus Start(Entry entry, void* context = nullptr,
                       const ThreadOptions& options = {}) noexcept;
    // entry 함수의 반환까지 기다린다. TLS destructor/native thread 종료까지를 뜻하지 않는다.
    // timeout은 소유권을 바꾸지 않는다. 비joinable/self wait는 Failed다.
    WaitResult WaitForCompletion(uint32 timeoutMs = InfiniteTimeout) noexcept;
    // TLS 정리와 native 종료까지 회수한다. 제한시간 없는 대기이며 성공 후 context를 해제한다.
    ThreadStatus Join() noexcept;
    bool IsJoinable() const noexcept;

    // 이 객체가 띄운 스레드의 우선순위를 바꾼다. 어느 스레드에서나 부를 수 있고, 그 스레드가 오래
    // 걸리는 OS나 드라이버 호출 안에 있어도 바로 적용된다. 높은 우선순위의 스레드가 낮은 우선순위의
    // 스레드를 기다려야 할 때, 기다리는 동안만 올리는 데 쓴다. 돌려주는 값은 OS가 받아들였는가다.
    // 거짓이면 우선순위가 그대로다(스레드가 없거나 이미 끝났거나 권한이 없다). ThreadOptions의
    // priority는 바꾸지 않으므로 다시 Start하면 옵션의 값으로 시작한다.
    //
    // 사용 예(작업 스레드가 느린 일을 하는 동안 기다릴 때):
    //   worker.TrySetPriority(ThreadPriority::Normal);
    //   done.Wait();
    bool TrySetPriority(ThreadPriority priority) noexcept;

private:
    alignas(16) unsigned char storage_[320]{};
};

// SleepFor의 모든 값은 유한 millisecond다. 0은 즉시 반환한다. 실제 wake 시점의 정확성은 보장하지
// 않는다.
ROCKS_PLATFORMBASE_API void SleepFor(uint32 milliseconds) noexcept;

// millisecond 아래 시간을 자는 대기 객체다(오디오 Null 출력 타이머 — Docs/Design/AudioSystem
// 3.33.5절). Windows의 Sleep은 기본 timer tick(약 15.6 ms)으로 깨므로 짧은 주기를 지킬 수 없다.
// UE는 프로세스 전체에 timeBeginPeriod(1)을 걸지만, 여기서는 프로세스 전역 설정을 바꾸지 않고 이
// 객체만 고해상도 waitable timer(CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, Windows 10 1803+)로 잔다.
// 그 flag가 없는 OS에서는 보통 waitable timer로 만든다(해상도는 tick). POSIX는 nanosleep이다.
//
// 스레드 계약: 한 객체는 한 스레드만 쓴다(waitable timer 하나를 공유하지 않는다). Initialize 전이나
// 실패 뒤에도 SleepNanoseconds는 동작한다(SleepFor로 millisecond를 올림해 잔다).
//
// 사용 예:
//   PreciseSleeper sleeper;
//   (void)sleeper.Initialize();
//   sleeper.SleepNanoseconds(2'500'000);  // 2.5 ms
class ROCKS_PLATFORMBASE_API PreciseSleeper {
public:
    PreciseSleeper() noexcept = default;
    ~PreciseSleeper() noexcept;
    PreciseSleeper(const PreciseSleeper&) = delete;
    PreciseSleeper& operator=(const PreciseSleeper&) = delete;

    // OS 대기 객체를 만든다. 만들지 못하면 false다(다시 불러도 된다). 이미 만들었으면 true다.
    bool Initialize() noexcept;

    // nanoseconds 이상 잔다(0은 즉시 반환). 깨는 시점의 늦음은 OS 스케줄링이 정한다.
    void SleepNanoseconds(uint64 nanoseconds) noexcept;

private:
    // Windows waitable timer HANDLE이다(POSIX는 쓰지 않는다). 공개 헤더는 OS를 가르지 않으므로 늘
    // 둔다.
    [[maybe_unused]] void* timer_ = nullptr;
};

// 현재 스레드의 OS 이름을 buffer에 UTF-8로 복사하고(NUL 포함) 길이(NUL 제외)를 돌려준다. 이름이
// 없거나 조회할 수 없거나 capacity가 모자라면 0이다(buffer는 capacity가 0이 아니면 빈 문자열).
// MaxThreadNameBytes + 1 byte buffer면 Thread::Start로 붙인 이름을 모두 받는다. 진단·시험용이다.
ROCKS_PLATFORMBASE_API usize CopyCurrentThreadName(char* buffer, usize capacity) noexcept;
ROCKS_PLATFORMBASE_API void YieldThread() noexcept;

// 현재 스레드에 실제로 적용된 OS 우선순위를 가장 가까운 ThreadPriority 단계로 읽는다. 조회하면
// true이고 priority에 쓴다(실패하면 false, priority는 그대로). ThreadOptions::priority는 OS가
// 거부해도 Start가 성공하므로(권한 부족 등) 실제 값을 진단 로그에 남길 때 쓴다(오디오 AudioRT —
// Docs/Design/ AudioSystem 3.2절). OS 값은 ThreadPriority의 OS별 대응(위 표)과 같은 눈금으로
// 비교한다.
//
// 사용 예:
//   ThreadPriority applied = ThreadPriority::Normal;
//   if (TryGetCurrentThreadPriority(applied) && applied != ThreadPriority::Highest) { /* 거부됨 */
//   }
ROCKS_PLATFORMBASE_API bool TryGetCurrentThreadPriority(ThreadPriority& priority) noexcept;

// 현재 스레드의 우선순위를 바꾼다. 돌려주는 값은 OS가 받아들였는가다(거짓이면 그대로다). 한
// 스레드가 잠금을 쥐는 구간과 오래 걸리는 계산을 번갈아 할 때, 계산만 낮은 우선순위로 하는 데 쓴다.
// Android는 권한이 없으면 내린 것을 다시 올리지 못할 수 있다.
//
// 사용 예:
//   (void)TrySetCurrentThreadPriority(ThreadPriority::BelowNormal);
//   CompileSlowly();
//   (void)TrySetCurrentThreadPriority(ThreadPriority::Normal);   // 잠금을 쥐기 전에 되돌린다
ROCKS_PLATFORMBASE_API bool TrySetCurrentThreadPriority(ThreadPriority priority) noexcept;

// 이 프로세스가 쓸 수 있는 논리 프로세서 수다(1 이상 — affinity·컨테이너 제한을 따른다). 작업
// 스레드 수의 기본값을 정할 때 쓴다(예: 엔진 GC 표식 scheduler의 worker 수). OS가 알려 주지 않으면
// 1이다. Android는 sched_getaffinity, Apple은 sysconf, Windows는 활성 프로세서 수와 프로세스
// affinity mask 비트 수 가운데 작은 값이다(Docs/Design/GarbageCollectionScale.ko.md 17.4절).
//
// 사용 예:
//   const uint32 workers = platform::LogicalProcessorCount() - 1; // 호출 스레드 몫을 뺀다
ROCKS_PLATFORMBASE_API uint32 LogicalProcessorCount() noexcept;

// 스레드 스택이 차지하는 주소 범위 [low, high)다(guard page 포함 여부는 OS가 정한다 — 경계 근처의
// 판정에 쓰지 말고 "이 주소가 스택 위 지역 변수인가"를 묻는 데 쓴다).
struct ThreadStackRange {
    uptr low = 0;
    uptr high = 0;

    // address가 범위 안인지다.
    bool Contains(const void* address) const noexcept {
        const auto value = reinterpret_cast<uptr>(address);
        return value >= low && value < high;
    }
};

// 현재 스레드의 스택 주소 범위다(Windows GetCurrentThreadStackLimits, macOS
// pthread_get_stackaddr_np·pthread_get_stacksize_np, Android pthread_getattr_np). 정적 저장
// 기간이어야 하는 객체가 함수 안 지역 변수로 만들어졌는지 확인하는 데 쓴다(CVar 핸들 — Docs/Design/
// CVarSystem/README.ko.md 4.2절). OS 조회 실패는 Fatal이다. 스레드: 아무 스레드에서나 부를 수 있고
// 그 스레드의 범위를 돌려준다.
//
// 사용 예:
//   if (platform::CurrentThreadStackRange().Contains(&handle)) { return InvalidArgument; }
ROCKS_PLATFORMBASE_API ThreadStackRange CurrentThreadStackRange() noexcept;

// ThreadExitSlot을 프로세스에서 만들 수 있는 수의 상한이다(넘으면 유효하지 않은 칸이 된다).
inline constexpr uint32 MaxThreadExitSlots = 8;

// 스레드별 포인터 칸 하나와, 그 값이 null이 아닌 스레드가 끝날 때 **그 스레드에서** 불리는 정리
// 함수다(UE 5.8 FWindowsPlatformTLS의 FlsAlloc(&OnThreadExit) 대응 — Windows FlsAlloc의 callback,
// POSIX pthread_key_create의 소멸자). platform::Thread로 만들지 않은 스레드(OS 스레드 풀, 외부
// 라이브러리의 스레드)가 끝날 때도 불린다. 스레드별 캐시처럼 스레드가 끝날 때 돌려줘야 하는 자원에
// 쓴다 (Docs/Design/GarbageCollectionScale.ko.md 18.4절).
//
// 사용 예:
//   void ReleaseCache(void* value) noexcept { DestroyCache(static_cast<Cache*>(value)); }
//
//   platform::ThreadExitSlot& CacheSlot() noexcept {
//       static platform::ThreadExitSlot slot(&ReleaseCache);   // 프로세스 수명 동안 하나
//       return slot;
//   }
//
//   Cache* cache = static_cast<Cache*>(CacheSlot().Get());
//   if (cache == nullptr) {
//       cache = CreateCache();
//       if (!CacheSlot().Set(cache)) { /* 종료 정리를 받지 못한다 — 캐시 없이 간다 */ }
//   }
//
// 계약:
// - 칸은 프로세스 수명 동안 유지한다. 소멸자는 OS 칸을 풀지 않는다(Windows FlsFree는 값이 남은
//   스레드마다 callback을 부른다). 그래서 정적 저장 기간 객체로 몇 개만 만든다(MaxThreadExitSlots).
// - callback은 값을 둔 스레드가 끝날 때 한 번, 그 값을 인자로 불린다. 부르기 전에 그 스레드의 값은
//   null로 지워져 있다(callback 안의 Get은 nullptr이다). 값이 null인 스레드에서는 불리지 않는다.
//   Thread::Join은 이 호출이 끝난 뒤에 돌아온다.
// - callback은 짧은 정리(잠금, 메모리 반환)만 한다. 스레드 생성·모듈 로드·다른 스레드 대기를 하지
//   않고, 같은 칸에 다시 Set하지 않는다.
// - callback은 인자로 받은 값만 믿는다. trivial한 thread_local 변수는 callback 안에서 읽고 쓸 수
//   있지만(접근은 된다) 그 스레드가 두었던 값이 남아 있다는 보장은 없다 — macOS는 thread_local
//   저장소를 먼저 해제해, 읽으면 초기값이다. 스레드별 자원을 thread_local 포인터로도 가리키는
//   사용자는 칸의 값을 기준으로 삼는다: 포인터가 초기값이면 Get을 먼저 본다(스레드가 끝나는 동안
//   다른 종료 정리가 그 자원을 쓸 때, 칸에 살아 있는 값을 새 값으로 덮지 않게).
// - 다른 스레드 종료 정리(thread_local 소멸자, 다른 칸의 callback)와의 순서는 정해져 있지 않다.
// - 프로세스가 끝날 때는 부르지 않는다: POSIX는 main 반환·exit에서 소멸자를 부르지 않고, Windows는
//   종료를 부른 스레드에서 callback을 부르지만(다른 스레드는 이미 강제 종료돼 잠금을 쥔 채일 수
//   있다) 이 구현이 걸러 낸다. 프로세스 수명과 같은 자원은 OS가 거둔다.
// - OS가 칸을 주지 않거나 MaxThreadExitSlots를 넘으면 IsValid가 거짓이고 Get은 nullptr, Set은
//   거짓이다.
// - Get·Set은 호출 스레드의 OS 오류 값(Windows last-error, POSIX errno)을 바꾸지 않는다. 할당자처럼
//   어디서나 불리는 코드가 이 칸을 읽어도, 실패한 OS 호출과 그 오류 값을 읽는 코드 사이에 끼어
//   값을 지우지 않는다.
// - fiber에서 쓰지 않는다. Windows의 값은 fiber마다 따로이고(스레드를 fiber로 바꾸면 그 스레드의
//   값이 그 fiber의 것이 된다) 정리 함수는 fiber를 지우는 스레드에서 불린다. 값을 둔 스레드와 정리
//   함수가 도는 스레드가 달라지면 "그 스레드에서 불린다"가 깨진다. 엔진은 fiber를 쓰지 않는다.
// - 스레드: Get·Set은 아무 스레드에서나 부르고 그 스레드의 값을 읽고 쓴다. 생성끼리는 다른
//   스레드에서 함께 해도 된다.
class ROCKS_PLATFORMBASE_API ThreadExitSlot final {
public:
    using Callback = void (*)(void* value) noexcept;

    // callback은 프로세스 수명 동안 유효한 함수다. nullptr이면 유효하지 않은 칸이 된다.
    explicit ThreadExitSlot(Callback callback) noexcept;
    ~ThreadExitSlot() noexcept = default;

    ThreadExitSlot(const ThreadExitSlot&) = delete;
    ThreadExitSlot& operator=(const ThreadExitSlot&) = delete;
    ThreadExitSlot(ThreadExitSlot&&) = delete;
    ThreadExitSlot& operator=(ThreadExitSlot&&) = delete;

    // OS 칸을 얻었는지다.
    bool IsValid() const noexcept {
        return valid_;
    }

    // 현재 스레드의 값이다(둔 적이 없으면 nullptr).
    void* Get() const noexcept;
    // 현재 스레드의 값을 바꾼다. nullptr로 바꾸면 이 스레드가 끝날 때 callback이 불리지 않는다.
    // 유효하지 않은 칸이거나 OS가 거부하면 거짓이다(값은 그대로다).
    bool Set(void* value) noexcept;

private:
    // OS 칸 번호다(Windows FLS index, POSIX pthread_key_t).
    uint64 native_ = 0;
    bool valid_ = false;
};

} // namespace rocks::platform

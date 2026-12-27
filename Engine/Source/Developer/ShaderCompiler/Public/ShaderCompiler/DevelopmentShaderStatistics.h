#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Platform/Sync.h>
#include <ShaderCompiler/DevelopmentMaterialBundles.h>
#include <ShaderCompiler/MaterialShaderStatistics.h>

// 개발 실행에서 머티리얼 셰이더의 명령 수를 묻고 받는 표다(Docs/Design/ShaderSystem 16.3절 SSD104,
// MaterialEditor 14.5절 MED92). 머티리얼 에디터의 Platform Stats가 묻고, Development 셰이더
// 공급자의 머티리얼 다시 만들기 스레드가 만들 머티리얼이 없을 때 하나씩 컴파일해 답한다.
//
// 사용 예(묻는 쪽 — 창 하나):
//   const uint64 client = table.AddClient();
//   ... 번역한 뒤 ...
//   (void)table.Submit(client, requests.View());   // 앞 목록을 대신한다. 같은 요청의 답은 남는다
//   ... 프레임마다 ...
//   if (table.Revision() != shown) {
//       if (auto answer = table.Find(*request)) { Show(*answer); }
//   }
//   ... 창을 닫을 때 ...
//   table.RemoveClient(client);
//
// 사용 예(답하는 쪽 — 공급자):
//   table.SetServed(true);
//   if (const Optional<ShaderStatisticsTicket> ticket = table.Next()) {
//       ... 컴파일 ...
//       table.Complete(*ticket, Move(answer));
//   }
//
// 수명: 요청의 allocator는 여러 스레드의 할당을 받고 프로세스가 끝날 때까지 산다(묶음 표와 같다).
// 묻는 쪽이 요청을 거둔 뒤에도 공급자가 잠시 쥐고 있을 수 있고, 답도 그 allocator에 만든다.
//
// 스레드: 모든 함수는 어느 스레드에서나 부르고 짧은 잠금만 잡는다. 요청과 답은 올린 뒤 바꾸지
// 않는다.
namespace rocks::shader {

// 묶음 하나(머티리얼 × 형식 × 품질)의 물음이다.
struct ShaderStatisticsRequest {
    explicit ShaderStatisticsRequest(Allocator& allocator) noexcept : slots(allocator) {
    }

    // null이 아니다.
    SharedPtr<const DevelopmentMaterialBundle> bundle;
    // 셀 렌더 경로(ShaderRenderPath 비트)다. 프로젝트가 쿠킹하는 경로이고 0이 아니다. 형식에 없는
    // 경로는 답하는 쪽이 맞춘다(ShaderRenderPathsForFormat).
    uint32 renderPaths = 0;
    Array<MaterialShaderSlot> slots;

    // 같은 답을 받는 물음인가다(형식, 셰이더 집합, 정점 입력, 렌더 경로, 칸 목록). 정점 입력은
    // 셰이더 집합에 들지 않으므로 따로 본다. 차례와 겹침은 보지 않는다.
    ROCKS_SHADERCOMPILER_API bool IsSame(const ShaderStatisticsRequest& other) const noexcept;
};

struct ShaderStatisticsAnswer {
    explicit ShaderStatisticsAnswer(Allocator& allocator) noexcept : report(allocator) {
    }

    // 셰이더나 형식의 판정인가다. 아니면(컴파일을 시작하지 못했거나 도구가 실패했다) 다시 물을 때
    // 다시 컴파일한다.
    ROCKS_SHADERCOMPILER_API bool IsFinal() const noexcept;

    // 컴파일을 시작하지 못한 까닭이다. None이면 report.slots가 요청의 칸과 같은 차례다.
    ErrorCode error = ErrorCode::None;
    MaterialShaderStatisticsReport report;
};

// 답할 요청 하나다.
struct ShaderStatisticsTicket {
    SharedPtr<const ShaderStatisticsRequest> request;
    // 요청을 꺼낸 때의 원문 세대다.
    uint64 sourceGeneration = 0;
};

class ROCKS_SHADERCOMPILER_API DevelopmentShaderStatisticsTable final {
public:
    explicit DevelopmentShaderStatisticsTable(Allocator& allocator) noexcept;
    DevelopmentShaderStatisticsTable(const DevelopmentShaderStatisticsTable&) = delete;
    DevelopmentShaderStatisticsTable& operator=(const DevelopmentShaderStatisticsTable&) = delete;

    // 묻는 쪽의 번호다(1부터, 다시 쓰지 않는다).
    uint64 AddClient() noexcept;
    // 그 쪽의 요청을 거둔다.
    void RemoveClient(uint64 client) noexcept;

    // client의 요청 목록을 requests로 바꾼다. 어느 쪽이든 이미 판정(IsFinal)을 받은 같은 요청은 그
    // 답을 쓴다. 앞 요청부터 컴파일한다. 오류(표는 그대로다): 번호 0, null 요청이나 묶음, 렌더
    // 경로가 없는 요청 InvalidArgument, 할당 실패 OutOfMemory.
    Result<void> Submit(uint64 client,
                        Span<const SharedPtr<const ShaderStatisticsRequest>> requests) noexcept;

    // 답이다. 묻지 않았거나 아직이면 null이다.
    SharedPtr<const ShaderStatisticsAnswer>
    Find(const ShaderStatisticsRequest& request) const noexcept;

    // 목록이나 답이 바뀌거나 답하는 쪽이 생기고 사라질 때마다 오른다(처음 1).
    uint64 Revision() const noexcept;
    // Revision이 afterRevision보다 커질 때까지 기다린다(시험과 도구의 gate — 화면은 프레임마다
    // Revision을 본다). 시간이 다하면 거짓이다.
    bool WaitForChange(uint64 afterRevision, uint32 timeoutMilliseconds) const noexcept;

    // 답하는 쪽이 있는가다. 없으면 답은 오지 않는다.
    bool IsServed() const noexcept;
    void SetServed(bool isServed) noexcept;

    // 답이 없는 첫 요청이다(없으면 비었다). 답하는 쪽은 스레드 하나이고, 답할 때까지 같은 것을
    // 돌려준다.
    Optional<ShaderStatisticsTicket> Next() const noexcept;
    // ticket의 답을 둔다. 그 사이 요청을 거두었거나 원문이 바뀌었으면(Invalidate) 버린다.
    // 오류: null InvalidArgument.
    Result<void> Complete(const ShaderStatisticsTicket& ticket,
                          SharedPtr<const ShaderStatisticsAnswer> answer) noexcept;
    // 셰이더 원문이 바뀌었다. 답을 모두 버려 다시 컴파일하게 한다.
    void Invalidate() noexcept;

private:
    struct Entry {
        uint64 client = 0;
        SharedPtr<const ShaderStatisticsRequest> request;
        SharedPtr<const ShaderStatisticsAnswer> answer;
    };

    // gate_를 쥔 채 부른다.
    void NoteChanged() noexcept;

    Allocator& allocator_;
    mutable platform::Mutex gate_;
    mutable platform::ConditionVariable changed_;
    // 올린 차례다.
    Array<Entry> entries_;
    uint64 lastClient_ = 0;
    uint64 revision_ = 1;
    uint64 sourceGeneration_ = 0;
    bool isServed_ = false;
};

// 프로세스 표 하나다(ShaderCompiler 모듈 소유 — 머티리얼 에디터가 묻고 공급자가 답한다).
ROCKS_SHADERCOMPILER_API DevelopmentShaderStatisticsTable& DevelopmentShaderStatistics() noexcept;

} // namespace rocks::shader

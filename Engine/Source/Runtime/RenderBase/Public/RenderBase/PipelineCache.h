#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <Platform/Sync.h>
#include <RenderBase/ShaderSet.h>

// 파이프라인 캐시(Docs/Design/RenderBase 9.7절 RB4의 SH2분, UE PipelineStateCache 대응)다.
// 그래픽 키는 VS·PS 코드의 해시와 고정 기능 상태 전체(정점 배치·출력 형식·블렌드·깊이·래스터·
// 그리기별 상수 크기·slot 이름 표)다. compute 키는 CS 코드의 해시·그리기별 상수 크기·slot 이름
// 표다(Docs/Design/RenderBase 4.4절 "GX3·GX4 compute 연결 설계" (1)). 두 키는 종류 표지로 나뉜다.
// 키가 같으면 같은 장치 파이프라인을 돌려준다. 그래픽은 만들기 전에 VS·PS 단계 사이 연결을
// 검사한다(ShaderCore CheckShaderStageLink, ShaderSystem SSD37).
//
// 키가 집합이 아니라 코드의 내용이므로(Docs/Design/PipelinePrewarm 5.2절 PPD7), 머티리얼 하나를
// 다시 컴파일해 집합이 바뀌어도 코드가 같은 파이프라인은 그대로 남는다. 집합을 바꿀 때
// ReplaceSet을, 집합을 없앨 때 RetireSet을 부른다.
//
// 드라이버가 파이프라인을 만드는 동안에는 캐시의 잠금을 놓는다. 같은 키를 두 스레드가 함께 청하면
// 한쪽만 만들고 다른 쪽은 끝나기를 기다린다. 집합의 lease는 만드는 동안만 잡는다.
//
// 사용 예:
//   render::PipelineCache cache(allocator, device);
//   render::GraphicsPipelineRequest request;
//   request.set = &set;
//   request.vertexEntry = vertex.Entry();
//   request.pixelEntry = pixel.Entry();
//   request.state.colorFormats[0] = PixelFormat::RGBA8Unorm;
//   auto pipeline = cache.FindOrCreate(request);   // 두 번째 호출은 적중
//
// 사용 예(compute):
//   render::ComputePipelineRequest compute;
//   compute.set = &set;
//   compute.computeEntry = reduce.Entry();          // TypedShader<ReduceCS>::Find(set)
//   compute.state.drawConstantBytes = 16;
//   compute.state.bindings.writableBuffers[0] = "Output";
//   auto pipeline = cache.FindOrCreate(compute);
namespace rocks::render {

// 그래픽 파이프라인 요청이다. state의 셰이더 handle 칸은 무시한다(캐시가 집합에서 채운다).
// state의 정점 배치 Span은 호출 동안만 유효하면 된다(키에 복사한다). pixelSet은 PS를 찾을 집합이고
// null이면 set이다 — 머티리얼 VS(Project 집합)와 엔진 PS(엔진 집합)를 잇는 머티리얼 depth pass가
// 쓴다(Docs/Design/Renderer 23.5절 개정 33). 어느 쪽 집합을 Retire해도 이 쌍으로 쓰던 항목이 함께
// Retire된다.
struct GraphicsPipelineRequest {
    ShaderSet* set = nullptr;
    uint32 vertexEntry = NoShaderSetEntry;
    uint32 pixelEntry = NoShaderSetEntry;
    ShaderSet* pixelSet = nullptr;
    graphics::PipelineDesc state;
};

// compute 파이프라인 요청이다. state.computeShader는 무시한다(캐시가 집합에서 채운다).
struct ComputePipelineRequest {
    ShaderSet* set = nullptr;
    uint32 computeEntry = NoShaderSetEntry;
    graphics::ComputePipelineDesc state;
};

class ROCKS_RENDERBASE_API PipelineCache {
public:
    PipelineCache(Allocator& allocator, graphics::Device& device) noexcept;
    ~PipelineCache() noexcept;
    PipelineCache(const PipelineCache&) = delete;
    PipelineCache& operator=(const PipelineCache&) = delete;

    // 키가 같은 항목이 있으면 그 파이프라인(적중), 없으면 장치 셰이더(첫 사용 생성)와 장치
    // 파이프라인을 만들어 담는다(미적중). 스레드 안전(장치 생성 규칙은 호출자가 지킨다). 실패:
    // 집합 없음·항목 번호 밖·단계가 VS·PS가 아님 InvalidArgument, VS·PS 연결 위반 InvalidArgument
    // (LastLinkFailure), 집합 Ready 아님 NotReady·Retire됨 Destroyed, 장치 셰이더·파이프라인 생성
    // 실패는 그 오류.
    //
    // 장치가 거절한 것은 기억해 두고 다음부터는 장치를 부르지 않고 같은 오류를 돌려준다(적중으로
    // 세지 않는다). 셰이더 코드가 바뀌면 키가 달라져 다시 만든다. 나중에 저절로 풀릴 수 있는 실패
    // (OutOfMemory, 장치 손실이나 집합 회수의 Destroyed)는 기억하지 않는다.
    //
    // Retire한 집합으로 청해도 전부터 그 집합으로 쓰던 파이프라인은 돌려준다. 쓰는 쪽이 새 집합으로
    // 옮기지 못했을 때 이미 만든 것으로 계속 그리기 위해서다. ReplaceSet이나 RetireSet으로 놓은
    // 뒤에는 Destroyed다. 집합은 아직 파괴되지 않았어야 한다(쓰는 쪽이 lease를 쥔다).
    Result<graphics::PipelineHandle> FindOrCreate(const GraphicsPipelineRequest& request) noexcept;

    // compute 판이다. 규칙은 위와 같고 단계 검사는 CS 하나다(단계 사이 연결 검사는 없다). 실패:
    // 집합 없음·항목 번호 밖·단계가 CS가 아님 InvalidArgument, 집합 Ready 아님 NotReady·Retire됨
    // Destroyed, 장치 셰이더·파이프라인 생성 실패는 그 오류(Device::CreateComputePipeline).
    Result<graphics::PipelineHandle> FindOrCreate(const ComputePipelineRequest& request) noexcept;

    // 집합 previous를 next로 바꾼다. previous의 코드(VS든 PS든)로 쓰던 항목 가운데 next에 같은
    // 코드가 있는 것은 next의 것으로 남기고, 나머지는 장치에 Retire한다. 다른 집합도 쓰는 항목은
    // 남는다. 다른 스레드가 만드는 중인 항목은 기다리지 않고 버림으로 표시한다. 소유 스레드에서
    // 부른다. 그 뒤로는 previous로 청하지 않는다. next는 Ready여야 하며(아니면 RetireSet과 같다) 두
    // 집합은 이 호출 동안만 살아 있으면 된다.
    void ReplaceSet(const ShaderSet& previous, const ShaderSet& next) noexcept;

    // 집합 set을 없앤다. 이 집합만 쓰던 항목(VS 집합이든 PS 집합이든)을 모두 장치에 Retire한다.
    // 소유 스레드에서 부른다.
    void RetireSet(const ShaderSet& set) noexcept;

    // 모든 항목을 Retire한다(파괴자도 부른다). 다른 스레드가 만드는 중인 항목이 있으면 끝나기를
    // 기다린다. 소유 스레드에서 부른다.
    void Clear() noexcept;

    uint64 Hits() const noexcept;
    uint64 Misses() const noexcept;
    // 다른 스레드가 만드는 중인 항목이 끝나기를 기다린 횟수다(같은 것을 청했거나 Clear).
    uint64 Waits() const noexcept;
    // 쓸 수 있는 파이프라인의 수다(만드는 중이거나 실패한 것, 만드는 동안 버려진 것은
    // 세지 않는다).
    usize Size() const noexcept;
    // 기억해 둔 실패의 수다.
    usize FailedCount() const noexcept;

    // 마지막 연결 검사 실패의 영어 이유다(정적 문구, 없으면 빈 문자열).
    const char* LastLinkFailure() const noexcept;

private:
    enum class EntryState : uint8 {
        // 어느 스레드가 잠금을 놓고 만드는 중이다.
        Compiling,
        // 파이프라인이 있다.
        Ready,
        // 장치가 거절했다.
        Failed
    };

    // 항목을 쓰는 집합의 쌍이다. 두 집합이 같거나 compute면 두 epoch가 같다.
    struct User {
        uint64 epoch = 0;
        uint64 pixelEpoch = 0;

        friend constexpr bool operator==(const User&, const User&) noexcept = default;
    };

    struct Key {
        explicit Key(Allocator& allocator) noexcept : bytes(allocator) {
        }

        Array<uint8> bytes;
        uint64 hash = 0;
        // VS나 CS의 코드와 PS의 코드다(compute면 둘이 같다).
        ContentHash code{};
        ContentHash pixelCode{};
    };

    // 하나씩 할당해, 잠금을 놓고 만드는 동안 목록이 커져도 주소가 바뀌지 않는다.
    struct Entry {
        Entry(Allocator& allocator, Key&& source) noexcept : key(Move(source)), users(allocator) {
        }

        Key key;
        Array<User> users;
        EntryState state = EntryState::Compiling;
        ErrorCode error = ErrorCode::None;
        graphics::PipelineHandle pipeline;
    };

    // 찾기 표의 키다. 항목이 가진 키 byte를 빌린다.
    struct KeyView {
        explicit KeyView(const Key& key) noexcept
            : data(key.bytes.Data()), size(key.bytes.Size()), hash(key.hash) {
        }

        bool operator==(const KeyView& other) const noexcept;

        const uint8* data = nullptr;
        usize size = 0;
        uint64 hash = 0;
    };

    struct KeyViewHash {
        uint64 operator()(const KeyView& key) const noexcept {
            return key.hash;
        }
    };

    // 만들 것 하나다. 검사를 마친 항목 번호와 만드는 동안 lease를 잡을 집합이다.
    struct Work {
        ShaderSet* set = nullptr;
        ShaderSet* pixelSet = nullptr;
    };

    // 잠금 안에서 키가 같은 항목을 찾는다(없으면 null).
    Entry* FindLocked(const Key& key) const noexcept;
    // 잠금 안에서 user가 항목을 쓰고 있는지 본다.
    static bool IsUser(const Entry& entry, const User& user) noexcept;
    // 잠금 안에서 user를 항목에 적는다(이미 있으면 그대로다).
    static Result<void> AddUserLocked(Entry& entry, const User& user) noexcept;
    // 잠금 안에서 entries_[index]를 찾기 표와 목록에서 뺀다. 파이프라인은 회수하지 않는다.
    void RemoveLocked(usize index) noexcept;
    // 키를 찾고, 없으면 check로 검사한 뒤 잠금을 놓고 create로 만들어 담는다.
    template <class Check, class Create>
    Result<graphics::PipelineHandle> FindOrMake(Key&& key, const Work& work, Check&& check,
                                                Create&& create) noexcept;
    // ReplaceSet과 RetireSet의 본체다. next가 null이면 남기지 않는다.
    void DropUsers(const ShaderSet& previous, const ShaderSet* next) noexcept;

    Allocator& allocator_;
    graphics::Device& device_;
    mutable platform::Mutex gate_;
    // 만드는 중이던 항목이 끝날 때마다 알린다.
    platform::ConditionVariable finished_;
    Array<UniquePtr<Entry>> entries_;
    HashMap<KeyView, Entry*, KeyViewHash> index_;
    uint64 hits_ = 0;
    uint64 misses_ = 0;
    uint64 waits_ = 0;
    const char* linkFailure_ = "";
};

} // namespace rocks::render

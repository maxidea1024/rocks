#pragma once

#include <Core/Hash/TypeHash.h>
#include <Gameplay/NetEventLedger.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <Platform/Fatal.h>

// 고정 스텝으로 도는 게임 로직의 접점이다(Docs/Design/GameNetworking 9.21절). 네트워크가 없어도
// 같은 길로 돌고, 세션에서는 조종하는 클라이언트가 같은 함수를 미리 돌려 예측한다.
namespace rocks {

// 플레이어가 보던 서버의 시각이다. tick이 0이면 모른다.
struct NetViewTime {
    uint64 tick = 0;
    // 그 tick에서 다음 tick까지 간 만큼이다. 0 이상 1 미만이다.
    float fraction = 0.0F;
};

enum class NetStepFlags : uint8 {
    None = 0,
    // 게임의 결과(피해, 점수, Spawn)를 정하는 쪽이다. 결과는 이때만 바꾼다.
    Authority = 1 << 0,
    // 이 tick을 처음 돈다.
    FirstRun = 1 << 1,
    // 어긋난 예측을 바로잡느라 다시 돈다. 비싼 부수 작업을 건너뛸 수 있다.
    Resimulating = 1 << 2,
    // 이 tick에 만든 입력으로 돈다. 서버가 앞의 입력을 되풀이하거나 중립으로 채웠으면 꺼진다.
    InputReal = 1 << 3,
    // 네트워크 세션이 없다.
    Standalone = 1 << 4,
};

constexpr NetStepFlags operator|(NetStepFlags left, NetStepFlags right) noexcept {
    return static_cast<NetStepFlags>(static_cast<uint8>(left) | static_cast<uint8>(right));
}

constexpr bool HasFlag(NetStepFlags flags, NetStepFlags flag) noexcept {
    return (static_cast<uint8>(flags) & static_cast<uint8>(flag)) != 0;
}

// NetSteppable이 받는 입력의 타입이다. ROCKS_STRUCT(NetInput)이어야 한다. 비었으면 입력이 없다.
//
// 사용 예:
//   NetInputType InputType() const noexcept override {
//       return NetInputType::Of<MoveInput>();
//   }
struct NetInputType {
    TypeId id;

    template <typename T>
    static constexpr NetInputType Of() noexcept {
        return {GeneratedType<T>::Id()};
    }
};

// 스텝 하나의 문맥이다. NetStep이 도는 동안만 유효하다.
struct NetStepContext {
    // 서버와 클라이언트가 같은 스텝에 같은 번호를 쓴다. 1부터다.
    uint64 tick = 0;
    // 늘 고정 스텝의 길이다.
    float deltaSeconds = 0.0F;
    // tick × 스텝의 길이다. 재사용 대기 같은 일정은 남은 시간을 줄이지 말고 끝나는 시각을 이것과
    // 견준다.
    double stepTimeSeconds = 0.0;
    NetStepFlags flags = NetStepFlags::None;
    // 이 입력을 만든 쪽이 보던 시각이다.
    NetViewTime viewTime{};
    // 입력의 눌린 순간(NetEdge)을 만든 때에 보던 시각이다. 서버가 늦게 온 눌림을 이 tick으로
    // 옮겼으면 viewTime보다 앞이다.
    NetViewTime edgeViewTime{};
    // 객체마다 다르고 서버와 클라이언트가 같은 값이다.
    uint64 randomSeed = 0;
    TypeId inputType{};
    const void* input = nullptr;
    // 도는 객체와 그 World의 기록이다. 손으로 만든 문맥이면 null이고, Once는 늘 참이다.
    ObjectHandle object{};
    NetEventLedger* events = nullptr;

    bool Has(NetStepFlags flag) const noexcept {
        return HasFlag(flags, flag);
    }

    // InputType이 돌려준 타입의 입력이다. 다른 타입을 물으면 Fatal이다.
    template <typename T>
    const T& Input() const noexcept {
        if (input == nullptr || inputType != GeneratedType<T>::Id()) {
            platform::Fatal("NetStepContext::Input asks for a type that InputType did not return");
        }

        return *static_cast<const T*>(input);
    }

    // tick과 객체와 salt로 정해지는 난수다. 서버와 클라이언트, 처음과 재실행이 같은 값을 얻는다. 한
    // 스텝에서 여럿이 필요하면 salt를 달리한다.
    uint64 Random(uint32 salt) const noexcept {
        return HashCombine(HashCombine(randomSeed, tick), salt);
    }

    // 소리나 효과처럼 한 번만 낼 일이면 참이다. 예측을 다시 돌 때 이미 낸 것이면 거짓이고, 한 tick
    // 밀려 다시 나온 것도 같은 일로 본다. 한 스텝에서 같은 key는 첫 번째만 참이다. 참이라고 그
    // 자리에서 내지 말고 Defer에 맡긴다.
    //
    // 다시 도는 것은 받은 상태의 다음 tick부터다. 그 상태보다 앞에서 서버에서만 난 일은 여기에
    // 나오지 않는다. 그런 일은 필드의 OnReplicated에서 값의 차이로 안다.
    //
    // 사용 예:
    //   if (jumped && context.Once({JumpEvent})) {
    //       context.Defer([this]() noexcept { PlayJumpSound(); });
    //   }
    bool Once(NetEventKey key) const noexcept {
        return events == nullptr || events->Once(object, tick, key);
    }

    // 바로 function을 부른다. 예측을 다시 도는 중이면 모두 돌아 객체가 지금의 자리에 온 뒤에
    // 부르고, 그사이 객체가 없어졌거나 꺼졌거나 접속이 끝났으면 부르지 않는다. 클라이언트도 이
    // 안에서는 RPC를 부를 수 있다. Once와 함께 쓰지 않으면 다시 돌 때마다 나간다. 담는 것은
    // DelegateInlineBytes까지다.
    template <typename F>
    void Defer(F&& function) const noexcept {
        if (events == nullptr) {
            function();
            return;
        }

        if (!events->IsRepairing()) {
            events->Tell(function);
            return;
        }

        auto later = Delegate<void()>::CreateLambda(Forward<F>(function));
        if (!events->TryDefer(object, later)) {
            events->Tell([&later]() noexcept { later.Execute(); });
        }
    }
};

// 고정 스텝마다 도는 Actor나 Component가 구현한다. NetStepSubsystem에 등록한다.
//
// NetStep은 입력, 자기의 Predicted 필드, tick, 움직이지 않는 월드만 읽는다. 실제 시각이나 frame의
// 길이, 동기화하지 않은 난수를 읽으면 서버와 결과가 갈려 보정이 잦아진다.
//
// 세션에서 플레이어의 입력으로 돌려면 그 플레이어의 클라이언트에도 있어야 한다. Component는 복제
// 필드나 RPC를 갖거나 생성자에서 replicated를 켠다. 아니면 서버에서 중립 입력으로만 돈다.
//
// 사용 예:
//   class Hover final : public Component, public NetSteppable {
//       void OnStart() noexcept override {
//           if (auto* steps = GetWorld().GetSubsystem<NetStepSubsystem>()) {
//               (void)steps->Register(*this);
//           }
//       }
//
//       void NetStep(const NetStepContext& context) noexcept override {
//           height_ += context.Input<HoverInput>().lift * context.deltaSeconds;
//       }
//   };
//
// 스레드: 모든 함수는 World의 게임 스레드에서 불린다.
class NetSteppable {
public:
    virtual NetInputType InputType() const noexcept {
        return {};
    }

    // 이 스텝의 입력을 채운다. input은 InputType의 기본값이다. 조종하는 쪽에서만, 스텝마다 한 번
    // 불린다. 한 frame에 여러 번이거나 한 번도 없을 수 있으므로, 눌린 순간(NetEdge)은 모아 두었다가
    // 여기서 한 번만 꺼낸다. 누르고 있는 값은 매번 채운다.
    virtual void ProduceInput(void* input) noexcept {
        static_cast<void>(input);
    }

    virtual void NetStep(const NetStepContext& context) noexcept = 0;

    // NetStep이 Actor의 루트를 옮기는지다. 참이면 위치, 회전, 속도를 Predicted 필드로 갖고
    // CaptureState와 RestoreState에서 루트와 주고받는다. 세션에서는 조종하는 클라이언트가 서버의
    // 위치를 따르지 않고 스스로 옮긴다. 루트가 다른 것에 붙어 있는 동안에는 서버의 자리를 따른다.
    // 등록할 때 한 번 묻는다.
    virtual bool MovesRoot() const noexcept {
        return false;
    }

    // 화면에 그리는 것을 모두 아래에 둔 component다. MovesRoot가 참이고 이것이 루트의 바로 아래면,
    // 고정 스텝 사이와 예측을 바로잡은 뒤를 이 component가 매끄럽게 움직인다. 메시와 카메라를 이
    // 아래에 붙인다. null이면 그린 것이 고정 스텝마다 끊겨 움직인다. frame마다 묻는다.
    //
    // NetStep은 이 아래의 위치를 읽지 않는다. 서버에는 그 위치가 없다. 충돌도 이 아래에 두지
    // 않는다. 상대 위치를 바꾸려면 NetStepSubsystem::SetViewBase를 부른다.
    //
    // 사용 예:
    //   ObjectHandle ViewRoot() const noexcept override { return body_; }
    virtual ObjectHandle ViewRoot() const noexcept {
        return {};
    }

    // 실제 상태를 Predicted 필드에 옮긴다. 스텝의 끝, 물리가 돈 뒤에 불린다.
    virtual void CaptureState() noexcept {
    }

    // Predicted 필드를 실제 상태에 옮긴다. 세션에서만 불린다: 예측이 어긋나 서버의 값을 놓은 뒤와,
    // 필드를 보내는 정밀도로 맞추면서 값이 바뀐 뒤다. CaptureState의 반대이므로, 이어서
    // CaptureState를 부르면 필드가 그대로여야 한다.
    //
    // 사용 예:
    //   void CaptureState() noexcept override { height = body_.Height(); }
    //   void RestoreState() noexcept override { body_.SetHeight(height); }
    virtual void RestoreState() noexcept {
    }

    // Once가 참이었던 일이 예측을 바로잡고 보니 일어나지 않았다. 이미 낸 소리나 효과를 거둔다.
    // 모두 다시 돈 뒤에 불린다. 꺼진 객체에는 알리지 않는다.
    //
    // 다시 돌아 본 tick의 것만 안다. 서버가 거절해 바로 그 tick의 상태가 어긋난 일(쏘았다고 본
    // 발사)은 이미 확인된 tick이라 불리지 않는다. 그런 일은 필드의 OnReplicated에서
    // NetApplyKind::Reconcile일 때 값의 차이로 거둔다.
    virtual void OnPredictionCancelled(NetEventKey key) noexcept {
        static_cast<void>(key);
    }

    // Predicted Array<uint8> 필드의 예측이 서버의 것과 byte로 다를 때 묻는다. 참이면 같다고 보고
    // 바로잡지 않는다. 자기 형식으로 담은 실수의 오차를 봐줄 때 쓴다. field는 그 필드의 이름이다.
    virtual bool IsSameState(StringView field, Span<const uint8> ours,
                             Span<const uint8> theirs) const noexcept {
        static_cast<void>(field);
        static_cast<void>(ours);
        static_cast<void>(theirs);
        return false;
    }

protected:
    ~NetSteppable() = default;
};

} // namespace rocks

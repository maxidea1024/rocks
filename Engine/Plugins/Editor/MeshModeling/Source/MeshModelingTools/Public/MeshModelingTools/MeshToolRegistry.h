#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <MeshModelingTools/MeshToolDesc.h>
#include <MeshModelingTools/MeshToolItem.h>
#include <MeshModelingTools/MeshToolToken.h>

namespace rocks::editor {

class MeshToolSession;

// 메시 도구의 목록이다(Docs/Design/MeshModeling 2.2절). 모듈이 하나를 갖고 모든 창의 세션이 나눠
// 쓴다. 도구 설정의 지난번 값도 여기에 남아 다른 창에서 같은 도구를 켜도 이어진다. 에디터를 끄면
// 사라진다.
//
// 사용 예(도구 모듈 Startup):
//   auto token = registry.Register({.id = "Smooth",
//                                   .displayName = Loc("MeshTool.Smooth.Name", "Smooth"),
//                                   .group = "Deform",
//                                   .settings = TypeIdOf<SmoothToolSettings>(),
//                                   .make = ...,
//                                   .lease = context.Lease()});
//   if (!token) { return Result<void>::Failure(token.Error()); }
//   token_ = Move(token.Value());   // Shutdown: token_.Reset();
//
// 수명: 토큰과 세션보다 오래 산다. 남은 것이 있으면 소멸자가 Fatal이다. 셸 UI 스레드 전용이다.
class ROCKS_MESHMODELINGTOOLS_API MeshToolRegistry {
public:
    explicit MeshToolRegistry(Allocator& allocator) noexcept;
    ~MeshToolRegistry() noexcept;

    MeshToolRegistry(const MeshToolRegistry&) = delete;
    MeshToolRegistry& operator=(const MeshToolRegistry&) = delete;

    // 도구를 등록한다. 오류: 빈 id·이름·make InvalidArgument, 같은 id AlreadyExists, 할당 실패.
    Result<MeshToolToken> Register(MeshToolDesc&& desc) noexcept;

    // 묶음 안 순서, 등록한 차례로 늘어선 목록이다.
    usize Count() const noexcept {
        return entries_.Size();
    }
    MeshToolItem At(usize index) const noexcept;

private:
    friend class MeshToolSession;
    friend class MeshToolToken;

    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : id(allocator), group(allocator) {
        }

        // 코드 lease다. 맨 먼저 선언해 delegate가 부서진 뒤에 놓는다.
        ModuleLease lease{};
        uint64 handle = 0;
        String id;
        String group;
        Text displayName{};
        Text toolTip{};
        ui::VectorImageKey icon{};
        int32 order = 0;
        TypeId settings{};
        Delegate<bool(const MeshToolHost&)> canStart{};
        Delegate<Result<UniquePtr<MeshTool>>(Allocator&)> make{};
    };

    // 도구 설정의 지난번 값이다(객체 그래프 byte).
    struct KeptSettings {
        explicit KeptSettings(Allocator& allocator) noexcept : id(allocator), bytes(allocator) {
        }

        String id;
        Array<uint8> bytes;
    };

    const Entry* Find(StringView id) const noexcept;
    void Release(uint64 handle) noexcept;
    Result<void> AddSession(MeshToolSession& session) noexcept;
    void RemoveSession(MeshToolSession& session) noexcept;
    Span<const uint8> SettingsOf(StringView id) const noexcept;
    Result<void> KeepSettings(StringView id, Array<uint8>&& bytes) noexcept;

    Allocator& allocator_;
    Array<UniquePtr<Entry>> entries_;
    Array<MeshToolSession*> sessions_;
    Array<KeptSettings> kept_;
    uint64 nextHandle_ = 1;
    // 설정 객체의 이름에 쓰는 번호다.
    uint64 nextSettings_ = 1;
};

} // namespace rocks::editor

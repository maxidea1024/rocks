#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <LevelAssetsEditor/LevelScriptHooks.h>
#include <ScriptGame/ScriptProgramHost.h>
#include <ScriptWorld/ScriptSession.h>

// 레벨 임시 Registry의 Sparks 묶기다(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절
// b2-D6·R2·R4·R5 — LevelPackage 3.7절 LP8).
namespace rocks {

class ObjectRegistry;
class ScriptProgram;
class TypeRegistry;
class World;

// LevelScriptRegistryBinder 구현이다: Bind마다 parent host 세대를 빌린 합류 host를 만들어 임시
// Registry에 묶고(편집 모드 — 실행 없음), Release가 풀고 닫는다. parent runtime이 공유 객체에
// 있으면 합류만 하고(재등록 없음), 없으면 합류 host가 클래스를 직접 등록하고 해제한다.
//
// 사용 예(Tryout 편입 — World 생성자):
//   ScriptWorldRegistryBinder binder(allocator, world);
//   auto adopted = AdoptTryoutLevel(allocator, world, body, binder.Get(), &diagnostic);
//
// 사용 예(셸·쿠커 — hook 표 확장):
//   ScriptRegistryContext context{nullptr, &tags, settings};
//   ScriptWorldRegistryBinder binder(allocator, &host, types, context);
//   AssetTypeHooks extension;
//   extension.extension = &binder;
//   extension.extensionKind = LevelScriptRegistryBinderExtension;
//   auto registered = table.Register(GeneratedType<LevelAsset>::Id(), extension);
//
// 실패 규칙(Bind): 만든 스레드가 아님 WrongContext, 셸 생성자에 context.world InvalidArgument, 묶인
// 동안(Release 전) InvalidArgument, 기대 TypeRegistry가 아닌 Registry InvalidArgument(모두 Error
// 로그), 할당 실패 OutOfMemory. host가 없거나 프로그램 링크가 거부되면 묶지 않은 채 성공이다(레벨
// 쪽은 binder 없음과 같다 — Sparks 클래스 노드에서 실패, 링크 거부 원인은 parent 세대마다 Error 한
// 번).
//
// 수명: host·types·context의 사전·설정은 이 객체보다 오래 산다. 묶인 합류가 남은 채 소멸하면
// Fatal이다(Release 실패가 이미 Error를 남겼다). 만든 스레드 전용이다 — Bind·Release는 만든
// 스레드와 비교한다(TypeRegistry·공유 객체 소유 스레드에서 만드는 것은 호출자 몫이다).
class ROCKS_SCRIPTLEVELHOOKS_API ScriptWorldRegistryBinder final
    : public LevelScriptRegistryBinder {
public:
    // Tryout: world의 바깥 subsystem에서 host(SubsystemKeyOf<ScriptProgramHost>())를 찾고, 기대
    // TypeRegistry는 world 것, 링크 문맥은 {world}다(태그·설정·창 액션 사전을 그 World에서 빌린다).
    ScriptWorldRegistryBinder(Allocator& allocator, World& world) noexcept;
    // 셸·쿠커: host(null 가능 — SetHost로 바꾼다), 기대 TypeRegistry, 링크 문맥(world는 null이어야
    // 한다 — 아니면 Error 로그 뒤 모든 Bind가 InvalidArgument).
    ScriptWorldRegistryBinder(Allocator& allocator, ScriptProgramHost* host,
                              const TypeRegistry& types,
                              const ScriptRegistryContext& context) noexcept;
    ~ScriptWorldRegistryBinder() override;

    ScriptWorldRegistryBinder(const ScriptWorldRegistryBinder&) = delete;
    ScriptWorldRegistryBinder& operator=(const ScriptWorldRegistryBinder&) = delete;

    // host가 있으면 자기 자신, 없으면 null이다(쓰는 쪽이 그대로 binder 인자로 넘긴다).
    const LevelScriptRegistryBinder* Get() const noexcept {
        return host_ != nullptr ? this : nullptr;
    }

    // host를 바꾼다(셸 다시 세우기 — R5 순서: SetHost(nullptr) → 옛 host Close → 새 host Open →
    // SetHost(new)). 묶인 동안이면 Error 로그와 InvalidArgument다(옛 host를 닫지 않는다).
    Result<void> SetHost(ScriptProgramHost* host) noexcept;

    // Bind가 성공하고 Release되지 않았는지다(묶지 않은 성공 포함).
    bool IsBound() const noexcept {
        return registry_ != nullptr;
    }

    // registry에 합류 host를 묶는다(위 실패 규칙). registry의 OwnerAccess로 묶는다.
    Result<void> Bind(ObjectRegistry& registry) const noexcept override;

    // Bind한 registry(Shutdown 뒤)의 묶음을 풀고 합류 host를 닫는다. 실패는 Error이고 묶인 채
    // 남는다(다음 Bind는 InvalidArgument).
    void Release(ObjectRegistry& registry) const noexcept override;

private:
    // 묶지 않은 성공의 원인을 parent 세대마다 한 번 Error로 남긴다.
    void ReportUnavailable(StringView reason) const noexcept;

    Allocator& allocator_;
    ScriptProgramHost* host_ = nullptr;
    const TypeRegistry* types_ = nullptr;
    ScriptRegistryContext context_{};
    // 셸 생성자에 world를 줬는지다(모든 Bind 거절).
    bool contextRefused_ = false;
    uint64 owner_ = 0;
    mutable UniquePtr<ScriptProgramHost> joined_;
    mutable ObjectRegistry* registry_ = nullptr;
    // 원인을 남긴 parent 세대다(reportedAny_가 거짓이면 아직 없음 — 세대 없는 host 포함).
    mutable const ScriptProgram* reported_ = nullptr;
    mutable bool reportedAny_ = false;
};

} // namespace rocks

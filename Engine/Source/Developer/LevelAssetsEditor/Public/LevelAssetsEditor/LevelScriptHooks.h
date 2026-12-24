#pragma once

#include <AssetNugget/NuggetKey.h>
#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

// 레벨 본문의 Sparks 클래스 Actor를 다루는 연결 칸이다(Docs/Design/LevelPackage/03-SaveLoad.ko.md
// 3.7절 — LP8a). 레벨 모듈은 ScriptRuntime에 의존하지 않으므로 Sparks 쪽(쿠킹 commandlet·편집기 셸
// session)이 구현해 건다.
//   LevelScriptRegistryBinder  — 임시 Registry(쿠커·Tryout 복사·복제·데이터 버리기 검사)에 Sparks
//                                runtime을 묶는다(Sparks 클래스 객체를 만들려면 그 Registry에
//                                runtime이 있어야 한다 — g2-D3). LevelAsset 형의 hook 표 확장으로
//                                건다.
//   LevelScriptClassKeySource  — 레벨 cookKey에 Sparks 클래스를 정의한 모듈과 그 import 닫힘의
//                                (경로, contentHash)를 넣는다(프로그램이 바뀌면 그 클래스를 쓰는
//                                레벨만 다시 쿠킹). 클래스가 함수에서 쓰는 하드 에셋도 답한다
//                                (레벨·셀과 함께 상주한다 — Docs/Design/SparksRelease.ko.md
//                                4.1절). LevelCookProcessor::SetScriptClassKeySource로 건다.
//
// 사용 예(Sparks 쪽 — 쿠킹 commandlet):
//   class CookScriptBinder final : public LevelScriptRegistryBinder { ... };
//   CookScriptBinder binder(session);
//   AssetTypeHooks hooks;
//   hooks.extension = &binder;
//   hooks.extensionKind = LevelScriptRegistryBinderExtension;
//   auto registered = table.Register(GeneratedType<LevelAsset>::Id(), hooks);
//   processor.SetScriptClassKeySource(&keySource);
namespace rocks {

class AssetTypeHookTable;
class ObjectRegistry;

// LevelAsset 형 hook 표 확장의 종류다(확장 값 = const LevelScriptRegistryBinder*).
inline constexpr Guid LevelScriptRegistryBinderExtension{0x4c50534352424e44ull, 0x4c50386101ull};

// 임시 Registry에 Sparks runtime을 묶는다. Bind·Release는 session 소유 스레드(쿠킹 실행기·편집기
// 게임 스레드)에서 불린다. 레벨 쪽은 임시 Registry를 만든 직후·본문 해석 전에 Bind하고, Shutdown
// 뒤·소멸 전에 Release한다(객체가 모두 회수된 뒤 — ScriptRuntime SR-D2 종료 순서). Bind가 실패하면
// Release를 부르지 않고, Shutdown이 실패하면(객체가 남음) Release하지 않는다(Error 로그 — binder는
// 묶인 채 남는다). Release 전에 다음 Bind가 오면 구현은 InvalidArgument로 거절한다(묶음 하나 —
// g2-D2). 부를 때의 접근 범위는 정하지 않는다(구현이 필요한 scope를 스스로 연다). 묶인 구간 안에서
// 레벨 쪽은 다른 임시 Registry 본문 작업을 열지 않는다(배치·component 쿠커도 그 구간에서 불린다).
// 상태는 구현이 쥔다(const 메서드 — 확장 값이 const 포인터다).
class LevelScriptRegistryBinder {
public:
    virtual ~LevelScriptRegistryBinder() = default;

    // registry에 runtime을 묶는다. 오류는 그 작업(쿠킹·복사·복제·검사)의 실패다.
    virtual Result<void> Bind(ObjectRegistry& registry) const noexcept = 0;

    // Bind가 성공한 registry의 묶음을 푼다(registry는 Shutdown 뒤 — 객체 없음).
    virtual void Release(ObjectRegistry& registry) const noexcept = 0;
};

// 레벨 cookKey의 Sparks 클래스 입력이다. LevelCookProcessor::WriteDerivedKey가 본문
// 형(Level.BodyType 태그 — TypeId 순)마다 부른다(쿠킹 실행기 스레드).
class LevelScriptClassKeySource {
public:
    virtual ~LevelScriptClassKeySource() = default;

    // type이 Sparks 클래스면 그 클래스를 정의한 모듈과 import 닫힘의 (경로, contentHash)를 경로
    // 순으로, 모듈마다 에셋 리터럴이 가리키는 AssetId와 함께 writer에 쓰고 true, 아니면
    // false다(writer는 형마다 새것 — 거짓이면 쓴 byte는 버린다).
    // 오류는 키 유도 실패다.
    virtual Result<bool> WriteClassKey(NuggetKeyWriter& writer, TypeId type) const noexcept = 0;

    // type이 Sparks 클래스면 그 클래스가 함수에서 쓰는 하드 에셋(본문의 `Asset("...")`)을 out 끝에
    // 더한다(순서·중복은 정하지 않는다). 아니면 아무것도 더하지 않는다. 레벨 처리기는 이 에셋을
    // 레벨의 Hard 의존으로 쿠킹하고, 그 클래스가 든 본문·셀과 함께 상주시킨다. 에디터 원천의 준비
    // 스레드와 원천 소유 스레드가 동시에 부를 수 있다. 오류: 할당 실패.
    virtual Result<void> AppendClassAssets(TypeId type, Array<AssetId>& out) const noexcept = 0;
};

// table에서 LevelAsset 형의 binder 확장을 찾는다(table이 null이거나 없으면 null — 할당하지 않는다).
ROCKS_LEVELASSETSEDITOR_API const LevelScriptRegistryBinder*
FindLevelScriptRegistryBinder(const AssetTypeHookTable* table) noexcept;

} // namespace rocks

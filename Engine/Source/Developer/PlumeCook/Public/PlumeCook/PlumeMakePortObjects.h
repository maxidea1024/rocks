#pragma once

#include <Core/Result.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <PlumeCook/PlumePortObjects.h>
#include <PlumeCook/PlumePortOwnerLookup.h>

namespace rocks {

class ObjectRegistry;

// compiled(형식 9 읽기 결과)의 근원마다 포트 객체를 정한다(Docs/Design/Plume/09-DataPorts/
// 09.9-Pu8cPortCook.ko.md 9.9.6절, UE ResolveDIs의 DI 사본). 쿠킹 처리기와 에디터 실행(PU8d·
// PU16)이 함께 쓴다.
// - Object 근원: origin 원소의 그래프 주인(owners)의 portDefaults에서 그 노드의 첫 원소를 찾고,
//   outer 아래 "PlumePort_<근원 번호>"로 근원 타입 class의 새 객체를 만든다. 원소가 있고 진단이
//   없으면 PlumeCopyPort로 복사하고, 원소가 없거나 진단이 있으면 새 객체 그대로다(진단은 issues에
//   used로 남는다 — 쿠킹이 Error로 바꾼다).
// - User 근원: 빈 RootRef다(쿠킹이 userParameterObjects로 검사한다).
// - 검사하는 주인: 시스템, 활성 slot 이미터 판, Object 근원 origin이 가리킨 이미터 slot·스크립트
//   판(한 번씩 — 처리기 스크립트는 비활성 slot에도 있다).
//   주인마다 PlumeCheckPortDefaults를 한 번 부르고 진단을 out.issues에 더한다.
// - 렌더러 정보 포트 사본(RendererInfoPortBase 하위)은 가리키는 렌더러가 시스템
//   (owners.FindSystem)의 활성 slot 고른 판 렌더러인지 본다(PlumeRendererInSystem — 09.14-
//   Pu8f3RendererInfoPorts.ko.md 9.14.6절). 아니면 out.rendererIssues에 더하고 함수는 성공한다
//   (쿠킹이 Error로 바꾼다). 참조가 깨졌으면 그 빌리기 오류로 실패한다.
//
// 사용 예:
//   PlumePortObjects objects(allocator);
//   if (auto made = PlumeMakePortObjects(registry, access, compiled, owners, systemHandle,
//                                        objects);
//       !made) { return made; }
//
// 오류: 근원·origin이 compiled 안 범위 밖이거나, origin 주인 종류가 None이거나, 근원 타입이 포트
// 타입이 아님 InvalidArgument,
// 주인 찾기 오류(NotFound 등), 주인 class 다름 TypeMismatch, "PlumePort_<번호>" 자식이 이미 있음
// AlreadyExists, NewObject·PlumeCopyPort·PlumeCheckPortDefaults 오류, OutOfMemory. 실패하면
// 그때까지 만든 사본을 Discard하고 out을 비운다. 편집 데이터가 없는 빌드는 Unsupported다.
// 스레드: registry 소유 스레드다(주인·포트를 잠깐씩 빌린다). registry가 처리 중이면(GC 등) 그
// 오류를 돌려준다.
ROCKS_PLUMECOOK_API Result<void>
PlumeMakePortObjects(ObjectRegistry& registry, const ObjectAccessContext& access,
                     const PlumeCompiledSystemData& compiled, const PlumePortOwnerLookup& owners,
                     ObjectHandle outer, PlumePortObjects& out) noexcept;

} // namespace rocks

#pragma once

#include <Object/PropertyBag.h>
#include <ObjectSerialization/ObjectGraph.h>

// 매개변수 묶음 값 같음이다(Docs/Design/ReflectionExtensions.ko.md 28.4절 — UE
// FInstancedPropertyBag::Identical 대응). ObjectRuntime에는 struct 값 같음이 없어 struct 멤버를
// 독립 struct Record(SaveStructRecord) byte로 비교하므로 ObjectSerialization에 둔다.
namespace rocks {

// left와 right가 같은 묶음인지 본다.
//
// - 둘 다 비었으면 참, 하나만 비었으면 거짓이다.
// - 서술: 수·순서와 각 서술의 id·값 종류·type id·컨테이너·키 종류·키 type id가 같고, 이름은
//   NameTextEquals(ASCII 대소문자 무시 — UE FName 같음)다.
// - 값(서술마다): Bool·정수·enum은 값, 실수는 비트(NaN 비트가 같으면 같고 0과 −0은 다르다 —
//   ValueSame과 같다), String은 byte, Name은 Name 같음(대소문자 무시), Text는 Text::IsIdentical,
//   Soft는 자산 ID와 경로, Class는 TypeId, weak Object는 handle, struct는 SaveStructRecord
//   byte(struct 안 Set·Map은 저장 순서, Name은 철자를 본다 — Record 같음의 한계).
// - 컨테이너: Array는 길이와 원소별, Set은 수가 같고 한쪽 원소가 모두 다른 쪽에 있음, Map은 수가
//   같고 한쪽 키마다 다른 쪽에 있고 값이 같음(순서 무관 — UE는 순서까지 본다).
//
// registry·access는 struct Record를 쓸 Registry와 그 소유 스레드 접근 문맥이다(Name 값·ClassRef
// 판정이 그 Registry를 쓴다). scratch는 비교 동안의 사본(Record byte·키 목록)에 쓴다.
//
// 사용 예:
//   auto same = PropertyBagIdentical(scratch, registry, registry.OwnerAccess(), current, saved);
//   if (!same) {
//       return Result<void>::Failure(same.Error());
//   }
//   if (!same.Value()) { /* 바뀌었다 */ }
//
// 오류: scratch 할당 실패 OutOfMemory, struct 멤버(단일·원소·Map 값)가 살아 있는 weak 대상을
// 담으면 Unsupported(Record는 그래프 밖 weak 값을 null로 쓰므로 비교할 수 없다 — 조용히 같다고 하지
// 않는다), 그 밖의 SaveStructRecord 오류(다른 스레드 WrongThread 등)는 그대로다.
ROCKS_OBJECTSERIALIZATION_API Result<bool> PropertyBagIdentical(Allocator& scratch,
                                                                ObjectRegistry& registry,
                                                                const ObjectAccessContext& access,
                                                                const PropertyBag& left,
                                                                const PropertyBag& right) noexcept;

} // namespace rocks

#pragma once

#include <Object/ObjectRegistry.h>

namespace rocks {

// StripEditorOnlyLevelObjects의 결과다.
struct LevelStripResult {
    // Level actors에서 뺀 EditorOnly 클래스 Actor 수다.
    uint32 removedActors = 0;
    // 남은 Actor의 components에서 뺀 EditorOnly 클래스 Component 수다.
    uint32 removedComponents = 0;
};

// 편입하지 않은 level에서 EditorOnly 클래스(ROCKS_CLASS(EditorOnly) — 클래스 플래그 하나, LP-W5)
// 객체를 뺀다(Docs/Design/LevelPackage/06-World.ko.md 6.2절 LP-W6 — 쿠킹 전처리, UE
// AActor::IsEditorOnly로 쿠킹에서 빼는 것과 같은 몫). Level actors에서 EditorOnly Actor를, 남은
// Actor의 components에서 EditorOnly Component를 순서를 지키며 뺀다(뺀 자리에 null 원소를 남기지
// 않는다). 소유 배열 밖에서 강한 참조로 가리키지 않으면 뺀 객체는 Cooked 인코딩(Include 발견)이
// 찾지 않고, 그것을 가리키던 weak는 graph 규칙대로 null이 된다. 소유 배열 밖 강한 참조는 저장
// 검증(EditorOnlyStrongReference)이 막는다 — LP3w 전에는 이 함수가 그 검증을 부르지 않는다. 버릴
// 임시 Registry(쿠커·복제 hook·Tryout 복제 사본)에서만 부른다.
//
// 오류: level이 Level이 아니면 TypeMismatch, 편입한 Level(World 장부에 있음)이면 InvalidArgument,
// EditorOnly Component가 비EditorOnly Actor의 root면 InvalidArgument(그대로 빼면 root가 사라진다 —
// 저장 검증 EditorOnlyRoot가 먼저 막는다), 객체 접근 오류는 그 오류. 실패해도 그때까지 뺀 원소는
// 돌아오지 않는다(임시 Registry를 버린다).
//
// 사용 예(쿠커):
//   auto stripped = StripEditorOnlyLevelObjects(scratch, access, level);
//   if (stripped) { Log::Display(LogCook, "{Actors} editor-only actors removed", ...); }
ROCKS_WORLD_API Result<LevelStripResult>
StripEditorOnlyLevelObjects(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle level) noexcept;

} // namespace rocks

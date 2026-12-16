#pragma once

#include <InspectorGallery/InspectorGalleryEntry.h>
#include <InspectorGallery/InspectorGalleryMode.h>
#include <InspectorGallery/InspectorGalleryBeam.h>
#include <InspectorGallery/InspectorGalleryPulse.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Containers/OrderedSet.h>
#include <Core/Math/Color.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/Component.h>

namespace rocks::inspector_gallery {

// Inspector 부품 갤러리 객체다(Docs/Design/RocksStrata 29장 ST6e2 — UE UPropertyEditorTestObject):
// 범주마다 Inspector 행 종류를 하나씩 둔다. Basic(기본 값·enum, 고급·ReadOnly·DisplayOnly 행
// 하나씩), Math(Core 값 타입 미러), Containers(배열·Set·Map), Shapes(Optional·InstancedStruct),
// References(객체· 클래스 참조 — 에셋 참조는 셸 에셋 세션과 Registry가 달라 두지 않는다),
// Conditions(InlineToggle· EnableIf·ShowIf), Units(범위·끌기 범위·단위). 컨테이너·글자 기본값은
// 갤러리 장면이 채운다.
ROCKS_CLASS()
class InspectorGalleryComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit InspectorGalleryComponent(Allocator& allocator) noexcept
        : Component(allocator), label(allocator), numbers(allocator), entries(allocator),
          labels(allocator), scores(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Basic") bool active = true;
    ROCKS_PROPERTY(Edit, Category = "Basic") int32 count = 3;
    ROCKS_PROPERTY(Edit, Category = "Basic") int64 bigCount = 9000000000;
    ROCKS_PROPERTY(Edit, Category = "Basic") uint8 level = 7;
    ROCKS_PROPERTY(Edit, Category = "Basic") float speed = 1.5f;
    ROCKS_PROPERTY(Edit, Category = "Basic") double precise = 0.125;
    ROCKS_PROPERTY(Edit, Category = "Basic") String label;
    ROCKS_PROPERTY(Edit, Category = "Basic") Name tag;
    // 화면 문구 칸(원문 상자 + 고급 메뉴 — Docs/Design/Localization 6.4절 LZ5c1). 첫 객체는 에셋
    // 문구, 둘째는 번역 안 함(Invariant)이다.
    ROCKS_PROPERTY(Edit, Category = "Basic") Text caption;
    ROCKS_PROPERTY(Edit, Category = "Basic") InspectorGalleryMode mode = InspectorGalleryMode::Run;
    ROCKS_PROPERTY(Edit, Category = "Basic", Advanced) float tuning = 2.0f;
    ROCKS_PROPERTY(ReadOnly, Edit, Category = "Basic") int32 lockedCount = 42;
    ROCKS_PROPERTY(DisplayOnly, Category = "Basic") int32 shownCount = 5;

    ROCKS_PROPERTY(Edit, Category = "Math") Vec3 location { 100.0f, 0.0f, 50.0f };
    ROCKS_PROPERTY(Edit, Category = "Math") Vec3d offset;
    ROCKS_PROPERTY(Edit, Category = "Math") IntVec2 cell;
    ROCKS_PROPERTY(Edit, Category = "Math") Rotator<double> turn;
    ROCKS_PROPERTY(Edit, Category = "Math") Quatd spin;
    ROCKS_PROPERTY(Edit, Category = "Math") LinearColor glow { 1.0f, 0.5f, 0.2f, 1.0f };
    ROCKS_PROPERTY(Edit, Category = "Math") Color tint { 255, 255, 255, 255 };
    ROCKS_PROPERTY(Edit, Category = "Math") Transform place;

    ROCKS_PROPERTY(Edit, Category = "Containers") Array<int32> numbers;
    ROCKS_PROPERTY(Edit, Category = "Containers") Array<InspectorGalleryEntry> entries;
    ROCKS_PROPERTY(Edit, Category = "Containers") OrderedSet<Name> labels;
    ROCKS_PROPERTY(Edit, Category = "Containers") OrderedMap<Name, int32> scores;

    ROCKS_PROPERTY(Edit, Category = "Shapes") Optional<float> radius;
    ROCKS_PROPERTY(Edit, Category = "Shapes") Optional<InspectorGalleryEntry> extra;
    ROCKS_PROPERTY(Edit, Category = "Shapes") InstancedStruct<> payload;

    ROCKS_PROPERTY(Edit, Category = "References") ObjectRef<Actor> target;
    ROCKS_PROPERTY(Edit, Category = "References") ClassRef<Component> partClass;

    ROCKS_PROPERTY(Edit, Category = "Conditions", InlineToggle) bool useLimit = false;
    ROCKS_PROPERTY(Edit, Category = "Conditions", EnableIf = "useLimit") int32 limit = 10;
    ROCKS_PROPERTY(Edit, Category = "Conditions") bool expert = false;
    ROCKS_PROPERTY(Edit, Category = "Conditions", ShowIf = "expert") int32 detail = 0;

    ROCKS_PROPERTY(Edit, Category = "Units", Min = 0, Max = 1000, SliderMin = 0, SliderMax = 100,
                   Units = "Centimeters")
    float distance = 50.0f;
    ROCKS_PROPERTY(Edit, Category = "Units", Units = "Seconds") float duration = 2.0f;
};

} // namespace rocks::inspector_gallery

#pragma once

#include <Base/Compiler.h>
#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <Object/PropertyBag.h>
#include <Object/SoftObjectRef.h>

// 에셋 bundle·EditorOnly 클래스 시험 에셋이다(Docs/Design/AssetSystem 10.2절 "A4e 구현
// 세부" — A4e2): 필드 지정자 AssetBundles(단일·배열·struct 사슬·Map 키·InstancedStruct 내용·
// PropertyBag 멤버·지정 없음·EditorOnly 경로)와 클래스 표지 EditorOnly(에셋·하위 객체).
namespace rocks::asset_fixture {

// bundle 슬롯이다(사슬 제한 — 소프트 참조의 실효 bundle은 바깥 필드 목록과의 교집합이다). icon은
// 자기 목록 {UI, Game}과 바깥 목록의 교집합, any는 바깥 목록 그대로다.
ROCKS_STRUCT()
struct BundleSlot {
    ROCKS_GENERATED_BODY()

    explicit BundleSlot(Allocator& allocator) noexcept : icon(allocator), any(allocator) {
    }

    ROCKS_PROPERTY(AssetBundles = "UI,Game") SoftObjectRef<Asset> icon;
    ROCKS_PROPERTY() SoftObjectRef<Asset> any;
};

// AssetBundles 필드를 가진 에셋이다. portrait는 공백 있는 목록(정규 텍스트 "UI,Game"), levels는
// 배열, slot은 struct 사슬(UI), weights는 Map 키, extra는 InstancedStruct 내용(Game), plain은 지정
// 없음, bagged는 PropertyBag 멤버(Game — 리플렉션 B9n4a), baggedList는 묶음 배열 원소(Game), tail은
// 묶음 뒤의 목록 필드(UI — 빈 묶음이 단계를 남기지 않는지 본다), editorExtra·editorSoft·editorBag은
// EditorOnly 경로(쿠킹 패키지에서 빠지므로 bundle에 들지 않는다).
ROCKS_CLASS()
struct BundleAsset final : Asset {
    ROCKS_GENERATED_BODY()

    explicit BundleAsset(Allocator& allocator) noexcept
        : portrait(allocator), levels(allocator), slot(allocator), plain(allocator),
          weights(allocator), baggedList(allocator), tail(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          editorSoft(allocator)
#endif
    {
    }

    ROCKS_PROPERTY(AssetBundles = " UI , Game ") SoftObjectRef<Asset> portrait;
    ROCKS_PROPERTY(AssetBundles = "Game") Array<SoftObjectRef<Asset>> levels;
    ROCKS_PROPERTY(AssetBundles = "UI") BundleSlot slot;
    ROCKS_PROPERTY() SoftObjectRef<Asset> plain;
    ROCKS_PROPERTY(AssetBundles = "Audio") OrderedMap<SoftObjectRef<Asset>, int32> weights;
    ROCKS_PROPERTY(AssetBundles = "Game") InstancedStruct<> extra;
    ROCKS_PROPERTY(AssetBundles = "Game") PropertyBag bagged;
    ROCKS_PROPERTY(AssetBundles = "Game") Array<PropertyBag> baggedList;
    ROCKS_PROPERTY(AssetBundles = "UI") SoftObjectRef<Asset> tail;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly) InstancedStruct<> editorExtra;
    ROCKS_PROPERTY(EditorOnly) SoftObjectRef<Asset> editorSoft;
    ROCKS_PROPERTY(EditorOnly) PropertyBag editorBag;
#endif
};

// 목록 없는 PropertyBag 하나만 가진 에셋이다(리플렉션 B9n4a): 필드 자체는 목록이 없어도 묶음 배치
// struct 멤버가 자기 목록을 가질 수 있으므로 bundle 대상 타입이다.
ROCKS_CLASS()
struct BagBundleAsset final : Asset {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() PropertyBag bag;
};

// AssetBundles 필드를 가진 하위 객체다(Docs/Design/ModularGameplay 6.2절 — 저장이 하위 객체의
// 필드도 태그로 쓴다). 자기 아래에 같은 하위 객체를 둘 수 있다.
ROCKS_CLASS()
struct BundlePart final : Object {
    ROCKS_GENERATED_BODY()

    explicit BundlePart(Allocator& allocator) noexcept : art(allocator), sound(allocator) {
    }

    ROCKS_PROPERTY(AssetBundles = "Game") SoftObjectRef<Asset> art;
    ROCKS_PROPERTY(AssetBundles = "Audio") SoftObjectRef<Asset> sound;
};

// 편집기 전용 하위 객체다(쿠킹이 부분 트리째 빼므로 그 아래의 필드도 태그가 되지 않는다).
ROCKS_CLASS(EditorOnly)
struct EditorBundlePart final : Object {
    ROCKS_GENERATED_BODY()

    explicit EditorBundlePart(Allocator& allocator) noexcept : art(allocator) {
    }

    ROCKS_PROPERTY(AssetBundles = "Game") SoftObjectRef<Asset> art;
};

// 편집기 전용 에셋 클래스다(쿠킹 대상이 아니다 — NeverCook과 같은 규칙).
ROCKS_CLASS(EditorOnly)
struct EditorToolAsset final : Asset {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 value = 0;
};

// 편집기 전용 하위 객체 클래스다(쿠킹 패키지 쓰기가 부분 트리째 빼고 참조를 null로 쓴다).
ROCKS_CLASS(EditorOnly)
struct EditorNote final : Object {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 value = 0;
};

} // namespace rocks::asset_fixture

#pragma once

#include <Ai/Blackboard/BlackboardKeyType.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class NamePool;
struct ObjectAccessContext;
class ObjectRegistry;

// key 하나의 실행 사본이다(에셋 사슬을 편 번호 순).
struct BlackboardLayoutKey {
    explicit BlackboardLayoutKey(Allocator& allocator) noexcept : type(allocator) {
    }

    Name name;
    BlackboardKeyType type;
    bool instanceSynced = false;
    // 값 블록 안 위치(byte)다.
    uint32 offset = 0;
};

// blackboard 에셋과 부모 사슬을 편 불변 key 표다(Docs/Design/AiRuntime 2.4절, AID2). UE
// UBlackboardData의 key 함수(GetKeyID·GetNumKeys…)를 대신한다. 에셋 객체를 가리키지 않으므로
// lease와 수명이 무관하고, 같은 에셋을 쓰는 component들이 SharedPtr<const BlackboardLayout>로
// 나눈다. 만든 뒤 바꾸지 않는다.
//
// 사용 예:
//   auto layout = BuildBlackboardLayout(assets, access, blackboardHandle, allocator);
//   if (layout) { (void)blackboard.InitializeBlackboard(Move(layout.Value())); }
//
// 스레드: 불변이라 어느 스레드에서나 읽는다.
class ROCKS_AI_API BlackboardLayout {
public:
    explicit BlackboardLayout(Allocator& allocator) noexcept
        : keys_(allocator), chain_(allocator), assetName_(allocator) {
    }

    uint32 NumKeys() const noexcept {
        return static_cast<uint32>(keys_.Size());
    }

    bool IsValidKey(BlackboardKey key) const noexcept {
        return key < keys_.Size();
    }

    // 이름의 key 번호다(자식 에셋 key부터 사슬을 따라 — UE InternalGetKeyID(CheckParentKeys)).
    // 없거나 None이면 InvalidBlackboardKey다.
    BlackboardKey KeyId(Name name) const noexcept;

    // 문자열 이름의 key 번호다(Sparks 함수가 쓴다 — 14.9절). 이름 pool에 새 이름을 넣지 않는다.
    // 비었거나 없는 이름이면 InvalidBlackboardKey다.
    BlackboardKey KeyIdByText(StringView name) const noexcept;

    // key 이름이다(없는 번호는 None).
    Name KeyName(BlackboardKey key) const noexcept;

    // key 종류·설정이다(없는 번호는 null).
    const BlackboardKeyType* KeyType(BlackboardKey key) const noexcept;

    // key 실행 사본이다(없는 번호는 null).
    const BlackboardLayoutKey* Key(BlackboardKey key) const noexcept;

    bool IsKeyInstanceSynced(BlackboardKey key) const noexcept;

    // 동기 key가 하나라도 있는지다(UE bHasSynchronizedKeys).
    bool HasSynchronizedKeys() const noexcept {
        return hasSynchronizedKeys_;
    }

    // 자식(초기화한) 에셋 handle이다. 같은 에셋인지 이 값으로 본다.
    ObjectHandle Asset() const noexcept {
        return chain_.IsEmpty() ? ObjectHandle{} : chain_[0];
    }

    // 사슬 에셋 수(자식 포함)다.
    usize ChainLength() const noexcept {
        return chain_.Size();
    }

    // 사슬의 index번 에셋 handle이다(0 = 자식, 끝 = 뿌리, 범위 밖은 null).
    ObjectHandle ChainAsset(usize index) const noexcept {
        return index < chain_.Size() ? chain_[index] : ObjectHandle{};
    }

    // 사슬의 index번 에셋이 가진 첫 key 번호와 key 수다(UE FirstKeyID·Keys.Num(), 범위 밖은 무효
    // 번호·0).
    BlackboardKey ChainFirstKey(usize index) const noexcept;
    uint32 ChainKeyCount(usize index) const noexcept;

    // asset이 내 부모 사슬(자식 제외)에 있는지다(UE IsChildOf).
    bool IsChildOf(ObjectHandle asset) const noexcept;

    // 같은 에셋이거나 한쪽이 다른 쪽 사슬에 있거나 부모끼리 관련됐는지다(UE IsRelatedTo).
    bool IsRelatedTo(const BlackboardLayout& other) const noexcept;

    // 값 블록 크기·정렬(byte)이다.
    usize ValueBytes() const noexcept {
        return valueBytes_;
    }

    usize ValueAlignment() const noexcept {
        return valueAlignment_;
    }

    // key 값의 값 블록 안 위치(byte)다. 없는 번호는 0이다(IsValidKey로 먼저 본다).
    uint32 ValueOffset(BlackboardKey key) const noexcept {
        return key < keys_.Size() ? keys_[key].offset : 0;
    }

    // 에셋 Registry의 이름 pool이다(key 이름을 글자로 읽을 때 — 엔진 pool, null일 수 있다).
    NamePool* Names() const noexcept {
        return names_;
    }

    // 만들 때의 자식 에셋 이름이다(설명·로그 — 이름 없는 에셋은 "(unnamed blackboard)").
    StringView AssetName() const noexcept {
        return assetName_.View();
    }

private:
    // BuildBlackboardLayout이 채운다(Private/Blackboard/BlackboardLayout.cpp).
    friend class BlackboardLayoutBuilder;

    Array<BlackboardLayoutKey> keys_;
    // 자식부터 뿌리까지의 에셋과 각 에셋의 첫 key·key 수다.
    Array<ObjectHandle> chain_;
    BlackboardKey chainFirst_[MaxBlackboardParentDepth] = {};
    uint32 chainCount_[MaxBlackboardParentDepth] = {};
    usize valueBytes_ = 0;
    usize valueAlignment_ = 1;
    bool hasSynchronizedKeys_ = false;
    // 에셋 Registry의 이름 pool(엔진 pool — key 이름 글자)과 자식 에셋 이름(설명·로그)이다.
    NamePool* names_ = nullptr;
    String assetName_;
};

// blackboard 에셋(과 부모 사슬)의 실행 사본을 만든다(Docs/Design/AiRuntime 2.4절). 만드는 동안만
// 에셋을 빌린다. 오류(앞에 원인 Error 로그와 "Blackboard asset ... has errors" Error 로그):
// 사슬 순환·깊이 초과·자기 key 이름이 부모 사슬에 있음·key 수 초과 InvalidArgument, Struct key의
// struct를 복사할 수 없음 Unsupported(2.11.1절), 없는 객체·Borrow 실패는 그 오류, 할당 실패.
// Struct key 기본값은 allocator로 복사한다(사본의 TypeLease가 그 struct 등록을 붙잡는다).
ROCKS_AI_API Result<SharedPtr<const BlackboardLayout>>
BuildBlackboardLayout(ObjectRegistry& assets, const ObjectAccessContext& access,
                      ObjectHandle blackboard, Allocator& allocator) noexcept;

} // namespace rocks

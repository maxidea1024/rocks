#pragma once

#include <Ai/Eqs/EnvQueryRuntimeGenerator.h>
#include <Ai/Eqs/EnvQueryRuntimeTest.h>
#include <Ai/Eqs/EnvQueryTypes.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class NamePool;
struct ObjectAccessContext;
class ObjectRegistry;

// 질의 에셋의 불변 실행 사본이다(UE CreateQueryInstance의 instance 원형 — Docs/Design/AiRuntime
// 11.7절, AID64). option마다 실행 생성기와 거른 시험, run mode별 시험 순서 둘을 가진다. 질의
// instance가 SharedPtr로 쥔다.
//
// 사용 예:
//   auto made = BuildEnvQueryTemplate(assets, access, queryHandle, allocator);
//   if (!made) { return made.Error(); }
//   const EnvQueryTemplate& query = *made.Value();
//
// 스레드: 불변이라 어느 스레드에서도 읽는다. 실행 노드는 World의 게임 스레드에서 부른다.
class ROCKS_AI_API EnvQueryTemplate {
public:
    // option 하나다(UE FEnvQueryOptionInstance).
    struct Option {
        explicit Option(Allocator& allocator) noexcept
            : tests(allocator), defaultOrder(allocator), singleResultOrder(allocator) {
        }

        // 실행 생성기다(유효함이 보장된다).
        UniquePtr<EnvQueryRuntimeGenerator> generator;
        // 걸러 남은 시험(에셋 순서)이다.
        Array<UniquePtr<EnvQueryRuntimeTest>> tests;
        // AllMatching·RandomBest 시험 순서(tests 번호)다.
        Array<uint16> defaultOrder;
        // SingleResult 시험 순서(tests 번호)다.
        Array<uint16> singleResultOrder;
        // 에셋 option 번호다(UE SourceOptionIndex).
        int32 sourceOptionIndex = 0;

        // mode의 시험 순서다.
        Span<const uint16> Order(EnvQueryRunMode mode) const noexcept {
            return mode == EnvQueryRunMode::SingleResult ? singleResultOrder.View()
                                                         : defaultOrder.View();
        }
    };

    explicit EnvQueryTemplate(Allocator& allocator) noexcept
        : name_(allocator), options_(allocator) {
    }

    EnvQueryTemplate(const EnvQueryTemplate&) = delete;
    EnvQueryTemplate& operator=(const EnvQueryTemplate&) = delete;

    // 질의 이름(에셋 이름)이다.
    StringView Name() const noexcept {
        return name_.View();
    }

    Span<const Option> Options() const noexcept {
        return options_.View();
    }

    // 만든 에셋이다(캐시 열쇠 — 이 객체가 에셋을 쥐지는 않는다).
    ObjectHandle Asset() const noexcept {
        return asset_;
    }

    // 에셋 Registry의 이름 pool이다(data provider 매개변수 이름이 이 pool의 Name이다 — 요청
    // 매개변수 이름도 이 pool에서 찾는다). 없으면 null이다. pool은 Registry 수명이다.
    NamePool* Names() const noexcept {
        return names_;
    }

private:
    friend class EnvQueryTemplateBuilder;

    String name_;
    Array<Option> options_;
    ObjectHandle asset_;
    NamePool* names_ = nullptr;
};

// query 에셋에서 template을 만든다(Docs/Design/AiRuntime 11.7절). 에셋 범위에서 부르고 만드는
// 동안만 에셋을 빌린다. 실행 노드는 allocator로 만든다(template 수명). null option·생성기·무효
// 생성기는 Error 뒤 그 option을, 받지 않는 item 형식의 시험은 Warning 뒤 그 시험을 뺀다. 오류(앞에
// 원인 로그): 남은 option 없음·형식 검사 실패·노드 만들기 설정 오류 InvalidArgument, Borrow 오류,
// 할당 실패.
//
// 사용 예:
//   auto made = BuildEnvQueryTemplate(assets, access, queryHandle, allocator);
ROCKS_AI_API Result<SharedPtr<const EnvQueryTemplate>>
BuildEnvQueryTemplate(ObjectRegistry& assets, const ObjectAccessContext& access, ObjectHandle query,
                      Allocator& allocator) noexcept;

} // namespace rocks

// Task 13.1: 플랫폼 독립 텍스트 입력 중재기. 호출을 기록하는 mock 플랫폼과 수집 sink 위에서
// 소유권·영역·경계·실패 행렬을 검사한다. SDL도 ICU도 없다.
#include "doctest.h"

#include "Platform/NativeInputEvent.h"
#include "Platform/NativeKeyModifiers.h"
#include "Platform/NativeTextEvent.h"
#include "Platform/TextInputArbiter.h"
#include "Platform/TextInputOwner.h"
#include "Rendering/GraphicsDevice.h"
#include "Text/TextDiagnostic.h"
#include "UI/UIRuntimeIdentity.h"

#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

using molga::PixelRectU32;
using molga::WindowId;
using molga::platform::ITextInputPlatform;
using molga::platform::NativeInputEvent;
using molga::platform::NativeInputEventKind;
using molga::platform::NativeKeyModifiers;
using molga::platform::NativeTextEvent;
using molga::platform::NativeTextEventKind;
using molga::platform::TextInputArbiter;
using molga::platform::TextInputArea;
using molga::platform::TextInputOwner;
using molga::platform::TextInputOwnerAuthority;
using molga::platform::TextInputOwnerKind;
using molga::platform::TextInputOwnerRequest;
using molga::platform::TextInputOwnerStamp;
using molga::platform::TextInputOwnerToken;
using molga::platform::TextInputOwnerTransition;
using molga::platform::TextInputOwnerTransitionStatus;
using molga::text::TextDiagnosticCode;
using molga::text::TextSeverity;
using molga::ui::UIRuntimeTargetIdentity;

constexpr std::uint64_t kMax = std::numeric_limits<std::uint64_t>::max();

namespace {

UIRuntimeTargetIdentity MakeTarget(std::uint64_t gen, unsigned obj, std::size_t type,
                                   std::uint64_t inst) {
    UIRuntimeTargetIdentity identity;
    identity.worldGeneration = gen;
    identity.objectId = obj;
    identity.componentRuntimeTypeId = type;
    identity.componentInstanceId = inst;
    return identity;
}

// 기준 값 하나와 필드 하나씩만 다른 변형들. 한 필드라도 비교에서 빠지면 그 변형이
// 기준과 같다고 읽혀 실패한다.
template <typename T>
void CheckOneFieldDifferences(const T& base, const std::vector<T>& variants) {
    CHECK(base == base);
    CHECK_FALSE(base != base);
    for (std::size_t i = 0; i < variants.size(); ++i) {
        CAPTURE(i);
        CHECK(base != variants[i]);
        CHECK_FALSE(base == variants[i]);
    }
}

// 호출을 "Op:<window>" 문자열로 순서대로 기록한다. 13.3의 bridge 시험이 같은 철자
// ("Start:20", "SetArea:20", "Clear:20", "Stop:20")를 기대하므로 바꾸지 않는다.
class MockTextInputPlatform final : public ITextInputPlatform {
public:
    bool ClearComposition(WindowId w, std::string& error) override {
        return Record("Clear", w, error);
    }
    bool StopTextInput(WindowId w, std::string& error) override {
        return Record("Stop", w, error);
    }
    bool StartTextInput(WindowId w, std::string& error) override {
        return Record("Start", w, error);
    }
    bool SetTextInputArea(WindowId w, PixelRectU32 rect, std::int32_t cursorOffset,
                          std::string& error) override {
        lastArea_ = std::make_pair(rect, cursorOffset);
        return Record("SetArea", w, error);
    }

    const std::vector<std::string>& Calls() const noexcept { return calls_; }
    void ClearCalls() { calls_.clear(); }
    // 다음 번 op 호출 하나를 실패시킨다(오류 문자열 "injected <op> failure"). 실패한 호출도 기록된다.
    void FailNext(std::string op) { failNext_.push_back(std::move(op)); }
    const std::optional<std::pair<PixelRectU32, std::int32_t>>& LastArea() const noexcept {
        return lastArea_;
    }

private:
    bool Record(const char* op, WindowId w, std::string& error) {
        calls_.push_back(std::string(op) + ":" + std::to_string(w));
        for (auto it = failNext_.begin(); it != failNext_.end(); ++it) {
            if (*it == op) {
                failNext_.erase(it);
                error = std::string("injected ") + op + " failure";
                return false;
            }
        }
        return true;
    }

    std::vector<std::string> calls_;
    std::vector<std::string> failNext_;
    std::optional<std::pair<PixelRectU32, std::int32_t>> lastArea_;
};

using Calls = std::vector<std::string>;

struct TextInputArbiterFixture {
    MockTextInputPlatform platform;
    molga::text::VectorTextDiagnosticSink diagnostics;
    TextInputArbiter arbiter{platform, diagnostics};

    TextInputArbiter& Arbiter() { return arbiter; }
    const std::vector<std::string>& Calls() const { return platform.Calls(); }
    void ClearCalls() { platform.ClearCalls(); }

    std::size_t Count(TextDiagnosticCode code) const {
        std::size_t count = 0;
        for (const auto& d : diagnostics.Diagnostics()) {
            if (d.code == code) ++count;
        }
        return count;
    }
    std::size_t Count(TextDiagnosticCode code, TextSeverity severity) const {
        std::size_t count = 0;
        for (const auto& d : diagnostics.Diagnostics()) {
            if (d.code == code && d.severity == severity) ++count;
        }
        return count;
    }

    static UIRuntimeTargetIdentity Target(std::uint64_t gen, unsigned obj, std::size_t type,
                                          std::uint64_t inst) {
        return MakeTarget(gen, obj, type, inst);
    }
    UIRuntimeTargetIdentity TargetA() const { return Target(1, 2, 3, 4); }
    UIRuntimeTargetIdentity TargetB() const { return Target(1, 5, 3, 6); }

    static TextInputOwner RuntimeOwner(const UIRuntimeTargetIdentity& target) {
        return TextInputOwner{TextInputOwnerKind::RuntimeUITextInput, target};
    }
    static TextInputOwner EditorOwner() {
        return TextInputOwner{TextInputOwnerKind::EditorImGui, std::nullopt};
    }
    // keyboardFocusVerified=false → 권한 EditorBridge: 종류/권한 불일치로 거절되는 "미검증" 요청(Q7).
    TextInputOwnerRequest RuntimeGameViewRequest(WindowId w, const UIRuntimeTargetIdentity& target,
                                                 bool keyboardFocusVerified) const {
        return {w, RuntimeOwner(target),
                keyboardFocusVerified
                    ? TextInputOwnerAuthority::RuntimeGameViewKeyboardFocused
                    : TextInputOwnerAuthority::EditorBridge};
    }
    TextInputOwnerRequest RuntimeStandaloneRequest(WindowId w,
                                                   const UIRuntimeTargetIdentity& target,
                                                   bool windowFocusVerified) const {
        return {w, RuntimeOwner(target),
                windowFocusVerified
                    ? TextInputOwnerAuthority::RuntimeStandaloneWindowFocused
                    : TextInputOwnerAuthority::EditorBridge};
    }
    TextInputOwnerRequest EditorRequest(WindowId w) const {
        return {w, EditorOwner(), TextInputOwnerAuthority::EditorBridge};
    }

    static NativeTextEvent Commit(WindowId w, std::uint64_t sequence, std::string utf8) {
        NativeTextEvent event;
        event.sequence = sequence;
        event.windowId = w;
        event.timestampNanoseconds = sequence * 1000;
        event.kind = NativeTextEventKind::Commit;
        event.utf8 = std::move(utf8);
        return event;
    }
    static NativeTextEvent Editing(WindowId w, std::uint64_t sequence, std::string utf8,
                                   std::int32_t start, std::int32_t length) {
        NativeTextEvent event = Commit(w, sequence, std::move(utf8));
        event.kind = NativeTextEventKind::Editing;
        event.editingStartUtf8Characters = start;
        event.editingLengthUtf8Characters = length;
        return event;
    }
    NativeTextEvent Stamp(NativeTextEvent event) {
        return arbiter.StampForCurrentOwner(std::move(event));
    }
    static TextInputOwnerStamp StampOf(const TextInputOwnerToken& t) {
        return {t.owner.kind, t.owner.runtimeTarget, t.generation};
    }
};

// 전환 값 하나를 필드 순서대로 짓는다: (status, retired, current, boundary, published, cancel).
TextInputOwnerTransition Tr(TextInputOwnerTransitionStatus status,
                            std::optional<TextInputOwnerToken> retired,
                            std::optional<TextInputOwnerToken> current,
                            std::uint64_t boundary, bool published, bool cancel) {
    TextInputOwnerTransition t;
    t.status = status;
    t.retired = std::move(retired);
    t.current = std::move(current);
    t.boundarySequence = boundary;
    t.boundaryPublished = published;
    t.cancelEngineComposition = cancel;
    return t;
}

constexpr auto kNoChange = TextInputOwnerTransitionStatus::NoChange;
constexpr auto kApplied = TextInputOwnerTransitionStatus::Applied;
constexpr auto kRejected = TextInputOwnerTransitionStatus::Rejected;
constexpr auto kPlatformFailed = TextInputOwnerTransitionStatus::PlatformFailed;
constexpr auto kExhausted = TextInputOwnerTransitionStatus::GenerationExhausted;
constexpr std::nullopt_t kNone = std::nullopt;

}  // namespace

TEST_CASE("value types compare every field under C++17") {
    {
        const NativeKeyModifiers base{true, false, true, false};
        std::vector<NativeKeyModifiers> v(4, base);
        v[0].shift = !base.shift;
        v[1].control = !base.control;
        v[2].alt = !base.alt;
        v[3].gui = !base.gui;
        CheckOneFieldDifferences(base, v);
    }
    const TextInputOwner runtimeA{TextInputOwnerKind::RuntimeUITextInput,
                                  MakeTarget(1, 2, 3, 4)};
    {
        std::vector<TextInputOwner> v(2, runtimeA);
        v[0].kind = TextInputOwnerKind::EditorImGui;
        v[1].runtimeTarget = MakeTarget(1, 2, 3, 5);
        CheckOneFieldDifferences(runtimeA, v);
    }
    {
        const TextInputOwnerStamp base{TextInputOwnerKind::RuntimeUITextInput,
                                       MakeTarget(1, 2, 3, 4), 9};
        std::vector<TextInputOwnerStamp> v(3, base);
        v[0].kind = TextInputOwnerKind::EditorImGui;
        v[1].runtimeTarget = MakeTarget(1, 2, 3, 5);
        v[2].generation = 10;
        CheckOneFieldDifferences(base, v);
    }
    {
        const TextInputOwnerRequest base{
            7, runtimeA, TextInputOwnerAuthority::RuntimeGameViewKeyboardFocused};
        std::vector<TextInputOwnerRequest> v(3, base);
        v[0].windowId = 8;
        v[1].owner.runtimeTarget = MakeTarget(1, 2, 3, 5);
        v[2].authority = TextInputOwnerAuthority::RuntimeStandaloneWindowFocused;
        CheckOneFieldDifferences(base, v);
    }
    const TextInputOwnerToken token{7, 9, runtimeA};
    {
        std::vector<TextInputOwnerToken> v(3, token);
        v[0].windowId = 8;
        v[1].generation = 10;
        v[2].owner.runtimeTarget = MakeTarget(1, 2, 3, 5);
        CheckOneFieldDifferences(token, v);
    }
    {
        const TextInputArea base{{1, 2, 30, 10}, 3};
        std::vector<TextInputArea> v(5, base);
        v[0].rect.x = 9;
        v[1].rect.y = 9;
        v[2].rect.width = 9;
        v[3].rect.height = 9;
        v[4].cursorOffset = -3;
        CheckOneFieldDifferences(base, v);
    }
    {
        TextInputOwnerTransition base;
        base.status = TextInputOwnerTransitionStatus::Applied;
        base.retired = token;
        base.current = TextInputOwnerToken{7, 10, runtimeA};
        base.boundarySequence = 5;
        base.boundaryPublished = true;
        base.cancelEngineComposition = true;
        std::vector<TextInputOwnerTransition> v(6, base);
        v[0].status = TextInputOwnerTransitionStatus::NoChange;
        v[1].retired = std::nullopt;
        v[2].current = TextInputOwnerToken{7, 11, runtimeA};
        v[3].boundarySequence = 6;
        v[4].boundaryPublished = false;
        v[5].cancelEngineComposition = false;
        CheckOneFieldDifferences(base, v);
    }
}

TEST_CASE("native text events deep-copy their UTF-8 and share the outer sequence") {
    NativeTextEvent copied;
    {
        std::string source = u8"한글";
        copied.utf8 = source;
    }
    // 원본 버퍼가 죽은 뒤에도 복사본은 자기 바이트를 갖는다.
    CHECK(copied.utf8 == u8"한글");
    CHECK(copied.utf8.size() == 6);

    NativeInputEvent outer;
    outer.kind = NativeInputEventKind::TextCommit;
    outer.sequence = 42;
    outer.text = copied;
    outer.text->sequence = 42;
    REQUIRE(outer.text.has_value());
    CHECK(outer.sequence == outer.text->sequence);
    CHECK(outer.text->kind == NativeTextEventKind::Commit);
    CHECK_FALSE(static_cast<bool>(outer.text->ownerAtIngest));
    CHECK((outer.text->ownerAtIngest == TextInputOwnerStamp{}));
    CHECK_FALSE(outer.textInputOwnerTransition.has_value());

    // 부호 있는 휠/축 값은 따로 든다.
    outer.deltaX = -2.5f;
    outer.deltaY = 4.0f;
    outer.axisValue = -0.75f;
    CHECK(outer.deltaX == -2.5f);
    CHECK(outer.deltaY == 4.0f);
    CHECK(outer.axisValue == -0.75f);

    NativeInputEvent copy = outer;
    copy.text->utf8 = "changed";
    CHECK(outer.text->utf8 == u8"한글");
}

TEST_CASE("same owner and area are strictly idempotent") {
    TextInputArbiterFixture f;
    const auto request = f.RuntimeGameViewRequest(7, f.TargetA(), /* keyboardFocusVerified */ true);
    const auto acquired = f.Arbiter().SetOwner(request);
    REQUIRE(acquired.current);
    const auto first = *acquired.current;
    CHECK(first.generation != 0);
    CHECK(first.windowId == 7);
    CHECK(first.owner == f.RuntimeOwner(f.TargetA()));
    CHECK((acquired == Tr(kApplied, kNone, first, 1, true, false)));
    CHECK((f.Calls() == Calls{"Start:7"}));
    f.ClearCalls();

    const auto second = f.Arbiter().SetOwner(request);
    REQUIRE(second.current);
    CHECK(second.status == kNoChange);
    CHECK(second.current->generation == first.generation);
    CHECK_FALSE(second.cancelEngineComposition);
    CHECK((second == Tr(kNoChange, kNone, first, 1, false, false)));
    CHECK(f.Calls().empty());

    const TextInputArea area{{1, 2, 30, 10}, 3};
    const auto placed = f.Arbiter().SetArea(first, area);
    CHECK(placed.Accepted());
    CHECK((placed == Tr(kApplied, kNone, first, 2, true, false)));
    CHECK((f.Calls() == Calls{"SetArea:7"}));
    REQUIRE(f.platform.LastArea());
    CHECK((f.platform.LastArea()->first == PixelRectU32{1, 2, 30, 10}));
    CHECK(f.platform.LastArea()->second == 3);
    f.ClearCalls();

    const auto again = f.Arbiter().SetArea(first, {{1, 2, 30, 10}, 3});
    CHECK(again.status == kNoChange);
    CHECK((again == Tr(kNoChange, kNone, first, 2, false, false)));
    CHECK(f.Calls().empty());

    // 권한은 소유자 값의 일부가 아니다: 같은 대상을 다른 검증 경로로 요청해도 그대로다.
    const auto standalone =
        f.Arbiter().SetOwner(f.RuntimeStandaloneRequest(7, f.TargetA(), true));
    CHECK((standalone == Tr(kNoChange, kNone, first, 2, false, false)));
    CHECK(f.Calls().empty());
    CHECK(f.diagnostics.Diagnostics().empty());
}

TEST_CASE("arbiter enforces runtime over editor priority atomically") {
    TextInputArbiterFixture f;
    const auto runtimeResult = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(10, f.TargetA(), true));
    REQUIRE(runtimeResult.current);
    const auto runtime = *runtimeResult.current;
    f.ClearCalls();
    const auto deniedEditor = f.Arbiter().SetOwner(f.EditorRequest(10));
    CHECK(deniedEditor.status == kRejected);
    CHECK((deniedEditor == Tr(kRejected, kNone, runtime, 1, false, false)));
    CHECK(f.Calls().empty());
    CHECK(f.Arbiter().CurrentOwner(10) == runtime);

    const auto editorOtherResult = f.Arbiter().SetOwner(f.EditorRequest(20));
    REQUIRE(editorOtherResult.current);
    const auto editorOther = *editorOtherResult.current;
    CHECK((editorOtherResult == Tr(kApplied, kNone, editorOther, 1, true, false)));
    CHECK((f.Calls() == Calls{"Start:20"}));
    f.ClearCalls();
    const auto deniedRuntime =
        f.Arbiter().SetOwner(f.RuntimeGameViewRequest(20, f.TargetB(), false));
    CHECK(deniedRuntime.status == kRejected);
    CHECK((deniedRuntime == Tr(kRejected, kNone, editorOther, 1, false, false)));
    CHECK(f.Calls().empty());
    const auto runtimeOther = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(20, f.TargetB(), true));
    REQUIRE(runtimeOther.current);
    CHECK((f.Calls() == Calls{"Clear:20", "Stop:20", "Start:20"}));
    CHECK(runtimeOther.current->owner == f.RuntimeOwner(f.TargetB()));
    CHECK(runtimeOther.current->generation > editorOther.generation);
    CHECK((runtimeOther == Tr(kApplied, editorOther, *runtimeOther.current, 2, true, false)));
    CHECK(f.Arbiter().CurrentOwner(10) == runtime);
    CHECK(f.Arbiter().CurrentOwner(20) == *runtimeOther.current);

    // 미검증 런타임 요청은 종류/권한이 어긋난 요청이다(Q4, Q7). 경합은 조용하다.
    CHECK(f.Count(TextDiagnosticCode::ReferenceInvalid) == 1);
    CHECK(f.Count(TextDiagnosticCode::TextInputUnavailable) == 0);
}

TEST_CASE("stamping writes only the owner stamp and acceptance is pure") {
    TextInputArbiterFixture f;
    const auto acquired = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true));
    REQUIRE(acquired.current);
    const auto tA = *acquired.current;

    const NativeTextEvent in = f.Editing(7, 9, u8"ㅎ", 0, 1);
    const NativeTextEvent out = f.Stamp(in);
    CHECK(out.sequence == in.sequence);
    CHECK(out.windowId == in.windowId);
    CHECK(out.timestampNanoseconds == in.timestampNanoseconds);
    CHECK(out.kind == NativeTextEventKind::Editing);
    CHECK(out.utf8 == in.utf8);
    CHECK(out.editingStartUtf8Characters == 0);
    CHECK(out.editingLengthUtf8Characters == 1);
    CHECK((out.ownerAtIngest == f.StampOf(tA)));
    CHECK(f.Arbiter().Accepts(tA, out));

    const NativeTextEvent zeroWindow = f.Stamp(f.Commit(0, 10, "q"));
    CHECK((zeroWindow.ownerAtIngest == TextInputOwnerStamp{}));
    CHECK_FALSE(f.Arbiter().CurrentOwner(0).has_value());

    // const 질의는 창 항목을 만들지 않는다.
    CHECK_FALSE(f.Arbiter().Accepts(tA, 99, 9, f.StampOf(tA)));
    CHECK_FALSE(f.Arbiter().CurrentOwner(99).has_value());
    CHECK((f.Calls() == Calls{"Start:7"}));
    CHECK(f.diagnostics.Diagnostics().empty());
}

TEST_CASE("the owner-generation allocator never publishes zero or reuses a value") {
    using molga::platform::AcquireTextOwnerGeneration;
    using molga::platform::PeekTextOwnerGenerationForTesting;
    using molga::platform::ScopedTextOwnerGenerationForTesting;

    const auto first = AcquireTextOwnerGeneration();
    const auto second = AcquireTextOwnerGeneration();
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    CHECK(*first != 0);
    CHECK(*second > *first);
    // Peek은 **다음에 낼** 값이다(세계 세대 할당기와 같은 모양).
    CHECK(PeekTextOwnerGenerationForTesting() == *second + 1);

    {
        ScopedTextOwnerGenerationForTesting guard(kMax);
        CHECK_FALSE(AcquireTextOwnerGeneration().has_value());
        // 소진 뒤에도 값은 최댓값에 멈춘다: 감기지 않고 0을 내지 않는다.
        CHECK_FALSE(AcquireTextOwnerGeneration().has_value());
        CHECK(PeekTextOwnerGenerationForTesting() == kMax);
    }
    const auto third = AcquireTextOwnerGeneration();
    REQUIRE(third.has_value());
    CHECK(*third > *second);

    {
        // 0은 "세대 없음"이다. 0에서 출발한 할당기는 0을 내는 대신 거절한다.
        ScopedTextOwnerGenerationForTesting guard(0);
        CHECK_FALSE(AcquireTextOwnerGeneration().has_value());
        CHECK_FALSE(AcquireTextOwnerGeneration().has_value());
        CHECK(PeekTextOwnerGenerationForTesting() == 0);
    }
    const auto fourth = AcquireTextOwnerGeneration();
    REQUIRE(fourth.has_value());
    CHECK(*fourth > *third);
}

TEST_CASE("malformed owner requests are rejected without side effects") {
    using molga::platform::PeekTextOwnerGenerationForTesting;

    struct Row {
        const char* name;
        TextInputOwnerRequest request;
        bool runtimeShaped;
    };
    const auto target = TextInputArbiterFixture::Target(1, 2, 3, 4);
    const std::vector<Row> rows{
        {"window 0", {0, TextInputArbiterFixture::EditorOwner(), TextInputOwnerAuthority::EditorBridge}, false},
        {"None owner", {7, TextInputOwner{}, TextInputOwnerAuthority::EditorBridge}, false},
        {"runtime without identity",
         {7, {TextInputOwnerKind::RuntimeUITextInput, std::nullopt},
          TextInputOwnerAuthority::RuntimeGameViewKeyboardFocused},
         true},
        {"runtime with zero identity",
         {7, {TextInputOwnerKind::RuntimeUITextInput, TextInputArbiterFixture::Target(0, 0, 0, 0)},
          TextInputOwnerAuthority::RuntimeGameViewKeyboardFocused},
         true},
        {"editor with identity",
         {7, {TextInputOwnerKind::EditorImGui, target}, TextInputOwnerAuthority::EditorBridge},
         false},
        {"runtime with editor authority",
         {7, TextInputArbiterFixture::RuntimeOwner(target), TextInputOwnerAuthority::EditorBridge},
         true},
        {"editor with standalone authority",
         {7, TextInputArbiterFixture::EditorOwner(),
          TextInputOwnerAuthority::RuntimeStandaloneWindowFocused},
         false},
        {"editor with game view authority",
         {7, TextInputArbiterFixture::EditorOwner(),
          TextInputOwnerAuthority::RuntimeGameViewKeyboardFocused},
         false},
    };

    for (const Row& row : rows) {
        for (const bool withOwner : {false, true}) {
            CAPTURE(row.name);
            CAPTURE(withOwner);
            TextInputArbiterFixture f;
            std::uint64_t boundaryBefore = 0;
            if (withOwner) {
                // 런타임 모양 요청은 편집기 소유자 위에 보낸다 — 우선순위 규칙이 대신
                // 거절하지 못하게.
                const auto pre = f.Arbiter().SetOwner(row.runtimeShaped
                                                          ? f.EditorRequest(7)
                                                          : f.RuntimeGameViewRequest(7, f.TargetA(), true));
                REQUIRE(pre.status == kApplied);
                boundaryBefore = pre.boundarySequence;
            }
            const WindowId w = row.request.windowId;
            const auto ownerBefore = f.Arbiter().CurrentOwner(w);
            const auto window7Before = f.Arbiter().CurrentOwner(7);
            const auto peekBefore = PeekTextOwnerGenerationForTesting();
            f.ClearCalls();
            const std::size_t diagnosticsBefore = f.diagnostics.Diagnostics().size();

            const auto result = f.Arbiter().SetOwner(row.request);
            CHECK(result.status == kRejected);
            CHECK_FALSE(result.retired.has_value());
            CHECK(result.current == ownerBefore);
            CHECK(result.boundarySequence == (w == 0 ? 0 : boundaryBefore));
            CHECK_FALSE(result.boundaryPublished);
            CHECK_FALSE(result.cancelEngineComposition);
            CHECK(f.Calls().empty());
            CHECK(PeekTextOwnerGenerationForTesting() == peekBefore);
            CHECK(f.Arbiter().CurrentOwner(w) == ownerBefore);
            CHECK(f.Arbiter().CurrentOwner(7) == window7Before);

            const auto& all = f.diagnostics.Diagnostics();
            REQUIRE(all.size() == diagnosticsBefore + 1);
            CHECK(all.back().code == TextDiagnosticCode::ReferenceInvalid);
            CHECK(all.back().severity == TextSeverity::Warning);
            CHECK(all.back().subsystem == "platform.textInput");
            CHECK(f.Count(TextDiagnosticCode::TextInputUnavailable) == 0);
        }
    }
}

namespace {

// 14.1의 UITextInputSystem::ApplyOwnerTransition 자리에 서는 시험 전용 기록기. 프로덕션 코드가
// 아니다 — 전환 **값**이 멱등 적용을 가능하게 하는지만 본다(창별 최신 경계 하나, 취소는 한 번).
struct RecordingOwnerTransitionApplier {
    std::unordered_map<WindowId, TextInputOwnerTransition> latest;
    std::string committedText = "abc";
    std::string composition = u8"ㅎ";
    int cancelCount = 0;

    void Apply(WindowId w, const TextInputOwnerTransition& t) {
        if (!t.boundaryPublished) return;  // NoChange/Rejected/변경 전 실패: 아무것도 하지 않는다
        auto it = latest.find(w);
        if (it != latest.end() && t.boundarySequence <= it->second.boundarySequence) return;
        latest[w] = t;
        if (t.cancelEngineComposition) {
            ++cancelCount;
            composition.clear();
        }
    }
};

}  // namespace

TEST_CASE("one owner per window: runtime A to runtime B splits text at the boundary") {
    TextInputArbiterFixture f;
    const auto acquired = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true));
    REQUIRE(acquired.current);
    const auto tA = *acquired.current;
    CHECK(acquired.boundarySequence == 1);

    const auto e100 = f.Stamp(f.Commit(7, 100, "x"));
    CHECK((e100.ownerAtIngest == f.StampOf(tA)));
    CHECK(e100.utf8 == "x");
    CHECK(e100.sequence == 100);

    f.ClearCalls();
    const auto toB = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetB(), true));
    CHECK((f.Calls() == Calls{"Clear:7", "Stop:7", "Start:7"}));
    REQUIRE(toB.current);
    const auto tB = *toB.current;
    CHECK((toB == Tr(kApplied, tA, tB, 100, true, true)));
    CHECK(tB.generation > tA.generation);
    CHECK(tB.owner.runtimeTarget == f.TargetB());
    CHECK(f.Arbiter().CurrentOwner(7) == tB);

    // 경계 이전에 도장 받은 텍스트는 A의 것이고 B의 것이 아니다.
    CHECK(f.Arbiter().Accepts(tA, e100));
    CHECK_FALSE(f.Arbiter().Accepts(tB, e100));
    const auto e101 = f.Stamp(f.Commit(7, 101, "y"));
    CHECK((e101.ownerAtIngest == f.StampOf(tB)));
    CHECK(f.Arbiter().Accepts(tB, e101));
    CHECK_FALSE(f.Arbiter().Accepts(tA, e101));

    f.ClearCalls();
    const auto backToA = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true));
    CHECK((f.Calls() == Calls{"Clear:7", "Stop:7", "Start:7"}));
    REQUIRE(backToA.current);
    CHECK((backToA == Tr(kApplied, tB, *backToA.current, 101, true, true)));
    // 같은 대상이 돌아와도 세대는 새것이다 — 옛 A의 도장은 새 A의 텍스트가 아니다.
    CHECK(backToA.current->generation > tB.generation);
    CHECK(backToA.current->generation != tA.generation);
    CHECK_FALSE(f.Arbiter().Accepts(*backToA.current, e100));
    CHECK(f.diagnostics.Diagnostics().empty());
}

TEST_CASE("applied boundaries increase strictly without native text and stale release is rejected") {
    TextInputArbiterFixture f;
    const auto a = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true));
    REQUIRE(a.current);
    const auto tA = *a.current;
    CHECK((a == Tr(kApplied, kNone, tA, 1, true, false)));
    const auto b = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetB(), true));
    REQUIRE(b.current);
    const auto tB = *b.current;
    CHECK((b == Tr(kApplied, tA, tB, 2, true, true)));
    const auto area = f.Arbiter().SetArea(tB, {{0, 0, 10, 10}, 0});
    CHECK((area == Tr(kApplied, kNone, tB, 3, true, false)));

    // 경계 아래의 시퀀스라 다음 경계는 여전히 B+1 쪽에서 나온다.
    const auto e = f.Stamp(f.Commit(7, 2, "s"));
    CHECK((e.ownerAtIngest == f.StampOf(tB)));

    f.ClearCalls();
    const auto released = f.Arbiter().Release(tB);
    CHECK((f.Calls() == Calls{"Clear:7", "Stop:7"}));
    CHECK((released == Tr(kApplied, tB, kNone, 4, true, true)));
    CHECK_FALSE(f.Arbiter().CurrentOwner(7).has_value());

    f.ClearCalls();
    const auto stale = f.Arbiter().Release(tB);
    CHECK((stale == Tr(kRejected, kNone, kNone, 4, false, false)));
    CHECK(f.Calls().empty());
    CHECK_FALSE(f.Arbiter().CurrentOwner(7).has_value());

    CHECK(f.Arbiter().Accepts(tB, e));
    const auto post = f.Stamp(f.Commit(7, 5, "n"));
    CHECK(post.ownerAtIngest.generation == 0);
    CHECK((post.ownerAtIngest == TextInputOwnerStamp{}));
    CHECK_FALSE(f.Arbiter().Accepts(tB, post));
    CHECK(f.diagnostics.Diagnostics().empty());
}

TEST_CASE("editor yields to an authorized runtime owner and never takes it back") {
    TextInputArbiterFixture f;
    const auto e = f.Arbiter().SetOwner(f.EditorRequest(20));
    REQUIRE(e.current);
    const auto tE = *e.current;
    CHECK((e == Tr(kApplied, kNone, tE, 1, true, false)));
    CHECK((f.Calls() == Calls{"Start:20"}));

    f.ClearCalls();
    const TextInputArea area{{4, 5, 40, 12}, 6};
    CHECK((f.Arbiter().SetArea(tE, area) == Tr(kApplied, kNone, tE, 2, true, false)));
    CHECK((f.Calls() == Calls{"SetArea:20"}));

    f.ClearCalls();
    const auto a = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(20, f.TargetA(), true));
    // 편집기의 영역을 새 소유자에게 다시 걸지 않는다(Q2).
    CHECK((f.Calls() == Calls{"Clear:20", "Stop:20", "Start:20"}));
    REQUIRE(a.current);
    const auto tA = *a.current;
    // 은퇴한 쪽이 편집기라 엔진 조합을 취소하지 않는다.
    CHECK((a == Tr(kApplied, tE, tA, 3, true, false)));

    f.ClearCalls();
    // 영역 저장소가 비었으므로 같은 사각형도 실제 호출이 된다.
    CHECK((f.Arbiter().SetArea(tA, area) == Tr(kApplied, kNone, tA, 4, true, false)));
    CHECK((f.Calls() == Calls{"SetArea:20"}));

    f.ClearCalls();
    CHECK((f.Arbiter().SetOwner(f.EditorRequest(20)) == Tr(kRejected, kNone, tA, 4, false, false)));
    CHECK(f.Calls().empty());
    CHECK((f.Stamp(f.Commit(20, 1, "k")).ownerAtIngest == f.StampOf(tA)));
    CHECK(f.diagnostics.Diagnostics().empty());
}

TEST_CASE("release and native window loss retire with cancel only for runtime owners") {
    TextInputArbiterFixture f;
    const auto a = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true));
    REQUIRE(a.current);
    const auto tA = *a.current;
    const auto e50 = f.Stamp(f.Commit(7, 50, "k"));

    f.ClearCalls();
    const auto lost = f.Arbiter().OnWindowFocusLost(7, 60);
    CHECK((f.Calls() == Calls{"Clear:7", "Stop:7"}));
    CHECK((lost == Tr(kApplied, tA, kNone, 60, true, true)));
    CHECK_FALSE(f.Arbiter().CurrentOwner(7).has_value());
    const auto e61 = f.Stamp(f.Commit(7, 61, "z"));
    CHECK_FALSE(static_cast<bool>(e61.ownerAtIngest));
    CHECK(e61.ownerAtIngest.generation == 0);
    CHECK(f.Arbiter().Accepts(tA, e50));
    CHECK_FALSE(f.Arbiter().Accepts(tA, e61));

    f.ClearCalls();
    CHECK((f.Arbiter().OnWindowFocusLost(7, 90) == Tr(kNoChange, kNone, kNone, 60, false, false)));
    CHECK(f.Calls().empty());
    // 소유자 없는 포커스 상실도 제공된 시퀀스를 기록한다: 다음 경계는 그 뒤다.
    const auto again = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true));
    REQUIRE(again.current);
    CHECK((again == Tr(kApplied, kNone, *again.current, 90, true, false)));
    CHECK((f.Calls() == Calls{"Start:7"}));

    const auto e = f.Arbiter().SetOwner(f.EditorRequest(30));
    REQUIRE(e.current);
    const auto tE = *e.current;
    f.ClearCalls();
    CHECK((f.Arbiter().OnWindowFocusLost(30, 5) == Tr(kApplied, tE, kNone, 5, true, false)));
    CHECK((f.Calls() == Calls{"Clear:30", "Stop:30"}));

    f.ClearCalls();
    CHECK((f.Arbiter().OnWindowFocusLost(0, 7) == Tr(kRejected, kNone, kNone, 0, false, false)));
    CHECK(f.Calls().empty());
    CHECK_FALSE(f.Arbiter().CurrentOwner(0).has_value());
    CHECK(f.diagnostics.Diagnostics().empty());
}

TEST_CASE("applying the same transition twice cancels A once and keeps committed text") {
    TextInputArbiterFixture f;
    RecordingOwnerTransitionApplier r;
    const auto a = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true));
    REQUIRE(a.current);
    const auto t = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetB(), true));
    REQUIRE(t.current);
    const auto tB = *t.current;
    REQUIRE(t.cancelEngineComposition);

    r.Apply(7, t);
    r.Apply(7, t);
    CHECK(r.cancelCount == 1);
    CHECK(r.composition.empty());
    CHECK(r.committedText == "abc");
    CHECK((r.latest[7] == t));

    r.Apply(7, f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetB(), true)));
    CHECK(r.cancelCount == 1);

    const auto area = f.Arbiter().SetArea(tB, {{0, 0, 10, 10}, 0});
    REQUIRE(area.status == kApplied);
    r.Apply(7, area);
    CHECK(r.cancelCount == 1);
    CHECK(r.latest[7].boundarySequence == area.boundarySequence);
    CHECK(area.boundarySequence > t.boundarySequence);

    r.Apply(7, f.Arbiter().Release(tB));
    CHECK(r.cancelCount == 2);
    CHECK(r.committedText == "abc");
}

TEST_CASE("detached windows own text independently") {
    TextInputArbiterFixture f;
    const auto a = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true));
    const auto e = f.Arbiter().SetOwner(f.EditorRequest(20));
    REQUIRE(a.current);
    REQUIRE(e.current);
    const auto tA = *a.current;
    const auto tE = *e.current;
    CHECK((f.Calls() == Calls{"Start:7", "Start:20"}));
    CHECK(a.boundarySequence == 1);
    CHECK(e.boundarySequence == 1);

    f.ClearCalls();
    // 편집기 은퇴는 Release 경로에서도 조합을 취소하지 않는다.
    CHECK((f.Arbiter().Release(tE) == Tr(kApplied, tE, kNone, 2, true, false)));
    CHECK((f.Calls() == Calls{"Clear:20", "Stop:20"}));
    CHECK(f.Arbiter().CurrentOwner(7) == tA);

    // 창 20의 워터마크만 올린다. 창 7의 경계는 그 값을 보지 않는다.
    f.ClearCalls();
    CHECK((f.Arbiter().OnWindowFocusLost(20, 500) == Tr(kNoChange, kNone, kNone, 2, false, false)));
    CHECK(f.Calls().empty());
    CHECK((f.Stamp(f.Commit(20, 600, "w")).ownerAtIngest == TextInputOwnerStamp{}));
    CHECK((f.Arbiter().SetArea(tA, {{0, 0, 10, 10}, 0}) == Tr(kApplied, kNone, tA, 2, true, false)));
    CHECK((f.Calls() == Calls{"SetArea:7"}));
    CHECK(f.Arbiter().CurrentOwner(7) == tA);

    NativeTextEvent ev20 = f.Commit(20, 601, "v");
    ev20.ownerAtIngest = f.StampOf(tA);
    CHECK_FALSE(f.Arbiter().Accepts(tA, ev20));
    CHECK_FALSE(f.Arbiter().Accepts(tA, 7, 0, f.StampOf(tA)));
    CHECK((f.Stamp(f.Commit(7, 3, "a")).ownerAtIngest == f.StampOf(tA)));
    CHECK((f.Stamp(f.Commit(20, 602, "b")).ownerAtIngest == TextInputOwnerStamp{}));
    CHECK(f.diagnostics.Diagnostics().empty());
}

TEST_CASE("editor-shaped or stale tokens cannot move or release a runtime owner") {
    TextInputArbiterFixture f;
    const auto a = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true));
    REQUIRE(a.current);
    const auto tA = *a.current;
    const TextInputOwnerToken fake{7, tA.generation, f.EditorOwner()};
    const TextInputOwnerToken stale{7, tA.generation + 1, f.RuntimeOwner(f.TargetA())};
    const TextInputArea area{{0, 0, 10, 10}, 0};
    f.ClearCalls();

    const auto expected = Tr(kRejected, kNone, tA, 1, false, false);
    CHECK((f.Arbiter().SetArea(fake, area) == expected));
    CHECK((f.Arbiter().SetArea(stale, area) == expected));
    CHECK((f.Arbiter().Release(fake) == expected));
    CHECK((f.Arbiter().Release(stale) == expected));
    CHECK(f.Calls().empty());
    CHECK(f.Arbiter().CurrentOwner(7) == tA);
    CHECK(f.diagnostics.Diagnostics().empty());
}

TEST_CASE("a failed Start leaves the window without a text owner") {
    using molga::platform::PeekTextOwnerGenerationForTesting;
    TextInputArbiterFixture f;

    SUBCASE("no old owner") {
        const auto peek = PeekTextOwnerGenerationForTesting();
        f.platform.FailNext("Start");
        const auto failed = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true));
        CHECK((f.Calls() == Calls{"Start:7"}));
        CHECK((failed == Tr(kPlatformFailed, kNone, kNone, 0, false, false)));
        CHECK_FALSE(f.Arbiter().CurrentOwner(7).has_value());
        CHECK(f.Count(TextDiagnosticCode::TextInputUnavailable) == 1);
        CHECK(f.Count(TextDiagnosticCode::TextInputUnavailable, TextSeverity::Error) == 1);
        REQUIRE_FALSE(f.diagnostics.Diagnostics().empty());
        CHECK(f.diagnostics.Diagnostics().back().message ==
              "StartTextInput failed for window 7: injected Start failure");
        CHECK(f.diagnostics.Diagnostics().back().sceneObjectId == f.TargetA().objectId);
        CHECK((f.Stamp(f.Commit(7, 1, "q")).ownerAtIngest == TextInputOwnerStamp{}));
        // 얻은 세대는 되돌리지 않고 태운다.
        CHECK(PeekTextOwnerGenerationForTesting() == peek + 1);

        f.ClearCalls();
        const auto retry = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true));
        REQUIRE(retry.current);
        CHECK(retry.current->generation != 0);
        CHECK((retry == Tr(kApplied, kNone, *retry.current, 1, true, false)));
        CHECK((f.Calls() == Calls{"Start:7"}));
    }

    SUBCASE("old owner A") {
        const auto a = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true));
        REQUIRE(a.current);
        const auto tA = *a.current;
        const auto old = f.Stamp(f.Commit(7, 1, "o"));
        f.ClearCalls();
        f.platform.FailNext("Start");
        const auto failed = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetB(), true));
        CHECK((f.Calls() == Calls{"Clear:7", "Stop:7", "Start:7"}));
        CHECK((failed == Tr(kPlatformFailed, tA, kNone, 2, true, true)));
        CHECK_FALSE(f.Arbiter().CurrentOwner(7).has_value());
        CHECK(f.Arbiter().Accepts(tA, old));
        CHECK((f.Stamp(f.Commit(7, 2, "p")).ownerAtIngest == TextInputOwnerStamp{}));
        CHECK(f.Count(TextDiagnosticCode::TextInputUnavailable, TextSeverity::Error) == 1);
        CHECK(f.diagnostics.Diagnostics().size() == 1);
    }
}

TEST_CASE("failed Clear, Stop and SetArea are diagnosed without losing the requested end state") {
    TextInputArbiterFixture f;
    const auto a = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true));
    REQUIRE(a.current);
    const auto tA = *a.current;
    const auto old = f.Stamp(f.Commit(7, 1, "o"));
    f.ClearCalls();

    SUBCASE("failed Clear on owner change") {
        f.platform.FailNext("Clear");
        const auto toB = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetB(), true));
        CHECK((f.Calls() == Calls{"Clear:7", "Stop:7", "Start:7"}));
        REQUIRE(toB.current);
        const auto tB = *toB.current;
        CHECK((toB == Tr(kApplied, tA, tB, 2, true, true)));
        CHECK(f.Count(TextDiagnosticCode::TextInputUnavailable, TextSeverity::Error) == 1);
        CHECK(f.diagnostics.Diagnostics().size() == 1);
        CHECK(f.diagnostics.Diagnostics().back().message ==
              "ClearComposition failed for window 7: injected Clear failure");
        CHECK(f.Arbiter().CurrentOwner(7) == tB);
        CHECK(f.Arbiter().Accepts(tA, old));
        CHECK((f.Stamp(f.Commit(7, 3, "n")).ownerAtIngest == f.StampOf(tB)));
    }

    SUBCASE("failed Stop on owner change") {
        f.platform.FailNext("Stop");
        const auto toB = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetB(), true));
        CHECK((f.Calls() == Calls{"Clear:7", "Stop:7", "Start:7"}));
        REQUIRE(toB.current);
        const auto tB = *toB.current;
        CHECK((toB == Tr(kApplied, tA, tB, 2, true, true)));
        CHECK(f.Count(TextDiagnosticCode::TextInputUnavailable, TextSeverity::Error) == 1);
        CHECK(f.diagnostics.Diagnostics().size() == 1);
        CHECK(f.diagnostics.Diagnostics().back().message ==
              "StopTextInput failed for window 7: injected Stop failure");
        CHECK(f.Arbiter().CurrentOwner(7) == tB);
        CHECK(f.Arbiter().Accepts(tA, old));
        CHECK((f.Stamp(f.Commit(7, 3, "n")).ownerAtIngest == f.StampOf(tB)));
    }

    SUBCASE("failed Clear on release") {
        f.platform.FailNext("Clear");
        CHECK((f.Arbiter().Release(tA) == Tr(kApplied, tA, kNone, 2, true, true)));
        CHECK((f.Calls() == Calls{"Clear:7", "Stop:7"}));
        CHECK_FALSE(f.Arbiter().CurrentOwner(7).has_value());
        CHECK(f.Count(TextDiagnosticCode::TextInputUnavailable, TextSeverity::Error) == 1);
        CHECK(f.diagnostics.Diagnostics().size() == 1);
    }

    SUBCASE("failed SetArea") {
        f.platform.FailNext("SetArea");
        const TextInputArea area{{1, 2, 30, 10}, 3};
        CHECK((f.Arbiter().SetArea(tA, area) == Tr(kPlatformFailed, kNone, tA, 1, false, false)));
        CHECK((f.Calls() == Calls{"SetArea:7"}));
        CHECK(f.Count(TextDiagnosticCode::TextInputUnavailable, TextSeverity::Error) == 1);
        CHECK(f.diagnostics.Diagnostics().back().message ==
              "SetTextInputArea failed for window 7: injected SetArea failure");
        // 실패한 영역은 게시되지 않았으므로 같은 영역이 다시 실제 호출이 된다.
        f.ClearCalls();
        CHECK((f.Arbiter().SetArea(tA, area) == Tr(kApplied, kNone, tA, 2, true, false)));
        CHECK((f.Calls() == Calls{"SetArea:7"}));
        CHECK(f.Arbiter().CurrentOwner(7) == tA);
        CHECK(f.diagnostics.Diagnostics().size() == 1);
    }
}

TEST_CASE("exhausted generations and boundaries fail closed without wrapping") {
    using molga::platform::PeekTextOwnerGenerationForTesting;
    using molga::platform::ScopedTextOwnerGenerationForTesting;
    TextInputArbiterFixture f;

    SUBCASE("owner generation exhausted with an old owner") {
        const auto a = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true));
        REQUIRE(a.current);
        const auto tA = *a.current;
        const auto e100 = f.Stamp(f.Commit(7, 100, "x"));
        f.ClearCalls();
        {
            ScopedTextOwnerGenerationForTesting guard(kMax);
            const auto exhausted =
                f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetB(), true));
            // 옛 소유자는 닫고(Clear/Stop) 새 소유자는 시작하지 않는다.
            CHECK((f.Calls() == Calls{"Clear:7", "Stop:7"}));
            CHECK((exhausted == Tr(kExhausted, tA, kNone, 100, true, true)));
            CHECK_FALSE(f.Arbiter().CurrentOwner(7).has_value());
            CHECK(f.Count(TextDiagnosticCode::TextInputUnavailable) == 1);
            CHECK(f.Count(TextDiagnosticCode::TextInputUnavailable, TextSeverity::Blocker) == 1);
            CHECK(PeekTextOwnerGenerationForTesting() == kMax);
            CHECK(f.Arbiter().Accepts(tA, e100));
            const auto e101 = f.Stamp(f.Commit(7, 101, "y"));
            CHECK((e101.ownerAtIngest == TextInputOwnerStamp{}));
            CHECK_FALSE(f.Arbiter().Accepts(tA, e101));
        }
        f.ClearCalls();
        const auto after = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetB(), true));
        CHECK(after.status == kApplied);
        REQUIRE(after.current);
        CHECK(after.current->generation > tA.generation);
        CHECK((f.Calls() == Calls{"Start:7"}));
    }

    SUBCASE("transition boundary exhausted") {
        const auto a = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true));
        REQUIRE(a.current);
        const auto tA = *a.current;
        f.Stamp(f.Commit(7, kMax, "x"));
        const TextInputArea area1{{1, 2, 30, 10}, 3};
        const TextInputArea area2{{5, 6, 70, 80}, 9};
        f.ClearCalls();
        CHECK((f.Arbiter().SetArea(tA, area1) == Tr(kApplied, kNone, tA, kMax, true, false)));
        CHECK((f.Calls() == Calls{"SetArea:7"}));
        const auto peek = PeekTextOwnerGenerationForTesting();
        f.ClearCalls();

        const auto blocked = Tr(kExhausted, kNone, tA, kMax, false, false);
        CHECK((f.Arbiter().SetArea(tA, area2) == blocked));
        CHECK(f.Calls().empty());
        REQUIRE(f.platform.LastArea());
        CHECK((f.platform.LastArea()->first == area1.rect));
        CHECK(f.platform.LastArea()->second == area1.cursorOffset);
        CHECK(f.Count(TextDiagnosticCode::TextInputUnavailable, TextSeverity::Blocker) == 1);

        CHECK((f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetB(), true)) == blocked));
        CHECK(f.Calls().empty());
        CHECK(f.Arbiter().CurrentOwner(7) == tA);
        // 경계를 먼저 본다: 세대를 얻지도 않는다.
        CHECK(PeekTextOwnerGenerationForTesting() == peek);
        CHECK(f.Count(TextDiagnosticCode::TextInputUnavailable, TextSeverity::Blocker) == 2);

        CHECK((f.Arbiter().OnWindowFocusLost(7, 5) == blocked));
        CHECK(f.Calls().empty());
        CHECK(f.Arbiter().CurrentOwner(7) == tA);
        CHECK(f.Count(TextDiagnosticCode::TextInputUnavailable, TextSeverity::Blocker) == 3);

        CHECK((f.Arbiter().Release(tA) == blocked));
        CHECK(f.Calls().empty());
        CHECK(f.Arbiter().CurrentOwner(7) == tA);
        CHECK(f.Count(TextDiagnosticCode::TextInputUnavailable, TextSeverity::Blocker) == 4);

        // 멱등 호출은 소진보다 먼저 판정한다 — 그렇지 않으면 매 프레임 유지 호출이
        // blocker를 하나씩 낸다. 두 번째 NoChange는 저장된 영역이 여전히 area1임을 뜻한다.
        CHECK((f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true)) ==
               Tr(kNoChange, kNone, tA, kMax, false, false)));
        CHECK((f.Arbiter().SetArea(tA, area1) == Tr(kNoChange, kNone, tA, kMax, false, false)));
        CHECK(f.Calls().empty());
        CHECK(f.Count(TextDiagnosticCode::TextInputUnavailable) == 4);
        CHECK(f.diagnostics.Diagnostics().size() == 4);
    }

    SUBCASE("owner generation exhausted with no owner") {
        ScopedTextOwnerGenerationForTesting guard(kMax);
        CHECK((f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true)) ==
               Tr(kExhausted, kNone, kNone, 0, false, false)));
        CHECK(f.Calls().empty());
        CHECK_FALSE(f.Arbiter().CurrentOwner(7).has_value());
        CHECK(f.Count(TextDiagnosticCode::TextInputUnavailable, TextSeverity::Blocker) == 1);
        CHECK(f.diagnostics.Diagnostics().size() == 1);
    }
}

TEST_CASE("owner deletion releases the deleted identity and never transfers its text") {
    TextInputArbiterFixture f;
    const auto a = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true));
    REQUIRE(a.current);
    const auto tA = *a.current;
    const auto e40 = f.Stamp(f.Commit(7, 40, "d"));
    CHECK((e40.ownerAtIngest == f.StampOf(tA)));

    // UI가 컴포넌트를 지우며 자기 토큰을 놓는다.
    f.ClearCalls();
    CHECK((f.Arbiter().Release(tA) == Tr(kApplied, tA, kNone, 40, true, true)));
    CHECK((f.Calls() == Calls{"Clear:7", "Stop:7"}));
    CHECK_FALSE(f.Arbiter().CurrentOwner(7).has_value());
    CHECK(f.Arbiter().Accepts(tA, e40));
    const auto e41 = f.Stamp(f.Commit(7, 41, "e"));
    CHECK((e41.ownerAtIngest == TextInputOwnerStamp{}));

    // 같은 오브젝트에 새 컴포넌트 인스턴스: 다른 식별자다.
    f.ClearCalls();
    const auto replacement = f.Target(1, 2, 3, 99);
    const auto a2 = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, replacement, true));
    REQUIRE(a2.current);
    const auto tA2 = *a2.current;
    CHECK((f.Calls() == Calls{"Start:7"}));
    CHECK((a2 == Tr(kApplied, kNone, tA2, 41, true, false)));
    CHECK(tA2.generation > tA.generation);
    CHECK(tA2.owner.runtimeTarget == replacement);
    CHECK_FALSE(f.Arbiter().Accepts(tA2, e40));
    CHECK_FALSE(f.Arbiter().Accepts(tA, e41));
    CHECK(f.diagnostics.Diagnostics().empty());
}

TEST_CASE("Accepted is true exactly for NoChange and Applied") {
    const std::vector<std::pair<TextInputOwnerTransitionStatus, bool>> table{
        {kNoChange, true},
        {kApplied, true},
        {kRejected, false},
        {kPlatformFailed, false},
        {kExhausted, false},
    };
    for (const auto& row : table) {
        CAPTURE(static_cast<int>(row.first));
        CHECK(Tr(row.first, kNone, kNone, 0, false, false).Accepted() == row.second);
    }
}

TEST_CASE("acceptance requires the exact stamp of a well-formed token") {
    TextInputArbiterFixture f;
    const auto a = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true));
    REQUIRE(a.current);
    const auto tA = *a.current;
    const TextInputOwnerStamp stampA = f.StampOf(tA);
    const auto& arbiter = f.Arbiter();

    // 양성 기준: 두 오버로드가 같은 답을 낸다.
    const auto eA = f.Stamp(f.Commit(7, 5, "a"));
    CHECK(arbiter.Accepts(tA, 7, 5, stampA));
    CHECK(arbiter.Accepts(tA, eA));

    // 세대와 창은 같게 두고 필드 하나만 어긋나게 한다. 어느 비교가 빠져도 하나가 통과한다.
    {
        TextInputOwnerStamp wrongKind = stampA;
        wrongKind.kind = TextInputOwnerKind::EditorImGui;
        CHECK_FALSE(arbiter.Accepts(tA, 7, 5, wrongKind));
        NativeTextEvent event = eA;
        event.ownerAtIngest = wrongKind;
        CHECK_FALSE(arbiter.Accepts(tA, event));
    }
    {
        TextInputOwnerStamp wrongTarget = stampA;
        wrongTarget.runtimeTarget = f.TargetB();
        CHECK_FALSE(arbiter.Accepts(tA, 7, 5, wrongTarget));
        NativeTextEvent event = eA;
        event.ownerAtIngest = wrongTarget;
        CHECK_FALSE(arbiter.Accepts(tA, event));
    }
    {
        TextInputOwnerStamp noTarget = stampA;
        noTarget.runtimeTarget = std::nullopt;
        CHECK_FALSE(arbiter.Accepts(tA, 7, 5, noTarget));
    }
    {
        TextInputOwnerStamp wrongGeneration = stampA;
        wrongGeneration.generation = tA.generation + 1;
        CHECK_FALSE(arbiter.Accepts(tA, 7, 5, wrongGeneration));
    }
    {
        // 토큰 쪽 한 필드: 다른 대상, 또는 편집기 종류.
        const TextInputOwnerToken otherTarget{7, tA.generation, f.RuntimeOwner(f.TargetB())};
        CHECK_FALSE(arbiter.Accepts(otherTarget, 7, 5, stampA));
        CHECK_FALSE(arbiter.Accepts(otherTarget, eA));
        const TextInputOwnerToken editorKind{7, tA.generation,
                                             {TextInputOwnerKind::EditorImGui, f.TargetA()}};
        CHECK_FALSE(arbiter.Accepts(editorKind, 7, 5, stampA));
        CHECK_FALSE(arbiter.Accepts(editorKind, eA));
    }

    // 잘못 만든 토큰은 그것과 똑같은 도장이 와도 받지 않는다.
    {
        const std::uint64_t g = tA.generation;
        const TextInputOwnerToken noneToken{7, g, TextInputOwner{}};
        const TextInputOwnerStamp noneStamp{TextInputOwnerKind::None, std::nullopt, g};
        CHECK_FALSE(arbiter.Accepts(noneToken, 7, 5, noneStamp));
        NativeTextEvent noneEvent = f.Commit(7, 5, "n");
        noneEvent.ownerAtIngest = noneStamp;
        CHECK_FALSE(arbiter.Accepts(noneToken, noneEvent));

        const TextInputOwnerToken runtimeNoTarget{
            7, g, {TextInputOwnerKind::RuntimeUITextInput, std::nullopt}};
        const TextInputOwnerStamp runtimeNoTargetStamp{TextInputOwnerKind::RuntimeUITextInput,
                                                       std::nullopt, g};
        CHECK_FALSE(arbiter.Accepts(runtimeNoTarget, 7, 5, runtimeNoTargetStamp));

        const TextInputOwnerToken editorWithTarget{7, g,
                                                   {TextInputOwnerKind::EditorImGui, f.TargetA()}};
        const TextInputOwnerStamp editorWithTargetStamp{TextInputOwnerKind::EditorImGui,
                                                        f.TargetA(), g};
        CHECK_FALSE(arbiter.Accepts(editorWithTarget, 7, 5, editorWithTargetStamp));

        const TextInputOwnerToken zeroWindow{0, g, tA.owner};
        CHECK_FALSE(arbiter.Accepts(zeroWindow, 0, 5, stampA));
        NativeTextEvent zeroWindowEvent = f.Commit(0, 5, "z");
        zeroWindowEvent.ownerAtIngest = stampA;
        CHECK_FALSE(arbiter.Accepts(zeroWindow, zeroWindowEvent));

        const TextInputOwnerToken zeroGeneration{7, 0, tA.owner};
        TextInputOwnerStamp zeroGenerationStamp = stampA;
        zeroGenerationStamp.generation = 0;
        CHECK_FALSE(arbiter.Accepts(zeroGeneration, 7, 5, zeroGenerationStamp));
    }

    // 편집기 토큰도 정확한 자기 도장은 받는다.
    const auto e = f.Arbiter().SetOwner(f.EditorRequest(20));
    REQUIRE(e.current);
    const auto tE = *e.current;
    const auto eE = f.Stamp(f.Commit(20, 3, "e"));
    CHECK((eE.ownerAtIngest == f.StampOf(tE)));
    CHECK(f.Arbiter().Accepts(tE, eE));
    CHECK(f.Arbiter().Accepts(tE, 20, 3, eE.ownerAtIngest));
    CHECK_FALSE(f.Arbiter().Accepts(tE, eA));
    CHECK_FALSE(f.Arbiter().Accepts(tA, eE));
    CHECK(f.diagnostics.Diagnostics().empty());
}

namespace {

enum class RetirementPath { OwnerChange, Release, FocusLost };

const char* PathName(RetirementPath path) {
    switch (path) {
        case RetirementPath::OwnerChange: return "owner change";
        case RetirementPath::Release: return "release";
        case RetirementPath::FocusLost: return "focus loss";
    }
    return "?";
}

// 새 fixture 하나에서 A를 세우고, Clear/Stop 실패를 주입한 뒤 한 경로로 A를 은퇴시킨다.
void CheckRetirementWithFailures(RetirementPath path, bool failClear, bool failStop) {
    CAPTURE(PathName(path));
    CAPTURE(failClear);
    CAPTURE(failStop);
    TextInputArbiterFixture f;
    const auto a = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true));
    REQUIRE(a.current);
    const auto tA = *a.current;
    const auto old = f.Stamp(f.Commit(7, 1, "o"));
    f.ClearCalls();
    if (failClear) f.platform.FailNext("Clear");
    if (failStop) f.platform.FailNext("Stop");

    std::optional<TextInputOwnerToken> expectedCurrent;
    switch (path) {
        case RetirementPath::OwnerChange: {
            const auto t = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetB(), true));
            CHECK((f.Calls() == Calls{"Clear:7", "Stop:7", "Start:7"}));
            REQUIRE(t.current);
            expectedCurrent = t.current;
            CHECK(t.current->owner == f.RuntimeOwner(f.TargetB()));
            CHECK(t.current->generation > tA.generation);
            // 끝 상태(새 소유자)에 도달했으므로 Applied다(Q1).
            CHECK((t == Tr(kApplied, tA, *t.current, 2, true, true)));
            break;
        }
        case RetirementPath::Release: {
            const auto t = f.Arbiter().Release(tA);
            CHECK((f.Calls() == Calls{"Clear:7", "Stop:7"}));
            CHECK((t == Tr(kApplied, tA, kNone, 2, true, true)));
            break;
        }
        case RetirementPath::FocusLost: {
            const auto t = f.Arbiter().OnWindowFocusLost(7, 50);
            CHECK((f.Calls() == Calls{"Clear:7", "Stop:7"}));
            CHECK((t == Tr(kApplied, tA, kNone, 50, true, true)));
            break;
        }
    }
    CHECK(f.Arbiter().CurrentOwner(7) == expectedCurrent);

    // 옛 텍스트는 옛 토큰의 것으로 남고, 전환 뒤 텍스트는 새 소유자(또는 없음)에게 찍힌다.
    CHECK(f.Arbiter().Accepts(tA, old));
    const auto next = f.Stamp(f.Commit(7, 60, "n"));
    CHECK_FALSE(f.Arbiter().Accepts(tA, next));
    if (expectedCurrent) {
        CHECK((next.ownerAtIngest == f.StampOf(*expectedCurrent)));
        CHECK(f.Arbiter().Accepts(*expectedCurrent, next));
        CHECK_FALSE(f.Arbiter().Accepts(*expectedCurrent, old));
    } else {
        CHECK((next.ownerAtIngest == TextInputOwnerStamp{}));
    }

    // 실패한 호출마다 Error 하나. 앞선 Clear 실패가 Stop 진단을 삼키지 않는다.
    const std::size_t errors = (failClear ? 1u : 0u) + (failStop ? 1u : 0u);
    CHECK(f.Count(TextDiagnosticCode::TextInputUnavailable, TextSeverity::Error) == errors);
    CHECK(f.Count(TextDiagnosticCode::TextInputUnavailable, TextSeverity::Blocker) == 0);
    CHECK(f.diagnostics.Diagnostics().size() == errors);
    std::vector<std::string> messages;
    for (const auto& d : f.diagnostics.Diagnostics()) messages.push_back(d.message);
    std::vector<std::string> expectedMessages;
    if (failClear) {
        expectedMessages.push_back("ClearComposition failed for window 7: injected Clear failure");
    }
    if (failStop) {
        expectedMessages.push_back("StopTextInput failed for window 7: injected Stop failure");
    }
    CHECK((messages == expectedMessages));
}

}  // namespace

TEST_CASE("Clear and Stop failures on every retirement path keep the requested end state") {
    // 각 행은 자기 fixture를 새로 만든다.
    for (const RetirementPath path :
         {RetirementPath::OwnerChange, RetirementPath::Release, RetirementPath::FocusLost}) {
        CheckRetirementWithFailures(path, true, false);
        CheckRetirementWithFailures(path, false, true);
        CheckRetirementWithFailures(path, true, true);
    }
}

TEST_CASE("generation exhaustion with failing Clear and Stop still retires the old owner") {
    using molga::platform::ScopedTextOwnerGenerationForTesting;
    TextInputArbiterFixture f;
    const auto a = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true));
    REQUIRE(a.current);
    const auto tA = *a.current;
    const auto old = f.Stamp(f.Commit(7, 1, "o"));
    f.ClearCalls();
    f.platform.FailNext("Clear");
    f.platform.FailNext("Stop");
    {
        ScopedTextOwnerGenerationForTesting guard(kMax);
        const auto t = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetB(), true));
        CHECK((f.Calls() == Calls{"Clear:7", "Stop:7"}));
        CHECK((t == Tr(kExhausted, tA, kNone, 2, true, true)));
    }
    CHECK_FALSE(f.Arbiter().CurrentOwner(7).has_value());
    CHECK(f.Arbiter().Accepts(tA, old));
    const auto next = f.Stamp(f.Commit(7, 3, "n"));
    CHECK((next.ownerAtIngest == TextInputOwnerStamp{}));
    CHECK_FALSE(f.Arbiter().Accepts(tA, next));
    CHECK(f.Count(TextDiagnosticCode::TextInputUnavailable, TextSeverity::Error) == 2);
    CHECK(f.Count(TextDiagnosticCode::TextInputUnavailable, TextSeverity::Blocker) == 1);
    CHECK(f.diagnostics.Diagnostics().size() == 3);
}

TEST_CASE("the per-window watermark is a maximum, not the latest sequence") {
    TextInputArbiterFixture f;
    SUBCASE("stamped text out of order") {
        const auto a = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true));
        REQUIRE(a.current);
        f.Stamp(f.Commit(7, 100, "x"));
        f.Stamp(f.Commit(7, 40, "y"));
        const auto toB = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetB(), true));
        REQUIRE(toB.current);
        CHECK((toB == Tr(kApplied, a.current, *toB.current, 100, true, true)));
    }
    SUBCASE("ownerless focus loss out of order") {
        CHECK((f.Arbiter().OnWindowFocusLost(9, 100) == Tr(kNoChange, kNone, kNone, 0, false, false)));
        CHECK((f.Arbiter().OnWindowFocusLost(9, 40) == Tr(kNoChange, kNone, kNone, 0, false, false)));
        const auto a = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(9, f.TargetA(), true));
        REQUIRE(a.current);
        CHECK((a == Tr(kApplied, kNone, *a.current, 100, true, false)));
    }
    SUBCASE("owned focus loss below the stamped watermark") {
        const auto a = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true));
        REQUIRE(a.current);
        f.Stamp(f.Commit(7, 100, "x"));
        CHECK((f.Arbiter().OnWindowFocusLost(7, 40) == Tr(kApplied, a.current, kNone, 100, true, true)));
    }
    CHECK(f.diagnostics.Diagnostics().empty());
}

// Task 13.2 (D5=A): 실제 창 파괴는 상태를 지우기만 한다. 파괴된 창 핸들은 이미 무효이므로
// Clear/Stop/Start/영역 호출도, 세대 할당도, 경계 게시도, 진단도 없다.
TEST_CASE("actual window destruction erases its state without platform calls") {
    using molga::platform::PeekTextOwnerGenerationForTesting;
    TextInputArbiterFixture f;
    const auto a = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true));
    REQUIRE(a.current);
    const auto tA = *a.current;
    const auto other = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(8, f.TargetB(), true));
    REQUIRE(other.current);
    const auto tB = *other.current;
    const TextInputArea area{{1, 2, 30, 10}, 3};
    REQUIRE(f.Arbiter().SetArea(tA, area).status == kApplied);
    const auto e500 = f.Stamp(f.Commit(7, 500, "x"));
    REQUIRE((e500.ownerAtIngest == f.StampOf(tA)));
    const auto peek = PeekTextOwnerGenerationForTesting();
    f.ClearCalls();

    f.Arbiter().OnWindowDestroyed(7);
    CHECK(f.Calls().empty());
    CHECK_FALSE(f.Arbiter().CurrentOwner(7).has_value());
    CHECK(PeekTextOwnerGenerationForTesting() == peek);
    // 옆 창은 그대로다.
    CHECK(f.Arbiter().CurrentOwner(8) == tB);
    // 지운 뒤의 옛 토큰은 낡은 토큰이다: 조용히 거절하고 플랫폼을 부르지 않는다.
    CHECK((f.Arbiter().Release(tA) == Tr(kRejected, kNone, kNone, 0, false, false)));
    CHECK((f.Arbiter().SetArea(tA, area) == Tr(kRejected, kNone, kNone, 0, false, false)));
    CHECK(f.Calls().empty());
    // Accepts는 값만 비교한다. 이미 도장 받은 이벤트는 여전히 옛 소유자의 것이다.
    CHECK(f.Arbiter().Accepts(tA, e500));

    SUBCASE("repeated, zero and unknown ids are harmless") {
        f.Arbiter().OnWindowDestroyed(7);
        f.Arbiter().OnWindowDestroyed(0);
        f.Arbiter().OnWindowDestroyed(999);
        CHECK(f.Calls().empty());
        CHECK(f.Arbiter().CurrentOwner(8) == tB);
        CHECK(PeekTextOwnerGenerationForTesting() == peek);
    }
    SUBCASE("an artificial same-id reacquire starts from an erased watermark") {
        // 실제 SDL은 프로세스 안에서 창 id를 재사용하지 않는다. 이 행은 워터마크와 영역이
        // 정말 지워졌는지만 본다 — 남아 있었다면 경계가 500 이상이다.
        const auto again = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(7, f.TargetA(), true));
        REQUIRE(again.current);
        CHECK((again == Tr(kApplied, kNone, *again.current, 1, true, false)));
        CHECK(again.current->generation > tB.generation);
        CHECK(again.current->generation > tA.generation);
        CHECK((f.Calls() == Calls{"Start:7"}));
        // 영역도 지워졌으므로 같은 영역이 다시 실제 호출이 된다.
        f.ClearCalls();
        CHECK(f.Arbiter().SetArea(*again.current, area).status == kApplied);
        CHECK((f.Calls() == Calls{"SetArea:7"}));
    }
    CHECK(f.diagnostics.Diagnostics().empty());
}

TEST_CASE("window destruction erases a saturated boundary too") {
    TextInputArbiterFixture f;
    const auto a = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(9, f.TargetA(), true));
    REQUIRE(a.current);
    const auto tA = *a.current;
    f.Stamp(f.Commit(9, kMax, "x"));
    REQUIRE(f.Arbiter().SetArea(tA, TextInputArea{{1, 2, 3, 4}, 0}).boundarySequence == kMax);
    // 경계가 포화되어 어떤 전환도 게시할 수 없다.
    REQUIRE(f.Arbiter().Release(tA).status == kExhausted);
    const auto blockers = f.diagnostics.Diagnostics().size();
    f.ClearCalls();

    f.Arbiter().OnWindowDestroyed(9);
    CHECK(f.Calls().empty());
    CHECK_FALSE(f.Arbiter().CurrentOwner(9).has_value());
    CHECK(f.diagnostics.Diagnostics().size() == blockers);
    const auto again = f.Arbiter().SetOwner(f.RuntimeGameViewRequest(9, f.TargetB(), true));
    REQUIRE(again.current);
    CHECK((again == Tr(kApplied, kNone, *again.current, 1, true, false)));
}

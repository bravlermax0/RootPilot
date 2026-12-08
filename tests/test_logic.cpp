#include "json.h"
#include "llm_client.h"
#include <cassert>
#include <cstdio>
using namespace json;

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL line %d: %s\n", __LINE__, #cond); ++fails; } } while (0)

int main() {
    // --- JSON parser ---
    Value v;
    std::string err;
    CHECK(Value::parse(R"({"a":1,"b":[true,null,"x\"y"],"c":{"d":-2.5e2}})", &v, &err));
    CHECK(v.find("a")->as_int() == 1);
    CHECK(v.find("b")->as_array().size() == 3);
    CHECK(v.find("b")->as_array()[0].as_bool());
    CHECK(v.find("b")->as_array()[1].is_null());
    CHECK(v.find("b")->as_array()[2].as_string() == "x\"y");
    CHECK(v.find("c")->find("d")->as_number() == -250.0);
    CHECK(!Value::parse("{bad", &v, &err));
    CHECK(!Value::parse("{\"a\":}", &v));
    CHECK(!Value::parse("\"unterminated", &v));

    // unicode escapes incl. surrogate pair
    CHECK(Value::parse(R"("\u043F\u0440\u0438\u0432\u0435\ud83d\ude00")", &v));
    CHECK(v.as_string().size() == 14);

    // roundtrip
    std::string dumped = v.dump();
    Value v2;
    CHECK(Value::parse(dumped, &v2));
    CHECK(v2.dump() == dumped);

    // --- fallback tool call extraction ---
    LlmConfig cfg;
    ChatResponse r;
    r.ok = true;
    r.content = "Let me click.\n```json\n{\"tool\": \"mouse_click\", \"args\": {\"x\": 100, \"y\": 200, \"button\": \"left\"}}\n```\ndone";
    LlmClient::extract_fallback_tool_calls(&r);
    CHECK(r.tool_calls.size() == 1);
    if (r.tool_calls.size() == 1) {
        CHECK(r.tool_calls[0].name == "mouse_click");
        Value args;
        CHECK(Value::parse(r.tool_calls[0].arguments, &args));
        CHECK(args.find("y")->as_int() == 200);
    }

    r = ChatResponse{}; r.ok = true;
    r.content = "plan {\"tool\":\"run_command\",\"arguments\":{\"command\":\"dir\"}} and also {\"name\":\"press_keys\",\"args\":{\"keys\":\"CTRL+C\"}}";
    LlmClient::extract_fallback_tool_calls(&r);
    CHECK(r.tool_calls.size() == 2);

    r = ChatResponse{}; r.ok = true;
    r.content = "multi:\n```json\n{\"tools\":[{\"tool\":\"type_text\",\"args\":{\"text\":\"hi\"}},{\"tool\":\"mouse_scroll\",\"args\":{\"wheel_delta\":-120}}]}\n```";
    LlmClient::extract_fallback_tool_calls(&r);
    CHECK(r.tool_calls.size() == 2);

    r = ChatResponse{}; r.ok = true;
    r.content = "no tools here, just text with { not json";
    LlmClient::extract_fallback_tool_calls(&r);
    CHECK(r.tool_calls.empty());

    r = ChatResponse{}; r.ok = true;
    r.tool_calls.push_back({"native_1", "list_dir", "{}"});
    r.content = "```json\n{\"tool\":\"delete_path\"}\n```";
    LlmClient::extract_fallback_tool_calls(&r);
    CHECK(r.tool_calls.size() == 1 && r.tool_calls[0].name == "list_dir");

    printf(fails == 0 ? "ALL TESTS PASSED\n" : "FAILURES: %d\n", fails);
    return fails != 0;
}

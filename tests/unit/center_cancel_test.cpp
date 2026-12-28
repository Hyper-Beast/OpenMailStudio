#define NOMINMAX
#include <filesystem>
#include <windows.h>

#include "../../src/cli/attachment_center.h"
#include "../browse_fixture.h"
#include "test_support.h"

namespace wire = openmailstudio::gui::browse;
namespace cli = openmailstudio::cli;
namespace fs = std::filesystem;

int main() {
    auto root =
        fs::path(OPENMAILSTUDIO_FIXTURE_DIR) / ("center-cancel-" + std::to_string(GetCurrentProcessId()));
    if (!fs::create_directory(root))
        return 1;
    auto path = root / "sample.ost";
    if (!browse_fixture::write(path))
        return 1;
    auto opened = openmailstudio::msg::BrowseSession::open(path.wstring());
    if (!opened.ok())
        return 1;
    auto session = opened.take();
    cli::AttachmentCenter center;
    wire::Request request;
    request.op = "center";
    request.id = 0;
    auto run = [&](const char* action, openmailstudio::gui::Json args = wire::object()) {
        ++request.id;
        args.object["action"] = wire::string(action);
        args.object["job"] = wire::number(1);
        request.args = std::move(args);
        cli::BrowseReply reply;
        auto why = center.execute(
            *session, request, reply.data, [] { return false; }, 128ull << 20);
        TEST_CHECK(why.empty());
        return reply;
    };
    auto scan = run("start");
    while (scan.data.string_at("state") == "running")
        scan = run("step");
    auto args = wire::object();
    args.object["revision"] = wire::number(scan.data.uint_at("revision").value_or(0));
    args.object["mode"] = wire::string("only");
    args.object["key"] = wire::number(1);
    auto selected = run("select", args);
    TEST_CHECK(selected.data.uint_at("selected") == 1);
    args = wire::object();
    args.object["selection"] = wire::number(request.id);
    args.object["mode"] = wire::string("csv");
    auto dir = root.u8string();
    args.object["directory"] = wire::string(std::string(dir.begin(), dir.end()));

    // Deliver cancellation exactly between execution and the worker's reply.
    auto started = run("begin", args);
    auto advance = wire::object();
    advance.object["batch"] = wire::number(started.data.uint_at("batch").value_or(0));
    auto published = run("advance", advance);
    TEST_CHECK(fs::exists(root / "Attachments.csv"));
    center.cancel_reply(published);
    TEST_CHECK(published.status == "ok" && wire::bool_at(published.data, "csvSaved") &&
               published.data.uint_at("checked") == 1 && published.data.uint_at("remaining") == 0);
    fs::remove(root / "Attachments.csv");
    auto pending = run("begin", args);
    center.cancel_reply(pending);
    TEST_CHECK(pending.status == "ok" && wire::bool_at(pending.data, "finished") &&
               pending.data.uint_at("remaining") == 1 && !fs::exists(root / "Attachments.csv"));
    auto query = wire::object();
    query.object["revision"] = wire::number(scan.data.uint_at("revision").value_or(0));
    auto page = run("page", query);
    center.cancel_reply(page);
    TEST_CHECK(page.status == "canceled");
    auto restarted = run("begin", args);
    TEST_CHECK(restarted.data.uint_at("batch") == request.id);
    center.cancel_reply(restarted);
    center.reset();
    session.reset();
    fs::remove(path);
    fs::remove(root);
    return openmailstudio::test::finish("center_cancel_test");
}
